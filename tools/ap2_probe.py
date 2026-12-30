#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# /// script
# requires-python = ">=3.10"
# dependencies = ["bleak>=0.22"]
# ///
"""Probe an xTool SafetyPro AP2 over Bluetooth LE.

Run with uv (installs bleak by itself):

  uv run ap2_probe.py find               baseline scan, then what is new in pairing mode
  uv run ap2_probe.py explore ADDR       list services and characteristics
  uv run ap2_probe.py status ADDR        ask for status, trying each likely framing
  uv run ap2_probe.py listen ADDR        print whatever it sends while you press buttons
  uv run ap2_probe.py set ADDR LEVEL     LEVEL is off, 1, 2, 3, 4 or auto
  uv run ap2_probe.py send ADDR "M9033"  send any single command
  uv run ap2_probe.py shell ADDR         stay connected and type commands
  uv run ap2_probe.py reconnect ADDR     drop the link and time how long it takes to come back
                                         (add --bond to pair first)

set, send and listen use the "ap2" framing. If status shows that another one
works, add --framing NAME (names are listed in FRAMINGS below).

Everything sent and received is appended to ap2_probe.log.
"""
import argparse
import asyncio
import sys
import time

NUS_WRITE = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
NUS_NOTIFY = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"

# name -> 5-byte prefix; None sends the bare text line with no frame
FRAMINGS = {
    "ap2": bytes([0x45, 0x73, 0x60, 0x01, 0x00]),
    "ap2max": bytes([0x4C, 0x73, 0x6B, 0x01, 0x00]),
    "raw": None,
}
LEVELS = {"off": "A0", "1": "A1", "2": "A2", "3": "A3", "4": "A4", "auto": "C-1"}

# M9258 resets the filter-life counters, which cannot be undone.
BLOCKED = ("M9258",)

FILTERS = {"H": "pre", "I": "medium", "J": "carbon", "K": "dense carbon", "L": "HEPA"}
FAULTS = {
    0: "none",
    1: "filter door not seated",
    2: "filter NFC tag / filter life",
    4: "airflow blocked or filter clogged",
}
LOG = "ap2_probe.log"


def log(line):
    print(line)
    with open(LOG, "a") as f:
        f.write(f"{time.strftime('%F %T')} {line}\n")


def encode(command, prefix):
    body = command.encode("ascii") + b"\n"
    if prefix is None:
        return body
    body = prefix + body
    return b"\xf0" + body + bytes([sum(body) & 0x7F, 0xF7])


class Reassembler:
    """Join notifications into F0..F7 frames; bytes outside a frame are kept as text."""

    def __init__(self):
        self.buf = bytearray()

    def feed(self, data):
        self.buf += data
        out = []
        while self.buf:
            start = self.buf.find(0xF0)
            if start != 0:
                stray = self.buf if start < 0 else self.buf[:start]
                out.append(("text", bytes(stray).decode("ascii", "replace").strip()))
                del self.buf[: len(stray)]
                continue
            end = self.buf.find(0xF7)
            if end < 0:
                break
            frame = bytes(self.buf[: end + 1])
            del self.buf[: end + 1]
            if len(frame) < 9:
                out.append(("short frame", frame.hex(" ")))
                continue
            ok = sum(frame[1:-2]) & 0x7F == frame[-2]
            text = frame[6:-2].decode("ascii", "replace").strip()
            kind = f"frame {frame[1:6].hex(' ')}" + ("" if ok else " BAD CHECKSUM")
            out.append((kind, text))
        return out


def explain(text):
    """Readable version of an M9033 / M9039 status line, or None."""
    words = text.split()
    if not words or words[0] not in ("M9033", "M9039"):
        return None
    # The version comes first in an M9033 reply and may hold letters used below.
    fields = {w[0]: w[1:] for w in words[1:] if not w.startswith(("V", "B", "E:"))}
    parts = []
    if "A" in fields:
        parts.append("manual, " + ("off" if fields["A"] == "0" else f"level {fields['A']}"))
    elif "C" in fields:
        parts.append(f"auto, C{fields['C']}")
    for key, name in FILTERS.items():
        if key in fields:
            parts.append(f"{name} {fields[key]}%")
    if fields.get("S", "").isdigit():
        code = int(fields["S"])
        parts.append(f"fault {code} ({FAULTS.get(code, 'unknown')})")
    return "; ".join(parts) or None


async def find():
    from bleak import BleakScanner

    async def scan(seconds):
        return await BleakScanner.discover(timeout=seconds, return_adv=True)

    print("Baseline scan (12 s). Leave the AP2 out of pairing mode.")
    before = await scan(12)
    print(f"  {len(before)} devices nearby.")
    input("Hold the AP2 power button 5+ s until the wireless light blinks, then press Enter... ")
    after = await scan(12)
    new = {a: v for a, v in after.items() if a not in before}
    log(f"{len(new)} new device(s); everything seen, strongest first:")
    for addr, (dev, adv) in sorted({**before, **after}.items(), key=lambda kv: -kv[1][1].rssi):
        tag = "NEW " if addr in new else "both" if addr in after else "gone"
        log(f"  {tag} {addr}  {adv.rssi} dBm  name={adv.local_name or dev.name!r}")
        for uuid in adv.service_uuids:
            log(f"      service {uuid}")
        for company, data in adv.manufacturer_data.items():
            log(f"      manufacturer 0x{company:04x}: {data.hex(' ')}")
    if not new:
        print("Nothing new. Check the light is still blinking, move closer and retry.")


