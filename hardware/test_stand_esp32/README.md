# Test stand DAQ PCB, rev A (ESP32)

![Board render, top](exports/test_stand_esp32_3D_top.png)

The data-acquisition and ignition board for the ARROW stand. An ESP32 DevKit V1 plugs into
it, and it carries everything else: a 32-bit ADC for the load cell, clean analog power, an
SD card header, two igniter channels behind an arm key, voltage and continuity sensing,
LEDs and a buzzer.

- **KiCad 10** project, 72 × 56 mm, 4 layers.
- **Status:** boards were made and assembled in late 2026, and the firmware in
  [`esp32_firmware/`](../../esp32_firmware) runs on them. The formal bench sign-off
  (checks B1 to B13 and P1 to P5 in [`BENCH_PROCEDURE.md`](../../BENCH_PROCEDURE.md)) is
  still open, so no motor has been fired from this board yet. Static fire 2 was recorded on
  the earlier hand-wired ESP32 + ADS1262 harness.
- **Firmware must match.** The pin map is in `esp32_firmware/config.h` on this branch.
  The `main` branch still has the old hand-wired pin map, which puts the SD card's clock
  and data on this board's igniter gates (GPIO25/26). **Never flash `main` onto this
  board.**

Read [`SAFETY_GUIDE.md`](../../SAFETY_GUIDE.md) before powering a board with igniters
connected.

## Files

| File | What it is |
|---|---|
| `test_stand_esp32.kicad_pro`, `.kicad_sch`, `.kicad_pcb` | The KiCad project. Open the `.kicad_pro` |
| `test_stand_esp32_BOM.csv` | Bill of materials with part numbers, sources and a note per part |
| `exports/test_stand_esp32_schematic.pdf` | The schematic, for reading without KiCad |
| `exports/test_stand_esp32-Fab_Drawing.pdf` | Fabrication drawing: outline, stack-up, drill table |
| `exports/test_stand_esp32_3D_top.png`, `_3D_iso.png` | Renders |

**Libraries.** Every symbol and footprint is embedded in the schematic and board, so the
project opens with a stock KiCad 10 install. Some 3D models (the ADS1262, the regulators,
the inductor, the DevKit and the pluggable terminal blocks) came from a personal library
through the `${CUSTOM_LIB_DIR}` path variable. They are not included because several are
vendor downloads. Without them the 3D viewer shows those parts as missing; nothing else
is affected.

**Checks.** With the files in this folder, KiCad's DRC reports 0 errors, 0 unconnected
pads and 0 schematic-parity issues. Six warnings remain, all silkscreen of the SD header J6
clipped by the board edge, which is harmless:

```
kicad-cli pcb drc --schematic-parity test_stand_esp32.kicad_pcb
```

## What is on the board

| Block | Parts | Notes |
|---|---|---|
| Controller | U4, ESP32 DevKit V1 (30-pin, WROOM-32) | Socketed in two 1×15 female headers. WiFi, USB, 3V3 |
| ADC | U3, TI ADS1262 | 32-bit delta-sigma. Load cell on AIN2/AIN3 at gain 32, 4800 SPS, sinc4. Ratiometric: the reference is the +5VA excitation rail on AIN0/AIN1. Its own SPI bus (VSPI) |
| Analog inputs | J2 to J5 | Every pair has a 10 kΩ + 2.2 nF differential and 220 pF common-mode RC filter. Only the load cell is sampled today |
| Analog power | U2, TPS7A4700 at 5.0 V | Low-noise LDO for AVDD, bridge excitation and the reference |
| Digital power | U1, TPS62130A, L1 | 5 V buck for the DevKit, LEDs, buzzer and SD module |
| Storage | J6 header for a microSD module | Its own SPI bus (HSPI), so a slow card can never stall the ADC |
| Ignition | Q20/Q21 CSD16327Q3, F2, J8, J9/J10 | Two low-side channels behind a 10 A fuse and an arm key |
| Sensing | 100k/10k dividers into ESP32 ADC1 | Arm key / pyro bus, battery, continuity of each igniter |
| Indicators | D10 to D12 (red, green, blue), BZ1 | Driven through IRLML6244 FETs (Q10 to Q13) from +5 V |

