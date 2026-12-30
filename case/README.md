# Case for the ESP32-C3 core board

Two parts that snap together, for the 18.3 x 38.9 mm board by WeAct Studio. Closed it is
23.2 x 43.8 mm. It has openings for the USB plug, the BOOT and EN buttons, the LED and
some air.

| File | |
|---|---|
| `ESP32C3_Core_Case_Base.stl`, `ESP32C3_Core_Case_Lid.stl` | To print, already the right way up |
| `ESP32C3_Core_Case.3mf` | Both parts in one file |
| `ESP32C3_Core_Case.sc` | SolidCraft source |

The sizes are parameters in the source. If your board is tight or loose, change these
first: `pcb_t` (board thickness, 1.6 mm), `clr` (gap around the board, 0.25 mm), `fit`
(gap between lid and base, 0.15 mm) and `bite` (depth of the snap, 0.35 mm).
