# ARROW Motor Test Stand: Teensy 4.1 (frozen archive)

> **FROZEN ARCHIVE (`legacy/teensy`).** Reference only; no new features. Active development is on `main` (ESP32 DevKit). The Pico 2W generation is on `legacy/pico`.

> **SAFETY:** The pyro outputs can fire an igniter. Read [SAFETY_GUIDE.md](SAFETY_GUIDE.md) before wiring, powering, or pressing the button.

## What is here

| Path | What it is |
|---|---|
| `teensy_firmware/` | Standalone, button-triggered firmware: ADS1262 load cell + strain bridge, MLX90614, SD logging, burst capture |
| `teensy_calibration/` | Standalone calibration sketch (+ `ads1262_test/` register bring-up) — never flash alongside the firmware |
| `esp32_bt_bridge/`, `esp32_wifi_bridge/` | ESP32-CAM UART↔BT / UART↔TCP bridges from the wireless era. **Inactive:** `teensy_firmware` no longer uses `comms.cpp` |
| `desktop_app/` | PyQt6 operator app from the BT-bridge era (ARM/FIRE protocol). **Not compatible** with the standalone firmware (see Known issues) |

## Build

- Board: **Teensy 4.1**, FQBN `teensy:avr:teensy41` (Teensyduino 1.62).
- Libraries that are **not** bundled with Teensyduino:
  - `Watchdog_t4`: https://github.com/tonton81/WDT_T4
  - `DFRobot_MLX90614`: install via Library Manager
- `arduino-cli compile --fqbn teensy:avr:teensy41 teensy_firmware`
- USB serial at 115200 for the `[ARROW]` debug log.

## Sequence

```
IDLE --button (pin 7)--> COUNTDOWN 25 s (red 2 Hz) --> WARNING 5 s (red solid + buzzer)
     --> FIRING: both gates (pins 23, 22) HIGH for 2 s; 7 s burst capture (LC + strain)
     --> POSTBURN 20 s (blue solid) --> IDLE
```
Pressing the button again during COUNTDOWN or WARNING cancels back to IDLE.

## Other eras of this hardware

| Tag | Commit | Configuration |
|---|---|---|
| `snapshot/teensy-wifi-bridge` | `80cceb6` | Teensy + ESP32-CAM WiFi bridge + desktop TCP client |
| `snapshot/teensy-bt-bridge` | `a5c0403` | Teensy + ESP32-CAM BT bridge + desktop BT COM client (pre-dates the MODE1/MODE2 fixes) |
| `snapshot/teensy-standalone` | `38cf4da` | Same Teensy firmware as this branch |
| `snapshot/pre-rebuild` | `af13513` | Everything before the per-hardware split |

## Known issues (not fixed; archive is frozen)

- **ADS1262 read framing.** `configure()` writes `INTERFACE = 0x08` (`config.h:209`, `ads1262.cpp:63`). Per datasheet SBAS661C Table 9-37, bit 3 is TIMEOUT and bit 2 is STATUS, so 0x08 **disables** the status byte. The driver still decodes `[STATUS][D1..D4]` (`ads1262.cpp:156-165`). As a result:
  - "status" is really the data MSB.
  - Every `raw` value is the true code shifted left 8 bits (about 256× and wrapping), with the low byte filled by whatever the chip clocks out next.
  - Logged forces and the PGA/REF "alarm" flags are not trustworthy.
  - Present since `4dbcb1d`, and in `teensy_calibration`.
  - Fix if revived: write `INTERFACE = 0x04` (status on, no checksum) so the existing 5-byte decode lines up, then confirm with a register read-back.
- **Desktop state enum mismatch.** The desktop app uses 0x01 = ARMED and 0x02 = FIRING; this firmware uses 0x01 = COUNTDOWN, 0x02 = WARNING, 0x03 = FIRING. If comms were re-enabled, the app would label COUNTDOWN as ARMED and enable its FIRE button (`desktop_app/ui/arm_panel.py:151`). Reconcile the enums before any reactivation.
- **No hardware pulse cutoff.** The gate pulse is ended by `Ignition::update()` in the main loop. A stalled loop is caught only by the 8 s hardware watchdog reset, after which the external pull-downs hold the gates LOW. (The ESP32 build on `main` adds a hardware-timer cutoff.)
- **No continuity sensing.** `checkContinuity()` always returns `CONT_GOOD`.
