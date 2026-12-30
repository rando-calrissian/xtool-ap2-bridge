# AP2 Bluetooth protocol

Seen on one AP2 with firmware V40.212.007.4528.01. The code is in
[ap2_protocol.h](../firmware/include/ap2_protocol.h).

## Connection

- Bluetooth LE with the Nordic UART service. Write to
  `6e400002-b5a3-f393-e0a9-e50e24dcca9e`, answers come as notifications from
  `6e400003-b5a3-f393-e0a9-e50e24dcca9e`.
- In pairing mode the AP2 broadcasts manufacturer data that starts with `MK` and
  `45 73 60`. It has no name in the broadcast.
- After a computer disconnected, the AP2 did not broadcast again within 3 minutes, with
  or without a bond. The bridge therefore also tries its saved address without hearing it.
- An AP2 that was unplugged can lose its bond, and connecting with the old key then
  fails. The bridge deletes the bond and tries a new one, then none.
- An AP2 comes back switched off after a power cut.

## Frame

    F0  45 73 60 01 00  <text> 0A  <checksum>  F7

The checksum is the sum of every byte between `F0` and the checksum, `& 0x7F`. An answer
can be split over several notifications.

## Commands

| Text | Does |
|---|---|
| `M9033` | Asks for the state |
| `M9039 A0` | Off |
| `M9039 A1` to `A4` | Fan level |
| `M9039 C-1` | Auto |
| `M9258` | Resets the filter life counters. Can't be undone, and not tried here |

## Answer

    M9033 V40.212.007.4528.01 B03 A1 D0 H0 I0 J0 K0 L0 S0 E:"<serial>"

`M9039` is answered with the same fields from `A` or `C` to `S`.

| Field | Meaning |
|---|---|
| `V` | Firmware |
| `A` | Manual, with the level. 0 is off |
| `C` | Auto, with the level it runs at |
| `H` `I` `J` `K` `L` | Filters in %: pre, medium, carbon, dense carbon, HEPA |
| `S` | Fault: 1 filter door, 2 filter tag or filter spent, 4 airflow blocked. 0 is none |
| `E` | Serial number |
| `B` `D` | Unknown |

The fault codes come from xTool's error pages and have not been seen on the AP2 used
here. Its filters all read 0.
