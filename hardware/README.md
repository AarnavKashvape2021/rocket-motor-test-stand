# Hardware

| Folder | What it is |
|---|---|
| [`test_stand_esp32/`](test_stand_esp32) | The DAQ and ignition PCB, rev A: KiCad 10 project, BOM, schematic PDF, fab drawing, renders, and the board's known issues |
| [`enclosure/`](enclosure) | The 3D-printed case for that board: STL, 3MF and STEP, plus the Onshape FeatureScript source |

![Board render](test_stand_esp32/exports/test_stand_esp32_3D_iso.png)

## The whole stand

The electronics are one part of the stand. For a test you also need:

- **A load cell** between the motor and a rigid frame. Static fire 2 used a 300 kg S-type
  cell at 2 mV/V (Rudrra RSL-301) and peaked at 1375 N, under half its range. Leave a
  similar margin.
- **A frame** that holds the motor's axis on the cell's axis and cannot move sideways. Any
  side load or flexing shows up as thrust error.
- **A 3S LiPo** for the board and the igniters, and an **arm key**: a key switch or a plug
  wired into J8. It is the only hardware barrier between the battery and the igniters, so
  keep it on a lanyard with the operator.
- **A laptop with WiFi** running the [desktop app](../desktop_app).
- **A microSD module** (SPI, Catalex pin order) and a card. The stand will not arm without
  one.

The mechanical parts of the stand (frame, motor mount, load-cell adapter) are not in this
repository.

Before any of it goes near a motor, read [`SAFETY_GUIDE.md`](../SAFETY_GUIDE.md) and run
the bench checks in [`BENCH_PROCEDURE.md`](../BENCH_PROCEDURE.md).

## License

The design files in this folder (KiCad project, BOM, drawings, renders, STL, 3MF, STEP and
the FeatureScript) are licensed under the CERN Open Hardware Licence Version 2,
Permissive ([`LICENSE`](LICENSE), CERN-OHL-P-2.0). You may use, modify, make and sell
boards and enclosures from them; keep the copyright and licence notices. They are
provided without any warranty.
