# ARROW Motor Test Stand

> **SAFETY:** The pyro outputs can fire an igniter. Read [SAFETY_GUIDE.md](SAFETY_GUIDE.md)
> before wiring, powering or firing.

ARROW is a static-fire test stand for amateur solid rocket motors: a load cell, a custom
data-acquisition board, firmware that runs the countdown and fires the igniter by itself,
and a desktop app that controls it over WiFi from a safe distance and turns each burn into
a thrust curve, a motor class and a `.eng` file.

| Static fire 2: a J637 sugar motor | The DAQ board, PCB rev A |
|---|---|
| ![Thrust curve of static fire 2](data/static_fire_2/BURST_0005_plot_reconstructed.png) | ![PCB render](hardware/test_stand_esp32/exports/test_stand_esp32_3D_iso.png) |

## What it does

- **Measures thrust** with a 300 kg S-beam load cell and an ADS1262 32-bit ADC at
  4800 samples per second, ratiometric to the bridge excitation; 0.49 N rms noise per sample on the bench.
- **Captures the burn on the stand.** Every sample from 2 s before ignition to 12 s after
  goes to the SD card, then to the laptop as a CRC-checked copy.
- **Fires safely.** A hardware arm key on the igniter supply; ARM and FIRE are signed with
  a key the stand knows and cannot be replayed; the stand checks continuity, bus voltage
  and the key itself, runs the 30 s countdown, times the igniter pulse with a hardware
  timer, and aborts on its own if the laptop goes silent. See
  [how it fails safe](SAFETY_GUIDE.md#fail-safe-design-as-implemented-in-esp32_firmware).
- **Analyses it at once.** The app finds the burn, computes total impulse, peak and
  average thrust, burn time and the NAR class, and exports `.eng` for OpenRocket and
  RockSim, plus `.csv` and a plot.
- **Can be tried without hardware**: a simulated stand speaks the same protocol.

![The app's Stand page](docs/images/app/1_stand_idle.png)

## Status

A working project by one person, shared so others can learn from it or build on it. Be
clear about where it is:

| Part | State |
|---|---|
| Measurement chain (ADS1262, load cell, capture, analysis) | Proven on a live motor: [static fire 2](data/static_fire_2), J637, 700 N·s |
| PCB rev A | Built and running the wireless firmware; [known issues](hardware/test_stand_esp32/README.md#known-issues-in-rev-a) listed. The formal bench sign-off is not done yet |
| Wireless firmware and app | Complete and tested in simulation (about 280 tests, Monte Carlo fault injection); not yet fired on a motor |
| Enclosure | Designed for rev A; print-ready STL and 3MF, plus STEP |

Static fire 2 was run with an earlier firmware on a hand-wired harness. The current
firmware has not yet fired a motor; the [bench procedure](BENCH_PROCEDURE.md) comes first.

## Get started

**Try it in five minutes, no hardware:**

```
git clone https://github.com/AarnavKashvape2021/rocket-motor-test-stand.git
cd rocket-motor-test-stand
pip install -r desktop_app/requirements.txt
python tools/stand_sim.py --fast        # a simulated stand on 127.0.0.1:8765
python desktop_app/main.py              # in a second terminal
```

In the app's Settings, connect to `127.0.0.1:8765` with the passphrase
`arrow simulator passphrase`, then arm, hold to fire and watch the results arrive.

**Build one:** [`docs/getting-started.md`](docs/getting-started.md) walks through the
board, the firmware, the app, calibration and the bench checks.

**Just want the data?** [`data/static_fire_2`](data/static_fire_2) has the raw capture,
the `.eng` file and the script that recovers it.

## Repository map

| Path | What it is |
|---|---|
| [`esp32_firmware/`](esp32_firmware) | The stand's firmware (Arduino, ESP32 core 3.x). Pins and constants only in `config.h` |
| [`desktop_app/`](desktop_app) | The operator app (Python 3.11+, PyQt6) and the simulated stand |
| [`protocol/`](protocol) | `protocol_v3.json`, the one definition of the WiFi protocol; code is generated from it |
| [`tools/`](tools) | Simulator, secrets generator, protocol generator, bench helper, Monte Carlo runner |
| [`tests/`](tests) | pytest suite plus C++ and JavaScript protocol tests (`python -m pytest tests`) |
| [`hardware/`](hardware) | KiCad PCB and schematic, BOM, fab drawing, and the 3D-printed enclosure |
| [`data/`](data) | Static fire captures, analysis and the recovery script |
| [`docs/`](docs) | Architecture, data format, lessons learned, and the design specs |
| [`SAFETY_GUIDE.md`](SAFETY_GUIDE.md), [`BENCH_PROCEDURE.md`](BENCH_PROCEDURE.md) | Read before any live test |

## Documentation

| Document | For |
|---|---|
| [Getting started](docs/getting-started.md) | From the simulator to a bench-tested stand |
| [Architecture](docs/architecture.md) | How the firmware, protocol and app fit together, and how they are tested |
| [Data format](docs/data-format.md) | The SD files, the burst format, counts to newtons, and how a burn is analysed |
| [Lessons learned](docs/lessons-learned.md) | What went wrong and what it taught, from the ADC to the desktop shortcut |
| [Firmware](esp32_firmware/README.md) | Wiring, strapping pins, calibration, the serial heartbeat |
| [Desktop app](desktop_app/README.md) | The pages and how to use them |
| [PCB](hardware/test_stand_esp32/README.md) and [enclosure](hardware/enclosure/README.md) | Building the hardware |
| [Static fire 2](data/static_fire_2/README.md) | The results and how the data was recovered |

## Branches and history

**`feat/wireless-link` is the default branch and the current code.** It contains
everything above, and is open as PR #6 into the older `main`. The other branches are history:

| Ref | What it holds |
|---|---|
| `feat/wireless-link` | **Current.** Wireless firmware for PCB rev A, the new app, the hardware files, data and docs |
| `main` | The ESP32 firmware as of October 2026, USB serial only, wired for the hand-built harness. **Never flash it onto PCB rev A**: its pin map puts the SD card on the igniter gates |
| `fix/ads1262-interface-framing` | The ADS1262 fixes after static fire 2 (PR #5); included in `feat/wireless-link` |
| `feat/protocol-v3`, `feat/pcb-rev-a` | Steps on the way to `feat/wireless-link`, both included in it |
| `legacy/teensy` | Frozen: Teensy 4.1 firmware, ESP32-CAM Bluetooth/WiFi bridges, the Bluetooth-era app |
| `legacy/pico` | Frozen: Raspberry Pi Pico 2W (MicroPython and Arduino) with the original ARM/FIRE protocol |
| tag `snapshot/teensy-wifi-bridge` | Teensy + ESP32-CAM WiFi bridge + desktop TCP (`80cceb6`) |
| tag `snapshot/teensy-bt-bridge` | Teensy + ESP32-CAM Bluetooth bridge + desktop Bluetooth COM (`a5c0403`) |
| tag `snapshot/teensy-standalone` | Teensy standalone with the ADS1262 MODE1/MODE2 fixes (`38cf4da`) |
| tag `snapshot/pre-rebuild` | Everything, before the per-hardware split (`af13513`) |

## Project invariants

Rules every change keeps:

- Pins are defined only in `esp32_firmware/config.h`.
- Pyro gates default LOW, and the gate pull-downs (R73/R77 on the PCB) are mandatory.
- ARM only from IDLE, FIRE only from ARMED, with the arm key ON, the bus at 9 V or more,
  and igniter continuity. The stand enforces this, whatever the app does.
- The pulse cutoff never depends on the SD card, the radio or any task other than the
  hardware timer and its backup.
- The protocol is changed only in `protocol/protocol_v3.json`, then regenerated, and the
  Python simulator and the C++ `StandCore` change together.
- Units end to end: force in N, time in s, raw ADC in counts.

## License

Free to use, modify and share, including commercially, as long as you keep the credit:

| What | License |
|---|---|
| Firmware, app, tools, tests, scripts and docs | [MIT](LICENSE) |
| PCB and enclosure design files in [`hardware/`](hardware) | [CERN-OHL-P-2.0](hardware/LICENSE) |
| Test data, plots and reports in [`data/`](data) (the scripts there are MIT) | [CC BY 4.0](data/LICENSE) |

All three come with no warranty. Rocket motors and igniters can injure people: you are
responsible for how you build, test and use anything from this repository.