The full GPIO map, with net names, is in
[`esp32_firmware/README.md`](../../esp32_firmware/README.md#wiring-pcb-rev-a) and
`esp32_firmware/config.h`, which is the only place the firmware defines pins.

## Connectors

| Ref | Label | Pins | Type |
|---|---|---|---|
| J1 | BATT 3S | 1 +, 2 GND | 5.08 mm screw terminal. Main 3S LiPo. Pin 2 is the ground star |
| J8 | ARM KEY | 2 | 5.08 mm screw terminal. An external key switch or plug in series with the pyro bus |
| J9, J10 | IGNITER 1, 2 | 1 bus (+), 2 switched low side (−) | 5.08 mm screw terminals |
| J2 | LOAD CELL | 1 EXC+, 2 EXC−, 3 SIG+, 4 SIG− | 2.54 mm pluggable terminal |
| J3 | STRAIN BRIDGE | 1 EXC+, 2 EXC−, 3 SIG+, 4 SIG− | 2.54 mm pluggable terminal. Not sampled yet |
| J4 | PRESSURE | 1 +5 V, 2 GND, 3 SIG | For a 0.5 to 4.5 V ratiometric transducer. Not sampled yet |
| J5 | NTC | 2 | 10 kΩ NTC to GND. Not sampled yet |
| J6 | SD MODULE | GND, VCC, MISO, MOSI, SCK, CS | Right-angle 1×6 header in Catalex order. Check the order against your module |
| JP1 | SD supply | 3-pad jumper | Picks 5 V or 3V3 for the SD module |

The load cell used so far is a 300 kg S-type cell at 2 mV/V (Rudrra RSL-301). Any
4-wire bridge works; set its capacity and sensitivity in `config.h`, then calibrate it.
If your cell reads negative under thrust, flip `LOADCELL_INVERTED` rather than swapping
wires.

## Power

```
J1 battery ── Q1 (P-FET, reverse polarity) ──┬── F1 0.5 A PPTC ──┬── U1 buck ── +5V ──┬── D4 ── DevKit VIN
                                             │                   │                   ├── LEDs, buzzer
                                             │                   │                   └── JP1 ── SD module
                                             │                   └── U2 LDO ── +5VA ── ADS1262 AVDD, bridge excitation, reference
                                             └── F2 10 A ── J8 arm key ── PYRO_BUS ── J9.1 / J10.1
DevKit 3V3 (its own AMS1117) ── ADS1262 DVDD, pull-ups, SD module (JP1 option)
```

- **Use a 3S LiPo.** The firmware refuses to arm below 9.0 V on the pyro bus and warns
  below 10.5 V. The TVS diodes are 13 V parts, so do not go above 3S.
- **USB alone does not power the ADC.** +5VA, the LEDs and the buzzer all come from the
  battery. On USB only, the ADC has no analog supply and the start-up checks fail. D4 stops USB
  5 V from back-feeding the buck.
- **The pyro bus bypasses the PPTC.** F1 protects the electronics only. The igniter current
  goes through F2 and the key.
- **Grounding** follows the ADS1262 datasheet (sections 11 and 12): one solid ground plane
  on In1.Cu, the reference's negative side starred at AVSS (net tie NT2), and the pyro
  return brought back to J1 pin 2 on its own path (net tie NT5). Keep external wiring the
  same way: igniter return current must not share the load-cell cable.

## Ignition circuit

- Each igniter sits between the pyro bus (J9.1/J10.1) and a low-side NexFET (Q20/Q21),
  driven straight from a 3.3 V ESP32 pin (GPIO25/26). B5819W Schottkys clamp the igniter
  lead inductance, and an SMAJ13A TVS sits on the bus.
- **R73 and R77 (10 kΩ gate pull-downs) are mandatory.** They hold the gates off from power
  on until the firmware's first instruction, and through every reset.
- **The arm key J8 is the only hardware barrier.** With the key out, the bus has no
  supply, whatever the firmware does. With the key in, a fault that grounds an igniter's
  low side fires it immediately (see Known issues).
- **Continuity** is read on each igniter's low side through a 100k/10k divider, as a ratio
  to the bus. It needs the key in, and it cannot tell a good igniter from a dead short.
- The firmware ends every pulse from a hardware timer interrupt (5 s by default), and the
  gates are written LOW before they are made outputs. See
  [`SAFETY_GUIDE.md`](../../SAFETY_GUIDE.md) for the whole fail-safe chain.

## Assembly notes

- Footprints use KiCad's hand-solder pads; everything was hand-assembled. 0805 passives,
  the ADS1262 (TSSOP-28) and the regulators (QFN) are the fiddly parts. The QFNs need hot
  air or a hot plate for their thermal pads.
- **Strapping pins.** GPIO12 (buzzer) must be LOW at reset or the ESP32 picks 1.8 V flash
  and will not boot; R60 holds it LOW, so never fit a pull-up there. R44 and R26 pull
  GPIO15 and GPIO5 HIGH; R58 pulls GPIO2 LOW.
- **D3 is not fitted** (an optional AVDD clamp).
- The DevKit's antenna overhangs the board's top edge by about 5 mm. Keep metal away from
  it; the [enclosure](../enclosure) leaves it clear.
- Bring-up order, with no igniters and the key out: power from the battery, check +5V and
  +5VA, flash the firmware, then follow the bench procedure. The firmware's own
  [bring-up notes](../../esp32_firmware/README.md#bring-up-and-bench-sign-off-on-pcb-rev-a)
  list what each start-up check means.

## Known issues in rev A

Fix these in a rev B. Until then, work around them as described.

1. **An igniter fires the moment the key goes in if its low side is shorted to ground**
   (a pinched lead, a solder bridge, or a MOSFET that failed short). The key is the only
   thing between the battery and the igniter, and firmware cannot stop it.
   *Workaround:* the test-plug check in [`SAFETY_GUIDE.md`](../../SAFETY_GUIDE.md) before
   every arming. *Proper fix:* a high-side switch per channel, so a single fault cannot
   fire.
2. **Both igniters share one 10 A fuse (F2).** Two low-resistance igniters fired together
   from a full pack can blow it. Check the igniters' resistance before firing both.
3. **Continuity cannot see a bad contact.** Anything under about 27 kΩ reads `GOOD`, so a
   loose lead that passes only milliamps still looks fine. Meter each igniter at the
   terminal screws.
4. **Possible USB back-feed.** D4 keeps USB off the +5V rail, but if the DevKit has no
   diode of its own between USB VBUS and VIN, the battery can push about 4.7 V back out of
   the USB port. Check your DevKit, or unplug USB while the battery is connected.
5. **Only the load cell is sampled.** The strain, pressure and NTC inputs are wired and
   filtered, but the ADC would have to multiplex away from the load cell to read them.
6. **No button.** GPIO16 and GPIO17 are free, and the enclosure has a turret for an
   optional panel button, but the firmware does not use one.

## Making boards

Rev A was ordered as a bare board with these settings, which any common fab accepts:

| Setting | Value |
|---|---|
| Size | 72 × 56 mm, 1.0 mm corner radii |
| Stack-up | 4 layers, 1.6 mm FR-4, 1 oz copper on all layers. L1 signal, L2 solid GND, L3 signal and power, L4 signal |
| Minimums | 0.15 mm track and gap, 0.30 mm drill (vias 0.60 / 0.30 mm) |
| Holes | 3 × 3.2 mm NPTH for M3 mounting |
| Finish | HASL, any mask colour, vias tented |

Generate the Gerbers and drill files from the board, so they always match it:

```
kicad-cli pcb export gerbers --board-plot-params --output gerbers/ test_stand_esp32.kicad_pcb
kicad-cli pcb export drill --excellon-separate-th --output gerbers/ test_stand_esp32.kicad_pcb
```

Then zip the `gerbers/` folder for the fab. Files made this way match the ones rev A was
built from: every layer and both drill files are identical, except that one F.Cu track
segment is written in a different order. The BOM lists a part number and a source for
every part (mostly robu.in, an Indian distributor); the MPNs work with any distributor.
