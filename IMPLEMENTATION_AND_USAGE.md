# ORBIT Motor Test Stand: Implementation & Usage Guide

## Pico Firmware Overview
- **Location:** `pico_firmware/`
- **Language:** MicroPython (Raspberry Pi Pico 2W)
- **Main Responsibilities:**
  - Reads force sensor data via ADS1262 ADC
  - Manages ignition, arming, and safety state machine
  - Handles communication with desktop app (USB serial)
  - Ensures safety: ignition output defaults LOW, watchdog/timeout disables outputs
- **Key Modules:**
  - `main.py`: Entry point, launches state machine and comms
  - `ads1262.py`: ADC driver
  - `ignition.py`: Controls MOSFET for ignition
  - `state_machine.py`: Handles arming, firing, disarming logic
  - `comms.py`: Packet protocol (framing, CRC, little-endian fields)
  - `watchdog.py`: Monitors for faults, enforces safe state

## Desktop App Overview
- **Location:** `desktop_app/`
- **Language:** Python 3.11 (Qt UI)
- **Main Responsibilities:**
  - Connects to Pico via USB serial
  - Provides UI for arming, firing, calibration, and live plotting
  - Receives and logs force data, exports results
  - Enforces safety gating in UI (cannot fire unless armed, etc.)
- **How to Use:**
  1. **Install dependencies:**
     - `pip install -r desktop_app/requirements.txt`
  2. **Run the app:**
     - `python desktop_app/main.py`
  3. **Connect Pico:**
     - Use the UI to select the correct serial port
  4. **Operation:**
     - Arm system, check continuity, fire when ready
     - View live force plot, export results after test
  5. **Safety:**
     - Emergency stop and force-safe actions always available

## References
- See `plan.md` for full implementation details
- See `Hardware Ref.md` for hardware wiring and limits
