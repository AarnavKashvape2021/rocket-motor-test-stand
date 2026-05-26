# Firmware Setup

This project supports two firmware targets:
- MicroPython: `pico_firmware/`
- Arduino (Earle Philhower core): `pico_firmware_arduino/`

Use one target at a time on the Pico 2W.

> **TIP:** Keep pin and protocol constants synchronized across both targets.

## 1. Common Prerequisites

1. Raspberry Pi Pico 2W board
2. USB data cable
3. Access to this repository
4. Hardware wired per [Hardware Ref.md](Hardware%20Ref.md)
5. Pin map confirmed in [PIN_REFERENCE.md](PIN_REFERENCE.md)

## 2. MicroPython Target (`pico_firmware/`)

### What it contains

- State machine, ignition control, ADS1262 interface, comms, watchdog

### Flash and deploy

1. Flash MicroPython firmware to Pico 2W (UF2 method).
2. Copy all files from `pico_firmware/` to the board filesystem.
3. Ensure `main.py` is present on the board.

### Validate startup behavior

1. Board boots without exception.
2. MOSFET gate remains LOW at boot.
3. State machine starts in `STATE_IDLE`.

## 3. Arduino Target (`pico_firmware_arduino/`)

### What it contains

- Equivalent subsystem modules (`ads1262`, `comms`, `ignition`, `state_machine`, `watchdog`)

### Build/upload

1. Open `pico_firmware_arduino/pico_firmware_arduino.ino` in Arduino IDE.
2. Select board: Raspberry Pi Pico 2W (Earle Philhower core).
3. Build and upload.

### Validate startup behavior

1. Firmware starts and enters idle-safe mode.
2. Ignition output is safe by default.
3. Protocol packets match [PROTOCOL_REFERENCE.md](PROTOCOL_REFERENCE.md).

## 4. Configuration Rules

All GPIO and protocol constants are centralized:

- MicroPython: `pico_firmware/config.py`
- Arduino: `pico_firmware_arduino/config.h`

When changing pins:

1. Update both files.
2. Re-check safety constraints.
3. Rebuild/redeploy both targets before testing.

## 5. Post-Change Verification Checklist

1. Continuity classification still behaves as expected.
2. Arm/fire/disarm transitions remain gated.
3. Force-safe behavior still works on disconnect, timeout, and exceptions.
4. Desktop app can parse and act on packets without CRC or framing errors.

## 6. SD Card Setup

1. Format SD card as FAT32
2. Insert into SPI SD module wired to GPIO 8-11
3. Arduino: `SD.h` is bundled with the IDE — no extra install needed
4. MicroPython: copy `sdcard.py` from the MicroPython extras repo to the Pico root filesystem

Log files are created as `ORBIT_<boot_ms>.csv` on the SD card root.
Timestamps are relative to boot (microseconds). No RTC is present.

## 7. Related Docs

- [plan.md](plan.md)
- [SAFETY_GUIDE.md](SAFETY_GUIDE.md)
- [PIN_REFERENCE.md](PIN_REFERENCE.md)
- [PROTOCOL_REFERENCE.md](PROTOCOL_REFERENCE.md)
