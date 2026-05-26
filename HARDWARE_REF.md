# ORBIT Hardware Reference

Revision: 2.0

This guide defines physical architecture, wiring priorities, and validation checks for the ORBIT test stand.

> **SAFETY:** Keep igniter power physically disconnected while assembling or debugging logic subsystems.

## 1. System Architecture

ORBIT has three major hardware blocks:

1. Controller: Raspberry Pi Pico 2W
2. Measurement chain: ADS1262 + load cell
3. Ignition chain: MOSFET-switched igniter supply

The desktop app runs on a host PC and communicates with firmware over a serial/Bluetooth-style link, depending on deployment.

## 2. Power Topology

Use a controlled, low-noise logic path and a separate igniter energy path.

### Logic domain

- Pico 2W logic rail
- ADS1262 digital interface and control lines
- LED and buzzer indicators

### Ignition domain

- External igniter supply
- MOSFET switch stage
- Igniter leads and continuity path

Grounding should be deliberate and repeatable. Avoid arbitrary multiple return points in high-current wiring.

## 3. Core Wiring Groups

### ADS1262 SPI and control

See [PIN_REFERENCE.md](PIN_REFERENCE.md) for exact GPIO mapping.

### Load cell

- Differential signal to ADS1262 analog inputs
- Excitation rails and analog ground must be stable and low-noise
- Keep analog wiring away from ignition/high-current paths

### Ignition MOSFET path

- GPIO gate control through a gate resistor
- Gate pull-down is mandatory for safe boot/reset behavior
- Igniter current path and logic signal path should be physically separated

### Continuity sense path

- Routed to continuity ADC input defined in configuration
- Threshold interpretation done in firmware constants

## 4. Bring-Up Order

1. Verify wiring continuity with no igniter connected.
2. Power logic domain and confirm firmware boots safely.
3. Verify gate is LOW at idle and after reset.
4. Verify continuity classifications using known test conditions.
5. Only after all checks, connect igniter supply for controlled testing.

## 5. Hardware Validation Checklist

- No unexpected heating in power components at idle.
- ADS1262 communication is stable.
- Continuity status transitions are sensible.
- LED/buzzer indicators reflect system state.
- Ignition line is inactive outside commanded fire window.

## 6. Bill of Materials Guidance

Select components that preserve safety margin and measurement quality:

- Logic-level MOSFET suitable for ignition current
- Proper gate resistor and pull-down
- Stable power supply and decoupling for ADC/controller
- Appropriately rated connectors and wiring gauge for igniter current path

Use the active implementation spec for any hard numeric requirement updates.

## 7. Dual-Channel ADS1262 Setup

### Load Cell Channel (CH0)
- Input: AIN0(+), AIN1(−) differential
- PGA Gain: x32
- Reference: **Ratiometric** — connect REFP0 to Pico 3V3 rail; connect REFN0 to AGND

### Pressure Sensor Channel (CH1)
- Input: AIN2(+), AINCOM(−) single-ended
- PGA Gain: x1
- Reference: Internal 2.5V
- **Voltage divider required:** 0-5V sensor output → 10kΩ/10kΩ divider → AIN2 (max 2.5V at AIN2)

### SD Card (SPI1)
- Module: Standard SPI SD card breakout, FAT32 formatted
- Pins: SCK=GPIO10, MOSI=GPIO11, MISO=GPIO8, CS=GPIO9
- Required Arduino library: `SD` (built into Arduino IDE)
- Required MicroPython module: `sdcard` (copy `sdcard.py` from MicroPython lib to Pico)

## 8. Scope Boundaries

This document owns physical integration guidance.

For protocol, setup, and software behavior, use:
- [PROTOCOL_REFERENCE.md](PROTOCOL_REFERENCE.md)
- [FIRMWARE_SETUP.md](FIRMWARE_SETUP.md)
- [DESKTOP_APP_SETUP.md](DESKTOP_APP_SETUP.md)
- [SAFETY_GUIDE.md](SAFETY_GUIDE.md)
- [plan.md](plan.md)
