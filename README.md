# Wi-Fi bridge for the xTool SafetyPro AP2

An ESP32 that holds a Bluetooth connection to an xTool SafetyPro AP2 air purifier and
lets anything on your network control it: a web page, plain HTTP, or MQTT with Home
Assistant discovery. Several machines can share one purifier.

Unofficial. Not made, checked or supported by xTool. The protocol was worked out from
an AP2 with firmware V40.212.007.4528.01; others may differ.

![The case](case/case.png)

## Parts

- An ESP32-C3, ESP32-S3 or original ESP32 board. The case fits the ESP32-C3 core board
  by WeAct Studio (18.3 x 38.9 mm).
- A USB cable and charger.
- The printed case, if you want one: [case/](case/).

Tested on a real AP2 with an ESP32-C3. For the ESP32 and ESP32-S3 the firmware builds,
but nobody has tried it.

## Set up

1. Copy `firmware/include/config.example.h` to `firmware/include/config.h` and put in
   your Wi-Fi details. For Home Assistant, also set `MQTT_HOST`, `MQTT_USER` and
   `MQTT_PASSWORD`.
2. Plug in the board and flash it. This needs only [uv](https://docs.astral.sh/uv/):

       cd firmware
       uvx --python 3.13 --with pip platformio run -e esp32c3 -t upload -t monitor

   Use `-e esp32` or `-e esp32s3` for those boards.
3. Put the AP2 in pairing mode: hold its power button for 5 seconds or more.
4. Open the address shown in the serial monitor, or http://ap2.local/

Git ignores `config.h`. Don't share the built firmware image either: your passwords are
in it.

There is no password on the bridge. Anyone on your network can use it, so don't make
it reachable from the internet.

## Use

- [HTTP and MQTT commands](docs/commands.md)
- **Home Assistant:** with the MQTT integration set up, "AP2 purifier" appears by itself.
  [home-assistant/](home-assistant/) has an automation that runs it by a PM2.5 sensor.
- **Snapmaker U1:** the
  [AP2 Purifier mod](https://github.com/rando-calrissian/SnapmakerU1-Extended-Firmware-Mod-Virtual-Toolheads/blob/mods/overlays/mods/rando_calrissian/06-ap2-purifier/README.md)
  in my [U1 firmware](https://github.com/rando-calrissian/SnapmakerU1-Extended-Firmware-Mod-Virtual-Toolheads)
  runs the AP2 with your prints and shows it as a fan in Fluidd. It is not in a release
  yet.
- [Bluetooth protocol](docs/protocol.md), and [tools/ap2_probe.py](tools/ap2_probe.py) to
  talk to an AP2 from a computer.

## Tests

    cd firmware
    g++ -std=c++17 -Iinclude test/test_protocol.cpp -o /tmp/t && /tmp/t
    g++ -std=c++17 -Iinclude test/test_requests.cpp -o /tmp/r && /tmp/r

## License

GPL-3.0-or-later, the case included.
