# DAQ board enclosure (rev A)

A two-part 3D-printed case for the [test stand DAQ PCB rev A](../test_stand_esp32): a
**Base** that holds the board and carries the wiring labels, and a **Cap** that covers the
electronics but leaves the three terminal bays open, so the stand can be rewired without
opening it.

- Every terminal is labelled in the Base: BAT+/GND, the arm key's IN/OUT, both igniters'
  + and −, the SD header pins, and the EXC/SIG pins of each sensor input.
- The Cap's roof reads TEST STAND DAQ and DISARM BEFORE WIRING, and marks the R/G/B LEDs,
  the EN and BOOT buttons and the USB port.
- Light pipes bring the three status LEDs through the roof. Two holes let you press EN
  (reset) and BOOT with a pin, and the front wall has a slot for the DevKit's USB-C plug.
- The right wall has a turret for an optional M7 panel push-button (PBS-105). The firmware
  does not use a button yet, so leave it empty or plug the hole.

| Part | Size (mm) | Volume |
|---|---|---|
| Base | 105.0 × 84.5 × 9.0 | 52.7 cm³ |
| Cap | 98.9 × 79.5 × 21.0 | 21.1 cm³ |

## Files

| File | Use it for |
|---|---|
| `daq_housing_base.stl`, `daq_housing_cap.stl` | Printing. One part per file, in millimetres, already in print orientation and centred on the origin |
| `daq_housing.3mf` | Printing. Both parts laid out on one plate (about 105 × 175 mm overall), ready to slice |
| `daq_housing.step` | CAD. Both solids in their assembled positions, in the KiCad board's coordinates (mm; X and Y from the board's bottom-left corner, PCB bottom at Z = 0), so the board's own STEP export drops straight in |
| `daq_housing.fs` | The source: an Onshape FeatureScript that builds both parts |

GitHub shows the STL files in a 3D viewer, so you can look before you print.

**Changing the design.** In Onshape, create a Feature Studio, paste in `daq_housing.fs`,
then add the **DAQ housing** feature to a Part Studio. It has two options: roof labels on
or off, and the text of the button label (empty for none). Every dimension is in board
coordinates near the top of the file. If you change the board, move the matching numbers
here too.

## Printing

- **Orientation:** Base flat side down. Cap **roof down**: the screw lugs run the full
  height, so it needs no supports.
- **No supports** for either part.
- **Settings:** 0.2 mm layers, at least 3 walls (the label text is debossed 1 mm and the
  Cap's roof is 2 mm thick), 20 to 30 % infill.
- **Material:** PETG or ASA. A stand sits in the sun on test day, and PLA softens at about
  55 °C. PLA is fine for a bench unit.

## Hardware

| Qty | Part | Where |
|---|---|---|
| 7 | M3 heat-set insert, for a 4.0 mm hole up to 6 mm deep | 3 in the Base's board standoffs, 4 in its corner lugs |
| 3 | M3 × 6 mm screw | PCB to the Base |
| 4 | M3 × 10 mm screw | Cap to the Base, from the top through the counterbored lugs |
| 3 | 2 mm light pipe (or clear 1.75 mm filament), about 20 mm | LEDs to the roof; trim flush |
| 4 | Self-adhesive rubber foot, up to 10 mm across | Recesses under the Base |
| 1 | PBS-105 push-button, M7 (optional) | Right-wall turret. Not used by the firmware |

## Assembly

1. Press the seven inserts into the Base with a soldering iron.
2. Screw the board onto the three standoffs. Its top sits flush with the label shelves.
3. Push the light pipes into the Cap's collars and trim them flush with the roof.
4. Wire the terminals: battery and arm key on the left, igniters at the front, sensors at
   the back. Keep the arm key out and the igniters disconnected while wiring, as the roof
   says.
5. Lower the Cap on and fit the four M3 × 10 mm screws.
6. The SD header's pins stick out through the front wall, over a labelled channel in the
   Base. Plug the SD module (or a short cable to it) onto them from outside.

The open bays mean the Cap protects the electronics, not the wiring. Mount the case away
from the motor's exhaust and debris, and run the igniter leads separately from the load
cell cable.