async def with_client(addr, action):
    from bleak import BleakClient, BleakScanner

    print(f"Looking for {addr}...")
    dev = await BleakScanner.find_device_by_address(addr, timeout=20)
    if dev is None:
        log(f"-- {addr} not seen in a 20 s scan")
        sys.exit("Not advertising. Put it in pairing mode, or run find again: "
                 "the address may have changed.")
    async with BleakClient(dev, disconnected_callback=lambda _: log("-- disconnected")) as client:
        log(f"-- connected to {addr}")
        await action(client)


async def explore(client):
    for service in client.services:
        log(f"service {service.uuid}  {service.description}")
        for ch in service.characteristics:
            line = f"  char {ch.uuid}  [{', '.join(ch.properties)}]"
            if "read" in ch.properties:
                try:
                    line += f"  = {bytes(await client.read_gatt_char(ch))!r}"
                except Exception as err:
                    line += f"  read failed: {err}"
            log(line)


class Session:
    def __init__(self, client):
        self.client = client
        self.rx = Reassembler()
        self.replies = 0

    async def start(self):
        if self.client.services.get_characteristic(NUS_WRITE) is None:
            sys.exit("No Nordic UART service here. Run explore and look at what it does have.")
        await self.client.start_notify(NUS_NOTIFY, self.on_data)

    def on_data(self, _, data):
        log(f"RX {bytes(data).hex(' ')}")
        for kind, text in self.rx.feed(bytes(data)):
            self.replies += 1
            log(f"   {kind}: {text}")
            meaning = explain(text)
            if meaning:
                log(f"   = {meaning}")

    async def send(self, command, framing, wait=2.5):
        data = encode(command, FRAMINGS[framing])
        log(f"TX [{framing}] {command}   {data.hex(' ')}")
        before = self.replies
        await self.client.write_gatt_char(NUS_WRITE, data)
        await asyncio.sleep(wait)
        return self.replies - before


async def shell(client):
    session = Session(client)
    await session.start()
    print("Type off, 1, 2, 3, 4, auto, status, or a raw M command. quit ends the session.")
    print("Anything the AP2 sends by itself is printed too.")
    while True:
        text = (await asyncio.to_thread(input, "ap2> ")).strip()
        if text.lower() in ("quit", "exit", "q"):
            return
        if not text:
            continue
        if not client.is_connected:
            log("-- the AP2 had already dropped the link")
            return
        if text.lower() in LEVELS:
            command = f"M9039 {LEVELS[text.lower()]}"
        elif text.lower() == "status":
            command = "M9033"
        elif text.upper().startswith("M") and not text.upper().startswith(BLOCKED):
            command = text.upper()
        else:
            print("Not recognised, or blocked because it resets filter life.")
            continue
        await session.send(command, "ap2", wait=1)


async def reconnect(addr, bond=False, rounds=3, limit=180):
    """After each disconnect, wait for the AP2 to advertise, then connect again."""
    from bleak import BleakClient, BleakScanner

    dev = await BleakScanner.find_device_by_address(addr, timeout=30)
    if dev is None:
        log(f"-- reconnect test: {addr} not seen at the start")
        sys.exit("Not advertising. Put it in pairing mode once, then run this again.")
    dropped = None
    for n in range(rounds + 1):
        try:
            async with BleakClient(dev, pair=bond and n == 0) as client:
                if dropped is None:
                    log(f"-- reconnect test (bond={bond}): first connection made. Don't touch the AP2.")
                else:
                    log(f"-- round {n}: reconnected {time.monotonic() - dropped:.0f} s after the drop")
                session = Session(client)
                await session.start()
                await session.send("M9033", "ap2", wait=1)
        except Exception as err:
            log(f"-- round {n}: connection failed: {err!r}")
        dropped = time.monotonic()
        if n == rounds:
            return
        dev = await BleakScanner.find_device_by_address(addr, timeout=limit)
        if dev is None:
            log(f"-- round {n + 1}: not advertising for {limit} s after the drop")
            return
        log(f"-- round {n + 1}: seen advertising {time.monotonic() - dropped:.0f} s after the drop")


async def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("action", choices=["find", "explore", "status", "listen", "set", "send",
                                      "shell", "reconnect"])
    p.add_argument("addr", nargs="?")
    p.add_argument("value", nargs="?")
    p.add_argument("--framing", choices=FRAMINGS, default="ap2")
    p.add_argument("--seconds", type=float, default=120, help="how long listen runs")
    p.add_argument("--bond", action="store_true", help="reconnect: pair before the first connection")
    a = p.parse_args()

    if a.action == "find":
        return await find()
    if not a.addr:
        p.error(f"{a.action} needs an address")
    if a.action == "explore":
        return await with_client(a.addr, explore)
    if a.action == "shell":
        return await with_client(a.addr, shell)
    if a.action == "reconnect":
        return await reconnect(a.addr, a.bond)

    command = None
    if a.action == "set":
        if a.value not in LEVELS:
            p.error("LEVEL must be off, 1, 2, 3, 4 or auto")
        command = f"M9039 {LEVELS[a.value]}"
    elif a.action == "send":
        if not a.value:
            p.error("send needs a command")
        command = a.value.strip()
        if command.upper().startswith(BLOCKED):
            p.error("that command resets the filter-life counters, so it is blocked here")

    async def run(client):
        session = Session(client)
        await session.start()
        if a.action == "listen":
            print("Listening. Press the AP2's buttons.")
            await asyncio.sleep(a.seconds)
        elif a.action == "status":
            for name in FRAMINGS:
                if await session.send("M9033", name):
                    log(f"-- got an answer after the {name!r} framing")
                    return
            log("-- no answer to any framing")
        else:
            await session.send(command, a.framing)
            if a.action == "set":
                await session.send("M9033", a.framing)

    await with_client(a.addr, run)


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
