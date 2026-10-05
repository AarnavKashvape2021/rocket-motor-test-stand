# ARROW Motor Test Stand

> **FROZEN ARCHIVE: Raspberry Pi Pico 2W (`legacy/pico`).** This branch is kept for reference only and gets no new features. Active development is on `main` (ESP32 DevKit). The Teensy 4.1 generation is on `legacy/teensy`. Read [Known issues](#known-issues-in-this-archive) before flashing anything from here.

ARROW is a dual-target rocket motor test stand platform:
- Pico firmware for safety-critical sampling and ignition control
- Desktop Qt app for operation, live plotting, and result export

This repository includes both MicroPython firmware and Arduino firmware, plus a Python desktop application.

> **SAFETY:** Ignition hardware can trigger pyrotechnic devices. Review the safety guide before wiring, powering, arming, or firing.

## Documentation Map

Use these documents in this order:

1. [SAFETY_GUIDE.md](SAFETY_GUIDE.md)
2. [HARDWARE_REF.md](HARDWARE_REF.md)
3. [PIN_REFERENCE.md](PIN_REFERENCE.md)
4. [PROTOCOL_REFERENCE.md](PROTOCOL_REFERENCE.md)
5. [FIRMWARE_SETUP.md](FIRMWARE_SETUP.md)
6. [DESKTOP_APP_SETUP.md](DESKTOP_APP_SETUP.md)
7. [plan.md](plan.md)

### What Each Document Owns

| Document | Purpose | Source of truth for |
|---|---|---|
| [SAFETY_GUIDE.md](SAFETY_GUIDE.md) | Safety model and failure handling | Arming/firing constraints and force-safe rules |
| [HARDWARE_REF.md](HARDWARE_REF.md) | Wiring and hardware architecture | Physical power/wiring guidance |
| [PIN_REFERENCE.md](PIN_REFERENCE.md) | Central pin map and pin-change process | GPIO assignments in both firmware targets |
| [PROTOCOL_REFERENCE.md](PROTOCOL_REFERENCE.md) | Packet framing and payloads | Host-device protocol and CRC behavior |
| [FIRMWARE_SETUP.md](FIRMWARE_SETUP.md) | Firmware workflows | Build/flash/run for MicroPython and Arduino |
| [DESKTOP_APP_SETUP.md](DESKTOP_APP_SETUP.md) | Desktop app setup and operation | Python environment and GUI run flow |
| [plan.md](plan.md) | Implementation specification | Canonical implementation details when docs conflict |

## Repository Layout

```
2nd/
|- pico_firmware/           # MicroPython firmware (Pico 2W)
|- pico_firmware_arduino/   # Arduino firmware (Pico 2W)
|- desktop_app/             # Python 3.11 + PyQt6 operator application
|- plan.md                  # Authoritative implementation spec
`- *.md                     # Documentation
```

## Quick Start

### 1) Desktop App

```powershell
cd desktop_app
pip install -r requirements.txt
python main.py
```

### 2) Firmware

Follow [FIRMWARE_SETUP.md](FIRMWARE_SETUP.md) for your target:
- MicroPython: `pico_firmware/`
- Arduino: `pico_firmware_arduino/`

### 3) Connect and Operate

1. Wire hardware per [HARDWARE_REF.md](HARDWARE_REF.md)
2. Confirm pins in [PIN_REFERENCE.md](PIN_REFERENCE.md)
3. Start app and connect to COM port
4. Verify continuity is GOOD before ARM
5. ARM, FIRE, then review/export results

## Project Invariants

- Never hardcode pins in modules; define pins only in config files.
- Keep protocol constants and packet formats synchronized between firmware and desktop app.
- Keep MOSFET gate safe by default (LOW at boot/reset).
- Preserve force-safe behavior on disconnect, timeout, watchdog, and exceptions.

## Current Status

- Firmware and desktop app source are present and runnable.
- `plan.md` remains the authoritative implementation specification.
- Legacy redundant usage documentation has been removed in favor of this modular doc set.

## Known issues in this archive

Fixed when this branch was archived (2026-10-05):
- **ADS1262 MODE2 field order.** Both drivers wrote MODE2 as `(DR << 4) | GAIN`. Datasheet SBAS661C Table 9-40 is `BYPASS[7] | GAIN[6:4] | DR[3:0]`, so the old value bypassed the PGA and ran the ADC at 50 SPS. It now writes `(GAIN << 4) | DR`, which is 0x5C for gain 32 at 7200 SPS. This is the same bug as Teensy commit `38cf4da`. `tests/firmware/test_ads1262.py` now covers it.
- **ADS1262 MODE1 never written.** The filter sat at the power-on FIR default. It now writes 0x00 (sinc1), as in Teensy commit `c6a4db1`.
- **Test suite isolation.** The firmware tests left stub `time`/`config` modules in `sys.modules`, so `pytest tests` failed when run as one suite. `python -m pytest tests` now runs green in one invocation.

Not fixed (archive is frozen):
- **ADS1262 read framing / CRC.** The drivers write `INTERFACE = 0x0C`, which per datasheet Table 9-37 is TIMEOUT + STATUS with the checksum byte **disabled**. They then read 7 bytes and verify a CRC-16 over bytes 5–6, but the ADS1262 checksum is a single byte. From the datasheet, the check should reject every sample; this has not been verified on hardware. `test_read_data_7byte_crc_pass` encodes the same CRC-16 assumption, so a passing test does not validate the framing. Fix if revived: write `INTERFACE = 0x05` (STATUS + checksum), read `[STATUS][D1..D4][CHK]`, and verify the 8-bit checksum as the datasheet specifies.
- **MODE0 comment is wrong.** `MODE0 = 0x02` is commented as "input chop", but per Table 9-38 CHOP is bits [5:4]. The value 0x02 sets a 17 µs conversion DELAY with chop disabled.
