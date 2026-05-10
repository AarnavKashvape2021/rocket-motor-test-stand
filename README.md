# ORBIT Motor Test Stand

ORBIT is a dual-target rocket motor test stand platform:
- Pico firmware for safety-critical sampling and ignition control
- Desktop Qt app for operation, live plotting, and result export

This repository includes both MicroPython firmware and Arduino firmware, plus a Python desktop application.

> **SAFETY:** Ignition hardware can trigger pyrotechnic devices. Review the safety guide before wiring, powering, arming, or firing.

## Documentation Map

Use these documents in this order:

1. [SAFETY_GUIDE.md](SAFETY_GUIDE.md)
2. [Hardware Ref.md](Hardware%20Ref.md)
3. [PIN_REFERENCE.md](PIN_REFERENCE.md)
4. [PROTOCOL_REFERENCE.md](PROTOCOL_REFERENCE.md)
5. [FIRMWARE_SETUP.md](FIRMWARE_SETUP.md)
6. [DESKTOP_APP_SETUP.md](DESKTOP_APP_SETUP.md)
7. [plan.md](plan.md)

### What Each Document Owns

| Document | Purpose | Source of truth for |
|---|---|---|
| [SAFETY_GUIDE.md](SAFETY_GUIDE.md) | Safety model and failure handling | Arming/firing constraints and force-safe rules |
| [Hardware Ref.md](Hardware%20Ref.md) | Wiring and hardware architecture | Physical power/wiring guidance |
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

1. Wire hardware per [Hardware Ref.md](Hardware%20Ref.md)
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
