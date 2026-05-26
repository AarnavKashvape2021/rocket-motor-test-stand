# Pin Reference

This document is the central pin mapping reference for both firmware targets.

> **WARNING:** Never hardcode pin numbers in module code. Change pins only in config files.

## Authoritative Config Files

- MicroPython: `pico_firmware/config.py`
- Arduino: `pico_firmware_arduino/config.h`

These two files must stay synchronized.

## GPIO Map

| Subsystem | Function | GPIO | MicroPython Constant | Arduino Constant |
|---|---|---:|---|---|
| SPI | MISO / DOUT-DRDY | 0 | `SPI_MISO` | `SPI_MISO_PIN` |
| SPI | Chip Select | 1 | `SPI_CS` | `SPI_CS_PIN` |
| SPI | SCLK | 2 | `SPI_SCK` | `SPI_SCK_PIN` |
| SPI | MOSI / DIN | 3 | `SPI_MOSI` | `SPI_MOSI_PIN` |
| ADS1262 | START/SYNC | 4 | `ADS_START_PIN` | `ADS_START_PIN` |
| ADS1262 | RESET (active LOW) | 5 | `ADS_RESET_PIN` | `ADS_RESET_PIN` |
| ADS1262 | DRDY IRQ | 6 | `ADS_DRDY_PIN` | `ADS_DRDY_PIN` |
| Ignition | MOSFET gate | 7 | `MOSFET_GATE_PIN` | `MOSFET_GATE_PIN` |
| SD Card (SPI1) | MISO | 8 | `SD_MISO_PIN` | `SD_MISO_PIN` |
| SD Card (SPI1) | Chip Select | 9 | `SD_CS_PIN` | `SD_CS_PIN` |
| SD Card (SPI1) | SCLK | 10 | `SD_SCK_PIN` | `SD_SCK_PIN` |
| SD Card (SPI1) | MOSI | 11 | `SD_MOSI_PIN` | `SD_MOSI_PIN` |
| Status | ARM LED | 14 | `LED_RED_PIN` | `LED_RED_PIN` |
| Status | SAFE LED | 15 | `LED_GREEN_PIN` | `LED_GREEN_PIN` |
| Status | BT LED | 16 | `LED_BLUE_PIN` | `LED_BLUE_PIN` |
| Status | Buzzer | 17 | `BUZZER_PIN` | `BUZZER_PIN` |
| Continuity | ADC input | 26 | `CONTINUITY_PIN` | `CONTINUITY_PIN` |

## Pin Constraints

1. SPI0 bus (GPIO 0–3) is dedicated to ADS1262; do not change casually.
2. SPI1 bus (GPIO 8–11) is dedicated to the SD card module.
3. Continuity input must remain on an ADC-capable GPIO.
4. MOSFET gate (GPIO 7) must preserve safe-default (LOW) behavior at boot/reset.
5. GPIO 10 is now SD_SCK — it is no longer the ignition gate. Do not assume the old mapping.

## Pin Change Procedure

1. Edit `pico_firmware/config.py`.
2. Apply the same change in `pico_firmware_arduino/config.h`.
3. Confirm safety constraints still hold.
4. Rebuild/redeploy firmware target(s).
5. Verify continuity and state behavior in a safe test setup.

## Validation Checklist

- No module code contains hardcoded pin literals.
- Ignition gate still defaults LOW.
- ADS1262 comms still function after changes.
- Continuity classification still matches expected thresholds.

## Related Docs

- [Hardware Ref.md](Hardware%20Ref.md)
- [SAFETY_GUIDE.md](SAFETY_GUIDE.md)
- [FIRMWARE_SETUP.md](FIRMWARE_SETUP.md)
- [plan.md](plan.md)
