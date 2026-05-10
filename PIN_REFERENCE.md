# Pin Configuration Reference

## Quick Overview

**Location:** All pin assignments are centralized in two files:
- **MicroPython:** [`pico_firmware/config.py`](pico_firmware/config.py)
- **Arduino:** [`pico_firmware_arduino/config.h`](pico_firmware_arduino/config.h)

Both files define pins identically; change either one and update the other to match.

---

## Pin Assignments

### SPI Bus (ADS1262 Data Acquisition)
| Function | GPIO | Python Constant | C++ Constant |
|----------|------|-----------------|--------------|
| MISO (data out) | 0 | `SPI_MISO` | `SPI_MISO_PIN` |
| Chip Select | 1 | `SPI_CS` | `SPI_CS_PIN` |
| Clock | 2 | `SPI_SCK` | `SPI_SCK_PIN` |
| MOSI (data in) | 3 | `SPI_MOSI` | `SPI_MOSI_PIN` |

### ADS1262 Control Pins
| Function | GPIO | Python Constant | C++ Constant |
|----------|------|-----------------|--------------|
| START/SYNC | 4 | `ADS_START_PIN` | `ADS_START_PIN` |
| RESET (active LOW) | 5 | `ADS_RESET_PIN` | `ADS_RESET_PIN` |
| Data Ready IRQ | 6 | `ADS_DRDY_PIN` | `ADS_DRDY_PIN` |

### Ignition & Continuity
| Function | GPIO | Python Constant | C++ Constant | Notes |
|----------|------|-----------------|--------------|-------|
| MOSFET Gate | 10 | `MOSFET_GATE_PIN` | `MOSFET_GATE_PIN` | HIGH = fire, LOW = safe (default) |
| Continuity Sense | 26 | `CONTINUITY_PIN` | `CONTINUITY_PIN` | ADC0 input (12-bit) |

### Status Indicators
| Function | GPIO | Python Constant | C++ Constant |
|----------|------|-----------------|--------------|
| Red LED (ARM) | 14 | `LED_RED_PIN` | `LED_RED_PIN` |
| Green LED (SAFE) | 15 | `LED_GREEN_PIN` | `LED_GREEN_PIN` |
| Blue LED (BT) | 16 | `LED_BLUE_PIN` | `LED_BLUE_PIN` |
| Buzzer | 17 | `BUZZER_PIN` | `BUZZER_PIN` |

---

## How to Change a Pin

### Step 1: Edit the Configuration File
Edit either config file (or both to keep them in sync):
- [pico_firmware/config.py](pico_firmware/config.py) — MicroPython
- [pico_firmware_arduino/config.h](pico_firmware_arduino/config.h) — Arduino

Example: To move MOSFET_GATE from GPIO 10 to GPIO 11:
```python
# pico_firmware/config.py
MOSFET_GATE_PIN = 11  # was 10
```

```cpp
// pico_firmware_arduino/config.h
constexpr uint8_t MOSFET_GATE_PIN = 11;  // was 10
```

### Step 2: Verify Safety
- **MOSFET gate** must default LOW on boot for safety; check that pull-down exists
- **SPI pins** (0-3) cannot be changed without updating SPI initialization in `ads1262.py` / `ads1262.cpp`
- **ADC pins** must use ADC-capable GPIO (e.g., 26-29)

### Step 3: Rebuild
Rebuild both firmware targets:
```bash
# MicroPython
./build_pico.sh

# Arduino
./build_arduino.sh  # (or upload via Arduino IDE)
```

---

## Design Principles

1. **Single Source of Truth:** Pins defined in config files only; no hardcoding elsewhere
2. **Shared Constants:** All modules import pin constants; changing config propagates automatically
3. **Grouped Organization:** Pins grouped by subsystem (SPI, ADS1262, Ignition, LEDs)
4. **Clear Defaults:** Every pin has a comment explaining its purpose and any active-level logic
5. **Hardware Safety:** MOSFET gate design ensures LOW on boot; other pins are passive

---

## Hardware Constraints

- **SPI pins (0-3):** Fixed by Pico SPI0 hardware; cannot be reassigned
- **Continuity ADC (26):** Must use ADC0 (GPIO 26); other ADC pins are 27, 28, 29
- **MOSFET gate (10):** Requires external 10kΩ pull-down for safety during boot
- **DRDY (6):** Used as GPIO interrupt; must be able to source/sink digital input current

---

## Version History

| Date | Change |
|------|--------|
| 2026-05-10 | Created centralized pin reference; enhanced config.py and config.h headers |
