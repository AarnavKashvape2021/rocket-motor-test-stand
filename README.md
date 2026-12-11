# ARROW Motor Test Stand

> **SAFETY:** The pyro outputs can fire an igniter. Read [SAFETY_GUIDE.md](SAFETY_GUIDE.md) before wiring, powering, or firing.

ARROW is a static-fire test stand for small solid rocket motors. The active hardware is an **ESP32 DevKit v1** with an **ADS1262** 32-bit ADC reading one load cell (Rudrra RSL-301, 300 kg). It runs on the test stand DAQ PCB rev A (`PCBs/test_stand_esp32`). The firmware is standalone and commanded over USB serial: type `FIRE` with the arm key in and igniter continuity, and it counts down, fires the igniters that have continuity, and captures the burn to SD at 4800 SPS.

## Repository layout (this branch)

| Path | What it is |
|---|---|
| `esp32_firmware/` | Firmware: dual-core ADC/SD/state-machine tasks, burst capture, ignition. **Start with [esp32_firmware/README.md](esp32_firmware/README.md)** (wiring, strapping pins, file formats) |
| `esp32_firmware/tools/decode_burst.py` | Converts `BURST_nnnn.bin` (+ `.json` sidecar) to CSV |
| `esp32_firmware/tools/throughput_test/`, `lc_test/`, `spi_diag/` | Bring-up sketches: ADC→SD throughput, load-cell live plot, SPI link diagnostic (pins mirror `config.h`) |
| `desktop_app/` | PyQt6 operator app. **Not yet compatible with this firmware.** It speaks the older ARM/FIRE packet protocol, and the ESP32 firmware has no radio link yet. It is being rebuilt with WiFi/BT transport |
| `tests/` | Desktop packet tests (`python -m pytest tests`) |

## Quick start

```
arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware
arduino-cli upload  --fqbn esp32:esp32:esp32doit-devkit-v1 -p COM<N> esp32_firmware
python esp32_firmware/tools/decode_burst.py BURST_0001.bin
```

## Branches and history

| Ref | What it holds |
|---|---|
| `main` | ESP32 DevKit (this branch). WiFi link, plus Bluetooth as a build-time transport option, planned |
| `legacy/teensy` | Frozen: Teensy 4.1 standalone firmware, ESP32-CAM BT/WiFi bridges, BT-era desktop app |
| `legacy/pico` | Frozen: Raspberry Pi Pico 2W (MicroPython + Arduino) with the original ARM/FIRE desktop protocol |
| tag `snapshot/teensy-wifi-bridge` | Teensy + ESP32-CAM WiFi bridge + desktop TCP (`80cceb6`) |
| tag `snapshot/teensy-bt-bridge` | Teensy + ESP32-CAM BT bridge + desktop BT COM (`a5c0403`) |
| tag `snapshot/teensy-standalone` | Teensy standalone with the ADS1262 MODE1/MODE2 fixes (`38cf4da`) |
| tag `snapshot/pre-rebuild` | Everything, before the per-hardware split (`af13513`) |

## Project invariants

- Pins are defined only in `esp32_firmware/config.h`.
- Pyro gates default LOW, and the gate pull-downs (R73/R77 on the PCB) are mandatory. FIRE needs the arm key ON and igniter continuity.
- The pulse cutoff never depends on the SD card or on any task other than the hardware timer and its backup.
- Units end to end: force in N, time in s, raw ADC in counts.
