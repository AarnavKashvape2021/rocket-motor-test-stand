# ADS1262 Enhancement Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Extend the ARROW firmware from single-channel load cell acquisition to dual-channel (load cell + pressure) with SD card logging, DRDY interrupt, ADS1262 STATUS byte, filter pipeline (median + IIR), SYOCAL/chop, and all three requirement tiers — for both Arduino (primary) and MicroPython targets.

**Architecture:** Option A — extend existing module boundaries, add two new focused modules (`sampler`, `sd_logger`). `ads1262` stays as pure hardware driver. `sampler` owns channel alternation and the filter pipeline. `sd_logger` owns RAM buffering and SD flush.

**Tech Stack:** Arduino (Earle Philhower RP2350 core ≥ 4.x), MicroPython (RP2350), ADS1262 SPI, SPI1 SD card (SD.h Arduino / machine.SDCard MicroPython), CRC-16/CCITT.

**Spec:** `docs/superpowers/specs/2026-05-26-ads1262-enhancement-design.md`

---

## File Map

| Action | File | Responsibility |
|---|---|---|
| Modify | `pico_firmware/config.py` | New pins, channel constants, filter/SD params |
| Modify | `pico_firmware_arduino/config.h` | Same, C++ equivalents |
| Modify | `pico_firmware/ads1262.py` | ID check, sfocal, STATUS byte, set_channel, DRDY IRQ |
| Modify | `pico_firmware_arduino/ads1262.h` | Same — new method signatures, AdcSample struct |
| Modify | `pico_firmware_arduino/ads1262.cpp` | Same — implementations |
| Create | `pico_firmware/sampler.py` | Dual-channel orchestration + filter pipeline |
| Create | `pico_firmware_arduino/sampler.h` | Same — header |
| Create | `pico_firmware_arduino/sampler.cpp` | Same — implementation |
| Create | `pico_firmware/sd_logger.py` | RAM buffer + SD flush + event log |
| Create | `pico_firmware_arduino/sd_logger.h` | Same — header |
| Create | `pico_firmware_arduino/sd_logger.cpp` | Same — implementation |
| Modify | `pico_firmware/calibration.py` | Dual-channel offset in cal file |
| Modify | `pico_firmware_arduino/calibration.h` | Same |
| Modify | `pico_firmware_arduino/calibration.cpp` | Same |
| Modify | `pico_firmware/main.py` | Wire sampler + sd_logger, DRDY IRQ, PKT_DATA extension |
| Modify | `pico_firmware_arduino/pico_firmware_arduino.ino` | Same |
| Modify | `desktop_app/core/config_shared.py` | New PKT_DATA payload constants |
| Modify | `desktop_app/core/comms.py` | Parse new 15-byte PKT_DATA payload |
| Modify | `PIN_REFERENCE.md` | MOSFET pin change + new SD/pressure pins |
| Modify | `HARDWARE_REF.md` | Voltage divider, REFP0 wiring, SD card |
| Create | `tests/firmware/test_config.py` | Config constant assertions |
| Create | `tests/firmware/test_ads1262.py` | CRC/ID/channel logic |
| Create | `tests/firmware/test_sampler.py` | Median, IIR, clip, zero-mean |
| Create | `tests/firmware/test_sd_logger.py` | Buffer, flush, event row |

---

## Task 1: Config Constants (Both Targets)

**Files:**
- Modify: `pico_firmware/config.py`
- Modify: `pico_firmware_arduino/config.h`
- Create: `tests/firmware/test_config.py`

- [ ] **Step 1.1: Write the failing config test**

Create `tests/firmware/test_config.py`:

```python
import sys, types

# Stub MicroPython-only modules before importing config
for mod in ('machine', 'time', 'struct', '_thread', 'uos'):
    if mod not in sys.modules:
        sys.modules[mod] = types.ModuleType(mod)

sys.path.insert(0, 'pico_firmware')
import config

def test_mosfet_moved():
    assert config.MOSFET_GATE_PIN == 7, f"Expected 7, got {config.MOSFET_GATE_PIN}"
    print("PASS MOSFET_GATE_PIN == 7")

def test_sd_pins():
    assert config.SD_SPI_ID   == 1
    assert config.SD_SCK_PIN  == 10
    assert config.SD_MOSI_PIN == 11
    assert config.SD_MISO_PIN == 8
    assert config.SD_CS_PIN   == 9
    print("PASS SD card pins correct")

def test_channel_indices():
    assert config.CH_LOADCELL == 0
    assert config.CH_PRESSURE == 1
    print("PASS channel indices 0/1")

def test_pressure_inpmux():
    mux = (config.PRESSURE_MUXP << 4) | config.PRESSURE_MUXN
    assert mux == 0x2A, f"Expected 0x2A, got 0x{mux:02x}"
    print("PASS INPMUX pressure = 0x2A")

def test_filter_params():
    assert config.MEDIAN_WINDOW      == 5
    assert config.SD_FLUSH_INTERVAL  == 500
    assert config.DRDY_TIMEOUT_MS    == 5
    assert config.ZERO_SAMPLE_COUNT  == 200
    print("PASS filter/SD params")

def test_pressure_clip_min_zero():
    assert config.PRESSURE_CLIP_MIN == 0
    print("PASS pressure clip min == 0")

if __name__ == '__main__':
    test_mosfet_moved()
    test_sd_pins()
    test_channel_indices()
    test_pressure_inpmux()
    test_filter_params()
    test_pressure_clip_min_zero()
    print("\nAll config tests PASS")
```

- [ ] **Step 1.2: Run to verify it fails**

```
cd C:\Users\aarna\Desktop\Projects\Rocket\code\main\motor_test_fire\2nd
python tests/firmware/test_config.py
```

Expected: `AttributeError: module 'config' has no attribute 'SD_SPI_ID'`

- [ ] **Step 1.3: Update `pico_firmware/config.py`**

Change line `MOSFET_GATE_PIN = 10` to `MOSFET_GATE_PIN = 7` and add the following blocks in the appropriate sections:

```python
# ── SD Card (SPI1) ─────────────────────────────────────────────────────────
SD_SPI_ID       = 1
SD_SCK_PIN      = 10
SD_MOSI_PIN     = 11
SD_MISO_PIN     = 8
SD_CS_PIN       = 9

# ── Channel Indices ────────────────────────────────────────────────────────
CH_LOADCELL     = 0
CH_PRESSURE     = 1

# ── Pressure Channel ADC Config ────────────────────────────────────────────
PRESSURE_MUXP       = 0x02    # AIN2
PRESSURE_MUXN       = 0x0A    # AINCOM
PRESSURE_GAIN_CODE  = GAIN_1  # 0x00

# ── Per-Channel Reference ──────────────────────────────────────────────────
LOADCELL_REFMUX     = 0x01    # REFP0/REFN0 ratiometric
PRESSURE_REFMUX     = 0x00    # Internal 2.5V

# ── Sampler / Filter Parameters ───────────────────────────────────────────
SD_FLUSH_INTERVAL   = 500     # samples per SD flush
MEDIAN_WINDOW       = 5       # median filter taps
DRDY_TIMEOUT_MS     = 5       # DRDY must assert within this many ms
LOADCELL_LPF_HZ     = 100.0   # IIR cutoff for load cell channel
PRESSURE_LPF_HZ     = 50.0    # IIR cutoff for pressure channel
ZERO_SAMPLE_COUNT   = 200     # samples per channel for zero-mean init

# ── Physical Clip Range (raw ADC counts, post-offset-subtraction) ──────────
LOADCELL_CLIP_MIN   = -2_147_483_648
LOADCELL_CLIP_MAX   =  2_147_483_647
PRESSURE_CLIP_MIN   =  0              # pressure cannot be negative
PRESSURE_CLIP_MAX   =  2_147_483_647
```

Update the comment block at the top of config.py to add the new pin assignments:
```python
#   GPIO  7: MOSFET     (Ignition control — MOVED from GPIO 10)
#   GPIO  8: SD_MISO    (SD card SPI1 MISO)
#   GPIO  9: SD_CS      (SD card chip select)
#   GPIO 10: SD_SCK     (SD card SPI1 SCK)
#   GPIO 11: SD_MOSI    (SD card SPI1 MOSI)
```

- [ ] **Step 1.4: Update `pico_firmware_arduino/config.h`**

Change `constexpr uint8_t MOSFET_GATE_PIN = 10;` to `= 7;` and update its comment:
```cpp
constexpr uint8_t MOSFET_GATE_PIN = 7;   // Ignition MOSFET gate (moved from GPIO 10)
```

Add after the existing `INTERFACE_CRC_ENABLED` constant:
```cpp
constexpr uint8_t INTERFACE_STATUS_AND_CRC = 0x0C;  // STATUS(bit3) + CRC-16(bits[2:1])
```

Add after existing ADS commands:
```cpp
constexpr uint8_t ADS_CMD_SFOCAL1 = 0x16;  // Self offset calibration (ADC1)
```

Add after the `SPS_CODE_COUNT` line:
```cpp
// ── SD Card (SPI1) ────────────────────────────────────────────────────────
constexpr uint8_t SD_SCK_PIN    = 10;
constexpr uint8_t SD_MOSI_PIN   = 11;
constexpr uint8_t SD_MISO_PIN   = 8;
constexpr uint8_t SD_CS_PIN     = 9;

// ── Channel indices ───────────────────────────────────────────────────────
constexpr uint8_t CH_LOADCELL = 0;
constexpr uint8_t CH_PRESSURE = 1;

// ── Pressure channel ADC config ───────────────────────────────────────────
constexpr uint8_t PRESSURE_MUXP      = 0x02;   // AIN2
constexpr uint8_t PRESSURE_MUXN      = 0x0A;   // AINCOM
constexpr uint8_t PRESSURE_GAIN_CODE = GAIN_1;  // 0x00

// ── Per-channel reference ─────────────────────────────────────────────────
constexpr uint8_t LOADCELL_REFMUX = 0x01;  // REFP0/REFN0 ratiometric
constexpr uint8_t PRESSURE_REFMUX = 0x00;  // Internal 2.5V

// ── Sampler / filter parameters ───────────────────────────────────────────
constexpr uint16_t SD_FLUSH_INTERVAL  = 500;
constexpr uint8_t  MEDIAN_WINDOW      = 5;
constexpr uint8_t  DRDY_TIMEOUT_MS    = 5;
constexpr float    LOADCELL_LPF_HZ    = 100.0f;
constexpr float    PRESSURE_LPF_HZ    = 50.0f;
constexpr uint16_t ZERO_SAMPLE_COUNT  = 200;

// ── Physical clip range (raw ADC counts post-offset) ──────────────────────
constexpr int32_t LOADCELL_CLIP_MIN = INT32_MIN;
constexpr int32_t LOADCELL_CLIP_MAX = INT32_MAX;
constexpr int32_t PRESSURE_CLIP_MIN = 0;
constexpr int32_t PRESSURE_CLIP_MAX = INT32_MAX;
```

Update the pin comment block at the top of config.h:
```cpp
//   GPIO  7: MOSFET_GATE_PIN (Ignition control — moved from GPIO 10)
//   GPIO  8: SD_MISO_PIN     (SD card SPI1 MISO)
//   GPIO  9: SD_CS_PIN       (SD card chip select)
//   GPIO 10: SD_SCK_PIN      (SD card SPI1 SCK)
//   GPIO 11: SD_MOSI_PIN     (SD card SPI1 MOSI)
```

- [ ] **Step 1.5: Run config test to verify it passes**

```
python tests/firmware/test_config.py
```

Expected:
```
PASS MOSFET_GATE_PIN == 7
PASS SD card pins correct
PASS channel indices 0/1
PASS INPMUX pressure = 0x2A
PASS filter/SD params
PASS pressure clip min == 0

All config tests PASS
```

- [ ] **Step 1.6: Commit**

```
git add pico_firmware/config.py pico_firmware_arduino/config.h tests/firmware/test_config.py
git commit -m "feat: config — new pins, dual-channel constants, filter/SD params"
```

---

## Task 2: ADS1262 Driver — Boot Sequence & STATUS Byte (Both Targets)

**Files:**
- Modify: `pico_firmware/ads1262.py`
- Modify: `pico_firmware_arduino/ads1262.h`
- Modify: `pico_firmware_arduino/ads1262.cpp`
- Create: `tests/firmware/test_ads1262.py`

- [ ] **Step 2.1: Write failing ADS1262 tests**

Create `tests/firmware/test_ads1262.py`:

```python
import sys, types, struct
from unittest.mock import MagicMock, call, patch

# ── Stub MicroPython hardware modules ────────────────────────────────────
machine = types.ModuleType('machine')
machine.SPI   = MagicMock()
machine.Pin   = MagicMock()
time_mod = types.ModuleType('time')
time_mod.sleep    = MagicMock()
time_mod.sleep_us = MagicMock()
time_mod.ticks_ms = MagicMock(return_value=0)
time_mod.ticks_diff = MagicMock(return_value=0)

for mod_name, mod in [('machine', machine), ('time', time_mod)]:
    sys.modules[mod_name] = mod

# config stub
config = types.ModuleType('config')
for attr, val in {
    'SPI_SCK': 2, 'SPI_MOSI': 3, 'SPI_MISO': 0,
    'ADS_SPI_BAUDRATE': 2_000_000,
    'CMD_RDATA1': 0x12, 'CMD_RREG': 0x20, 'CMD_WREG': 0x40,
    'CMD_START1': 0x08, 'CMD_STOP1': 0x0A,
    'REG_ID': 0x00, 'REG_INTERFACE': 0x02, 'REG_MODE0': 0x03,
    'REG_MODE2': 0x05, 'REG_INPMUX': 0x06, 'REG_REFMUX': 0x0F,
    'REG_IDACMUX': 0x0D, 'REG_IDACMAG': 0x0E,
    'DR_7200': 0x0C, 'DR_400': 0x08,
    'GAIN_32': 0x05, 'GAIN_1': 0x00,
    'LOADCELL_REFMUX': 0x01, 'PRESSURE_REFMUX': 0x00,
    'PRESSURE_MUXP': 0x02, 'PRESSURE_MUXN': 0x0A,
    'PRESSURE_GAIN_CODE': 0x00,
    'DRDY_TIMEOUT_MS': 5,
    'CH_LOADCELL': 0, 'CH_PRESSURE': 1,
    'INTERFACE_CRC_ENABLED': 0x04,
}.items():
    setattr(config, attr, val)
sys.modules['config'] = config

# utils stub with real crc16
def _crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = (crc << 1) ^ 0x1021
            else:
                crc <<= 1
        crc &= 0xFFFF
    return crc

utils_mod = types.ModuleType('utils')
utils_mod.crc16 = _crc16
sys.modules['utils'] = utils_mod

sys.path.insert(0, 'pico_firmware')
from ads1262 import ADS1262

def _make_adc():
    adc = ADS1262.__new__(ADS1262)
    adc.cs_pin    = MagicMock()
    adc.start_pin = MagicMock()
    adc.reset_pin = MagicMock()
    adc.drdy_pin  = MagicMock()
    adc.spi       = MagicMock()
    adc.current_rate_code = 2
    adc.current_channel   = 0
    return adc


def test_verify_id_pass():
    adc = _make_adc()
    # _read_register returns 0x21 (valid ID)
    adc._read_register = MagicMock(return_value=0x21)
    adc.verify_id()  # must not raise
    print("PASS verify_id accepts 0x21")

def test_verify_id_fail():
    adc = _make_adc()
    adc._read_register = MagicMock(return_value=0xAB)
    try:
        adc.verify_id()
        print("FAIL verify_id should raise RuntimeError on bad ID")
    except RuntimeError as e:
        assert "mismatch" in str(e).lower() or "0xab" in str(e).lower()
        print("PASS verify_id raises RuntimeError on bad ID")

def test_read_data_7byte_crc_pass():
    adc = _make_adc()
    adc.drdy_pin.value = MagicMock(return_value=0)  # DRDY already LOW

    # Build a valid 7-byte response: [STATUS][D3][D2][D1][D0][CRC_H][CRC_L]
    status = 0x08  # RDY bit set
    data_bytes = bytes([0x00, 0x00, 0x27, 0x10])  # big-endian 0x00002710 = 10000
    payload = bytes([status]) + data_bytes
    crc = _crc16(payload)
    response = payload + bytes([(crc >> 8) & 0xFF, crc & 0xFF])

    adc._spi_write_read = MagicMock(return_value=response)
    raw, st = adc.read_data()
    assert raw == 10000, f"Expected 10000, got {raw}"
    assert st == 0x08, f"Expected status 0x08, got {st}"
    print(f"PASS read_data 7-byte: raw={raw}, status=0x{st:02x}")

def test_read_data_7byte_crc_fail():
    adc = _make_adc()
    adc.drdy_pin.value = MagicMock(return_value=0)

    # Build a corrupted response (bad CRC)
    response = bytes([0x08, 0x00, 0x00, 0x27, 0x10, 0xFF, 0xFF])
    adc._spi_write_read = MagicMock(return_value=response)
    try:
        adc.read_data()
        print("FAIL: read_data should raise ValueError on CRC mismatch")
    except ValueError:
        print("PASS read_data raises ValueError on CRC mismatch")

def test_set_channel_loadcell():
    adc = _make_adc()
    written = {}
    def fake_write_reg(reg, val):
        written[reg] = val
    adc._write_register = fake_write_reg
    adc.set_channel(0)  # CH_LOADCELL
    assert written.get(0x06) == 0x01, f"INPMUX should be 0x01, got {written.get(0x06):#04x}"
    assert written.get(0x0F) == 0x01, f"REFMUX should be 0x01 (ratiometric), got {written.get(0x0F):#04x}"
    assert adc.current_channel == 0
    print("PASS set_channel(0) writes correct load cell registers")

def test_set_channel_pressure():
    adc = _make_adc()
    written = {}
    def fake_write_reg(reg, val):
        written[reg] = val
    adc._write_register = fake_write_reg
    adc.set_channel(1)  # CH_PRESSURE
    expected_inpmux = (0x02 << 4) | 0x0A  # 0x2A
    assert written.get(0x06) == expected_inpmux, f"INPMUX should be 0x2A, got {written.get(0x06):#04x}"
    assert written.get(0x0F) == 0x00, f"REFMUX should be 0x00 (internal), got {written.get(0x0F):#04x}"
    assert adc.current_channel == 1
    print("PASS set_channel(1) writes correct pressure registers")

if __name__ == '__main__':
    test_verify_id_pass()
    test_verify_id_fail()
    test_read_data_7byte_crc_pass()
    test_read_data_7byte_crc_fail()
    test_set_channel_loadcell()
    test_set_channel_pressure()
    print("\nAll ADS1262 tests PASS")
```

- [ ] **Step 2.2: Run to verify failures**

```
python tests/firmware/test_ads1262.py
```

Expected: `AttributeError: 'ADS1262' object has no attribute 'verify_id'`

- [ ] **Step 2.3: Update `pico_firmware/ads1262.py`**

Add module-level constant near the top (after imports):
```python
_CMD_SFOCAL1 = 0x16  # ADS1262 self offset calibration command
```

Add `verify_id()` and `sfocal()` methods:
```python
def verify_id(self) -> None:
    chip_id = self._read_register(REG_ID)
    if chip_id != 0x21:
        raise RuntimeError(f"ADS1262 ID mismatch: expected 0x21, got 0x{chip_id:02x}")

def sfocal(self) -> None:
    self._spi_write(bytes([_CMD_SFOCAL1]))
    time.sleep(0.1)  # one conversion period at lowest DR (2.5 SPS = 400ms; 0.1s is sufficient at 400+ SPS)
```

Add `self.current_channel = CH_LOADCELL` to `__init__` (after `self.current_rate_code = 2`).

Replace `_configure()` entirely:
```python
def _configure(self) -> None:
    # INTERFACE: STATUS byte (bit3=1) + CRC-16 (bits[2:1]=10) = 0x0C
    self._write_register(REG_INTERFACE, 0x0C)

    # MODE0: input chop (bits[2:1]=01) = 0x02
    self._write_register(REG_MODE0, 0x02)

    # MODE2: DR_7200 + GAIN_32 (load cell default)
    self._write_register(REG_MODE2, (DR_7200 << 4) | GAIN_32)

    # INPMUX: AIN0/AIN1 differential (load cell)
    self._write_register(REG_INPMUX, 0x01)

    # REFMUX: REFP0/REFN0 ratiometric for load cell
    self._write_register(REG_REFMUX, LOADCELL_REFMUX)

    # IDACs off
    self._write_register(REG_IDACMUX, 0xFF)
    self._write_register(REG_IDACMAG, 0x00)

    self.current_rate_code = 2
    self.current_channel = CH_LOADCELL
```

Replace `read_data()` entirely (7-byte response, returns tuple):
```python
def read_data(self) -> tuple:
    """
    Read one sample. Returns (raw_32: int, status_byte: int).
    Raises ValueError on CRC mismatch. On DRDY timeout, re-inits and raises RuntimeError.
    """
    start = time.ticks_ms()
    while self.drdy_pin.value() == 1:
        if time.ticks_diff(time.ticks_ms(), start) > DRDY_TIMEOUT_MS:
            self.reset()
            time.sleep(0.01)
            self._configure()
            raise RuntimeError("ADS1262 DRDY timeout — re-init triggered")
        time.sleep_us(10)

    # 7 bytes: [STATUS][D3][D2][D1][D0][CRC_H][CRC_L]
    response = self._spi_write_read(bytes([CMD_RDATA1]), 7)

    status_byte = response[0]
    data_bytes  = response[1:5]
    calc_crc    = crc16(bytes([status_byte]) + data_bytes)
    recv_crc    = (response[5] << 8) | response[6]

    if calc_crc != recv_crc:
        raise ValueError(f"ADS1262 CRC mismatch: {calc_crc:04x} != {recv_crc:04x}")

    raw_32 = struct.unpack('>i', data_bytes)[0]
    return raw_32, status_byte
```

Add `set_channel()` and `enable_drdy_irq()` methods:
```python
def set_channel(self, ch: int) -> None:
    if ch == CH_LOADCELL:
        self._write_register(REG_INPMUX, 0x01)
        self._write_register(REG_MODE2, (DR_7200 << 4) | GAIN_32)
        self._write_register(REG_REFMUX, LOADCELL_REFMUX)
    else:  # CH_PRESSURE
        inpmux = (PRESSURE_MUXP << 4) | PRESSURE_MUXN
        self._write_register(REG_INPMUX, inpmux)
        self._write_register(REG_MODE2, (DR_7200 << 4) | PRESSURE_GAIN_CODE)
        self._write_register(REG_REFMUX, PRESSURE_REFMUX)
    self.current_channel = ch

def enable_drdy_irq(self, callback) -> None:
    self.drdy_pin.irq(handler=callback, trigger=self.drdy_pin.IRQ_FALLING)
```

Update `set_data_rate()` to preserve the current channel's gain:
```python
def set_data_rate(self, sps_code: int) -> None:
    if sps_code not in SPS_CODE_MAP:
        raise ValueError(f"Invalid SPS code: {sps_code}")
    dr_code, _ = SPS_CODE_MAP[sps_code]
    gain = GAIN_32 if self.current_channel == CH_LOADCELL else PRESSURE_GAIN_CODE
    self._write_register(REG_MODE2, (dr_code << 4) | gain)
    self.current_rate_code = sps_code
```

- [ ] **Step 2.4: Update `pico_firmware_arduino/ads1262.h`**

Add `AdcSample` struct and new method declarations. Replace the header content:

```cpp
#pragma once
// ads1262.h — ADS1262 32-bit delta-sigma ADC driver.
// SPI interface, dual-channel, STATUS byte + CRC-16, chop mode, SFOCAL on boot.
//
// RDATA1 response with INTERFACE_STATUS_AND_CRC (0x0C):
//   Wire layout: [STATUS][DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L] = 7 bytes.
//   CRC-16 computed over all 5 bytes (STATUS + DATA).

#include <Arduino.h>
#include <SPI.h>
#include "config.h"
#include "crc16.h"

struct AdcSample {
    int32_t raw;
    uint8_t status;
    bool    error;   // true = CRC mismatch or DRDY timeout
};

class ADS1262 {
public:
    ADS1262(uint8_t spiId, uint8_t csPin, uint8_t startPin,
            uint8_t resetPin, uint8_t drdyPin);

    void begin();
    void configure();
    void startContinuous();
    void stopContinuous();
    void hardwareReset();

    // Read one sample (7-byte frame, blocks on DRDY up to DRDY_TIMEOUT_MS).
    // Returns AdcSample with error=true on CRC mismatch or DRDY timeout.
    // On timeout, triggers hardwareReset() + configure() before returning.
    AdcSample readData();

    // Switch MUX, gain, and reference for the given channel (CH_LOADCELL / CH_PRESSURE).
    // Call immediately after readData() so ADS has maximum settling time.
    void setChannel(uint8_t ch);

    // Attach a FALLING-edge interrupt on DRDY pin; ISR should set a volatile flag.
    void enableDrdyIrq(void (*isr)());

    // Verify REG_ID == 0x21. Returns false if ID mismatch (SPI not working).
    bool verifyId();

    // Send SFOCAL1 command (self offset calibration). Call once at boot after configure().
    void sfocal();

    void setDataRate(uint8_t spsCode);
    float countsToVolts(int32_t counts) const;

    uint8_t currentChannel() const { return _currentChannel; }

private:
    uint8_t _cs, _start, _reset, _drdy;
    uint8_t _currentChannel;

    void    _writeReg(uint8_t reg, uint8_t value);
    uint8_t _readReg(uint8_t reg);
    void    _csLow();
    void    _csHigh();
};
```

- [ ] **Step 2.5: Update `pico_firmware_arduino/ads1262.cpp`**

Replace `configure()`, `readData()`, and add new methods. Full replacement:

```cpp
#include "ads1262.h"

ADS1262::ADS1262(uint8_t spiId, uint8_t csPin, uint8_t startPin,
                 uint8_t resetPin, uint8_t drdyPin)
    : _cs(csPin), _start(startPin), _reset(resetPin), _drdy(drdyPin),
      _currentChannel(CH_LOADCELL)
{
    (void)spiId;
}

void ADS1262::begin() {
    pinMode(_cs,    OUTPUT); digitalWrite(_cs,    HIGH);
    pinMode(_start, OUTPUT); digitalWrite(_start, LOW);
    pinMode(_reset, OUTPUT); digitalWrite(_reset, HIGH);
    pinMode(_drdy,  INPUT);

    SPI.setMISO(SPI_MISO_PIN);
    SPI.setMOSI(SPI_MOSI_PIN);
    SPI.setSCK(SPI_SCK_PIN);
    SPI.begin();

    delay(100);
    hardwareReset();
    delay(100);
    configure();
}

void ADS1262::hardwareReset() {
    digitalWrite(_reset, LOW);
    delayMicroseconds(100);
    digitalWrite(_reset, HIGH);
    delay(1);
}

void ADS1262::_csLow() {
    SPI.beginTransaction(SPISettings(ADS_SPI_BAUDRATE, MSBFIRST, SPI_MODE1));
    digitalWrite(_cs, LOW);
}

void ADS1262::_csHigh() {
    digitalWrite(_cs, HIGH);
    SPI.endTransaction();
}

void ADS1262::_writeReg(uint8_t reg, uint8_t value) {
    _csLow();
    SPI.transfer(ADS_CMD_WREG | (reg & 0x1F));
    SPI.transfer(0x00);
    SPI.transfer(value);
    _csHigh();
}

uint8_t ADS1262::_readReg(uint8_t reg) {
    _csLow();
    SPI.transfer(ADS_CMD_RREG | (reg & 0x1F));
    SPI.transfer(0x00);
    uint8_t val = SPI.transfer(0x00);
    _csHigh();
    return val;
}

void ADS1262::configure() {
    // INTERFACE: STATUS byte (bit3) + CRC-16 (bits[2:1]=10) = 0x0C
    _writeReg(REG_INTERFACE, INTERFACE_STATUS_AND_CRC);

    // MODE0: input chop bits[2:1]=01 → 0x02
    _writeReg(REG_MODE0, 0x02);

    // MODE2: DR_7200, GAIN_32 (load cell default)
    _writeReg(REG_MODE2, (uint8_t)((DR_7200 << 4) | GAIN_32));

    // INPMUX: AIN0/AIN1 differential
    _writeReg(REG_INPMUX, 0x01);

    // REFMUX: REFP0/REFN0 ratiometric for load cell
    _writeReg(REG_REFMUX, LOADCELL_REFMUX);

    _writeReg(REG_IDACMUX, 0xFF);
    _writeReg(REG_IDACMAG, 0x00);

    _currentChannel = CH_LOADCELL;
}

void ADS1262::startContinuous() {
    _csLow(); SPI.transfer(ADS_CMD_START1); _csHigh();
}

void ADS1262::stopContinuous() {
    _csLow(); SPI.transfer(ADS_CMD_STOP1); _csHigh();
}

bool ADS1262::verifyId() {
    return (_readReg(REG_ID) == 0x21);
}

void ADS1262::sfocal() {
    _csLow(); SPI.transfer(ADS_CMD_SFOCAL1); _csHigh();
    delay(100);  // wait for self-calibration to complete
}

AdcSample ADS1262::readData() {
    AdcSample result = {0, 0, false};

    uint32_t start = millis();
    while (digitalRead(_drdy) == HIGH) {
        if (millis() - start > DRDY_TIMEOUT_MS) {
            hardwareReset();
            delay(10);
            configure();
            result.error = true;
            return result;
        }
    }

    // 7 bytes: [STATUS][D3][D2][D1][D0][CRC_H][CRC_L]
    uint8_t buf[7];
    _csLow();
    SPI.transfer(ADS_CMD_RDATA1);
    for (int i = 0; i < 7; i++) buf[i] = SPI.transfer(0x00);
    _csHigh();

    // CRC over bytes 0-4 (STATUS + DATA)
    uint16_t calcCrc = crc16(buf, 5);
    uint16_t recvCrc = ((uint16_t)buf[5] << 8) | buf[6];
    if (calcCrc != recvCrc) {
        result.error = true;
        return result;
    }

    uint32_t raw = ((uint32_t)buf[1] << 24) | ((uint32_t)buf[2] << 16) |
                   ((uint32_t)buf[3] << 8)  |  (uint32_t)buf[4];
    result.raw    = (int32_t)raw;
    result.status = buf[0];
    return result;
}

void ADS1262::setChannel(uint8_t ch) {
    if (ch == CH_LOADCELL) {
        _writeReg(REG_INPMUX, 0x01);
        _writeReg(REG_MODE2, (uint8_t)((DR_7200 << 4) | GAIN_32));
        _writeReg(REG_REFMUX, LOADCELL_REFMUX);
    } else {
        _writeReg(REG_INPMUX, (uint8_t)((PRESSURE_MUXP << 4) | PRESSURE_MUXN));
        _writeReg(REG_MODE2, (uint8_t)((DR_7200 << 4) | PRESSURE_GAIN_CODE));
        _writeReg(REG_REFMUX, PRESSURE_REFMUX);
    }
    _currentChannel = ch;
}

void ADS1262::enableDrdyIrq(void (*isr)()) {
    attachInterrupt(digitalPinToInterrupt(_drdy), isr, FALLING);
}

void ADS1262::setDataRate(uint8_t spsCode) {
    if (spsCode >= SPS_CODE_COUNT) return;
    uint8_t drCode = SPS_CODE_MAP[spsCode].drCode;
    uint8_t gain   = (_currentChannel == CH_LOADCELL) ? GAIN_32 : PRESSURE_GAIN_CODE;
    _writeReg(REG_MODE2, (uint8_t)((drCode << 4) | gain));
}

float ADS1262::countsToVolts(int32_t counts) const {
    float gain = (_currentChannel == CH_LOADCELL) ? (float)ADS_PGA_GAIN : 1.0f;
    return ((float)counts / 2147483648.0f) * (ADS_VREF_V / gain);
}
```

- [ ] **Step 2.6: Run ADS1262 tests**

```
python tests/firmware/test_ads1262.py
```

Expected:
```
PASS verify_id accepts 0x21
PASS verify_id raises RuntimeError on bad ID
PASS read_data 7-byte: raw=10000, status=0x08
PASS read_data raises ValueError on CRC mismatch
PASS set_channel(0) writes correct load cell registers
PASS set_channel(1) writes correct pressure registers

All ADS1262 tests PASS
```

- [ ] **Step 2.7: Commit**

```
git add pico_firmware/ads1262.py pico_firmware_arduino/ads1262.h pico_firmware_arduino/ads1262.cpp tests/firmware/test_ads1262.py
git commit -m "feat: ads1262 — STATUS byte, dual-channel, SFOCAL, verify_id, DRDY irq"
```

---

## Task 3: Sampler Module — MicroPython

**Files:**
- Create: `pico_firmware/sampler.py`
- Create (extend): `tests/firmware/test_sampler.py`

- [ ] **Step 3.1: Write failing sampler tests**

Create `tests/firmware/test_sampler.py`:

```python
import sys, types
from unittest.mock import MagicMock

# Re-use stubs from test_ads1262.py setup
for mod in ('machine', 'time', 'struct', '_thread', 'uos'):
    if mod not in sys.modules:
        sys.modules[mod] = types.ModuleType(mod)
sys.modules['time'].ticks_us = MagicMock(return_value=1_000_000)

config = types.ModuleType('config')
for attr, val in {
    'CH_LOADCELL': 0, 'CH_PRESSURE': 1,
    'MEDIAN_WINDOW': 5, 'ZERO_SAMPLE_COUNT': 200,
    'LOADCELL_LPF_HZ': 100.0, 'PRESSURE_LPF_HZ': 50.0,
    'LOADCELL_CLIP_MIN': -2_147_483_648, 'LOADCELL_CLIP_MAX': 2_147_483_647,
    'PRESSURE_CLIP_MIN': 0, 'PRESSURE_CLIP_MAX': 2_147_483_647,
    'DR_400': 0x08, 'DR_7200': 0x0C,
    'GAIN_32': 0x05, 'GAIN_1': 0x00,
    'LOADCELL_REFMUX': 0x01, 'PRESSURE_REFMUX': 0x00,
    'PRESSURE_MUXP': 0x02, 'PRESSURE_MUXN': 0x0A,
    'PRESSURE_GAIN_CODE': 0x00,
    'DRDY_TIMEOUT_MS': 5,
    'CAL_RATE_CODE': 0,
    'REG_MODE2': 0x05, 'REG_INPMUX': 0x06, 'REG_REFMUX': 0x0F,
}.items():
    setattr(config, attr, val)
sys.modules['config'] = config

# stub ads1262 so sampler can import it
ads1262_mod = types.ModuleType('ads1262')
ads1262_mod.ADS1262 = MagicMock
sys.modules['ads1262'] = ads1262_mod

sys.path.insert(0, 'pico_firmware')
from sampler import Sampler


def _make_sampler(zero_raw=0):
    mock_adc = MagicMock()
    # read_data() returns (raw, status); sfocal/verify_id/set_data_rate/set_channel are no-ops
    mock_adc.read_data = MagicMock(return_value=(zero_raw, 0x08))
    mock_adc.current_channel = 0
    s = Sampler(mock_adc)
    return s, mock_adc


def test_median_filter_removes_spike():
    s, _ = _make_sampler()
    # Feed 4 normal values then one spike
    for v in [100.0, 100.0, 100.0, 100.0]:
        s._median_filter(0, v)
    result = s._median_filter(0, 99999.0)  # spike
    assert result < 1000.0, f"Median should suppress spike, got {result}"
    print("PASS median_filter suppresses spike")

def test_iir_smooths_step():
    s, _ = _make_sampler()
    # Pre-warm to 0
    for _ in range(20):
        s._iir_filter(0, 0.0)
    # Apply step to 1000
    out = s._iir_filter(0, 1000.0)
    assert 0.0 < out < 1000.0, f"IIR should partially smooth step, got {out}"
    print(f"PASS IIR smooths step: 0→1000 first output={out:.2f}")

def test_iir_converges():
    s, _ = _make_sampler()
    for _ in range(300):
        s._iir_filter(0, 500.0)
    out = s._iir_filter(0, 500.0)
    assert abs(out - 500.0) < 1.0, f"IIR should converge to input, got {out}"
    print("PASS IIR converges to steady-state")

def test_clip_normal():
    s, _ = _make_sampler()
    clipped, flag = s._clip(0, 1000.0)
    assert clipped == 1000.0 and not flag
    print("PASS clip passes normal value unchanged")

def test_clip_pressure_negative():
    s, _ = _make_sampler()
    clipped, flag = s._clip(1, -50.0)  # CH_PRESSURE, negative = clipped to 0
    assert clipped == 0.0 and flag
    print("PASS clip flags negative pressure and clips to 0")

def test_zero_mean_offset():
    mock_adc = MagicMock()
    call_count = [0]
    def fake_read():
        call_count[0] += 1
        return (1000, 0x08)  # constant offset of 1000
    mock_adc.read_data = fake_read
    mock_adc.current_channel = 0
    mock_adc.set_data_rate = MagicMock()
    mock_adc.set_channel   = MagicMock()
    mock_adc.sfocal        = MagicMock()
    mock_adc.verify_id     = MagicMock()
    mock_adc.start_continuous = MagicMock()

    s = Sampler.__new__(Sampler)
    s._adc = mock_adc
    s._init_state()
    s._collect_zero_samples()

    assert s._offset[0] == 1000, f"Expected offset 1000, got {s._offset[0]}"
    print("PASS zero-mean offset collected correctly")

if __name__ == '__main__':
    test_median_filter_removes_spike()
    test_iir_smooths_step()
    test_iir_converges()
    test_clip_normal()
    test_clip_pressure_negative()
    test_zero_mean_offset()
    print("\nAll sampler tests PASS")
```

- [ ] **Step 3.2: Run to verify failures**

```
python tests/firmware/test_sampler.py
```

Expected: `ModuleNotFoundError: No module named 'sampler'`

- [ ] **Step 3.3: Create `pico_firmware/sampler.py`**

```python
"""
Dual-channel ADS1262 sampler with filter pipeline.
Owns the ADS1262 instance. Core 1 calls tick() when DRDY asserts.
"""
import time
from collections import namedtuple
from config import *

SampleRecord = namedtuple(
    'SampleRecord',
    ['channel', 'timestamp_us', 'raw', 'filtered', 'status', 'clip_flag', 'pga_clip']
)

_IIR_ALPHA = [
    2 * 3.14159265 * LOADCELL_LPF_HZ / (2 * 3.14159265 * LOADCELL_LPF_HZ + 3600.0),
    2 * 3.14159265 * PRESSURE_LPF_HZ  / (2 * 3.14159265 * PRESSURE_LPF_HZ  + 3600.0),
]


class Sampler:
    def __init__(self, adc):
        self._adc = adc
        self._init_state()
        self._boot_sequence()

    def _init_state(self):
        self._offset      = [0, 0]
        self._iir_state   = [0.0, 0.0]
        self._median_buf  = [[0.0] * MEDIAN_WINDOW, [0.0] * MEDIAN_WINDOW]
        self._median_idx  = [0, 0]

    def _boot_sequence(self):
        self._adc.verify_id()
        self._adc.sfocal()
        self._adc.start_continuous()
        self._collect_zero_samples()

    def _collect_zero_samples(self):
        for ch in (CH_LOADCELL, CH_PRESSURE):
            self._adc.set_channel(ch)
            self._adc.set_data_rate(0)          # 400 SPS for lower noise
            time.sleep(0.5)
            total, count = 0, 0
            for _ in range(ZERO_SAMPLE_COUNT):
                try:
                    raw, _ = self._adc.read_data()
                    total += raw
                    count += 1
                except (ValueError, RuntimeError):
                    pass
            self._offset[ch] = total // count if count else 0
            # Pre-warm filters with offset value so no startup transient
            for _ in range(ZERO_SAMPLE_COUNT):
                self._median_filter(ch, 0.0)
                self._iir_filter(ch, 0.0)
        self._adc.set_channel(CH_LOADCELL)
        self._adc.set_data_rate(2)              # back to 7200 SPS

    def tick(self) -> SampleRecord:
        raw, status = self._adc.read_data()
        ch = self._adc.current_channel
        self._adc.set_channel(CH_PRESSURE if ch == CH_LOADCELL else CH_LOADCELL)
        ts_us = time.ticks_us()

        corrected  = float(raw - self._offset[ch])
        median_out = self._median_filter(ch, corrected)
        iir_out    = self._iir_filter(ch, median_out)
        clipped, clip_flag = self._clip(ch, iir_out)
        pga_clip   = bool(status & 0x30)  # PGAH_ALM | PGAL_ALM

        return SampleRecord(ch, ts_us, raw, clipped, status, clip_flag, pga_clip)

    def _median_filter(self, ch: int, value: float) -> float:
        buf = self._median_buf[ch]
        idx = self._median_idx[ch]
        buf[idx] = value
        self._median_idx[ch] = (idx + 1) % MEDIAN_WINDOW
        return sorted(buf)[MEDIAN_WINDOW // 2]

    def _iir_filter(self, ch: int, value: float) -> float:
        alpha = _IIR_ALPHA[ch]
        self._iir_state[ch] = alpha * value + (1.0 - alpha) * self._iir_state[ch]
        return self._iir_state[ch]

    def _clip(self, ch: int, value: float) -> tuple:
        lo = float(LOADCELL_CLIP_MIN if ch == CH_LOADCELL else PRESSURE_CLIP_MIN)
        hi = float(LOADCELL_CLIP_MAX if ch == CH_LOADCELL else PRESSURE_CLIP_MAX)
        clipped = max(lo, min(hi, value))
        return clipped, (clipped != value)
```

- [ ] **Step 3.4: Run sampler tests**

```
python tests/firmware/test_sampler.py
```

Expected:
```
PASS median_filter suppresses spike
PASS IIR smooths step: 0→1000 first output=...
PASS IIR converges to steady-state
PASS clip passes normal value unchanged
PASS clip flags negative pressure and clips to 0
PASS zero-mean offset collected correctly

All sampler tests PASS
```

- [ ] **Step 3.5: Commit**

```
git add pico_firmware/sampler.py tests/firmware/test_sampler.py
git commit -m "feat(upy): sampler — dual-channel orchestration, median+IIR filters, zero-mean init"
```

---

## Task 4: Sampler Module — Arduino

**Files:**
- Create: `pico_firmware_arduino/sampler.h`
- Create: `pico_firmware_arduino/sampler.cpp`

- [ ] **Step 4.1: Create `pico_firmware_arduino/sampler.h`**

```cpp
#pragma once
// sampler.h — Dual-channel ADS1262 orchestration + filter pipeline.
// Owns the ADS1262. Core 1 calls tick() when drdy_ready is set.

#include <Arduino.h>
#include "config.h"
#include "ads1262.h"

struct SampleRecord {
    uint8_t  channel;
    uint32_t timestamp_us;
    int32_t  raw;
    float    filtered;
    uint8_t  status;
    bool     clip_flag;
    bool     pga_clip;
};

class Sampler {
public:
    explicit Sampler(ADS1262& adc);

    // Boot sequence: verifyId, sfocal, zero-sample collection, filter pre-warm.
    // Call from setup1() before startContinuous().
    void begin();

    // Process one sample for the current channel, switch MUX to next channel.
    // Call when drdy_ready flag is set. Returns populated SampleRecord.
    SampleRecord tick();

private:
    ADS1262& _adc;
    int32_t  _offset[2];
    float    _iirState[2];
    float    _medianBuf[2][MEDIAN_WINDOW];
    uint8_t  _medianIdx[2];

    void  _collectZeroSamples();
    float _medianFilter(uint8_t ch, float value);
    float _iirFilter(uint8_t ch, float value);
    float _clip(uint8_t ch, float value, bool& clipped);
};
```

- [ ] **Step 4.2: Create `pico_firmware_arduino/sampler.cpp`**

```cpp
#include "sampler.h"
#include <math.h>

// IIR alpha = 2π·fc / (2π·fc + fs_per_channel)
// fs_per_channel ≈ 3600 SPS (7200 / 2 channels)
static constexpr float IIR_ALPHA[2] = {
    2.0f * 3.14159265f * LOADCELL_LPF_HZ / (2.0f * 3.14159265f * LOADCELL_LPF_HZ + 3600.0f),
    2.0f * 3.14159265f * PRESSURE_LPF_HZ  / (2.0f * 3.14159265f * PRESSURE_LPF_HZ  + 3600.0f),
};

Sampler::Sampler(ADS1262& adc) : _adc(adc) {
    for (int ch = 0; ch < 2; ch++) {
        _offset[ch]    = 0;
        _iirState[ch]  = 0.0f;
        _medianIdx[ch] = 0;
        for (int i = 0; i < MEDIAN_WINDOW; i++) _medianBuf[ch][i] = 0.0f;
    }
}

void Sampler::begin() {
    if (!_adc.verifyId()) {
        // Halt — SPI not working; watchdog will reset
        while (true) delay(100);
    }
    _adc.sfocal();
    _collectZeroSamples();
    _adc.setChannel(CH_LOADCELL);
    _adc.setDataRate(2);  // back to 7200 SPS
    _adc.startContinuous();
}

void Sampler::_collectZeroSamples() {
    for (uint8_t ch = 0; ch < 2; ch++) {
        _adc.setChannel(ch);
        _adc.setDataRate(0);  // 400 SPS
        delay(500);
        int64_t total = 0; int count = 0;
        for (int i = 0; i < ZERO_SAMPLE_COUNT; i++) {
            AdcSample s = _adc.readData();
            if (!s.error) { total += s.raw; count++; }
        }
        _offset[ch] = (count > 0) ? (int32_t)(total / count) : 0;
        // Pre-warm filters
        for (int i = 0; i < ZERO_SAMPLE_COUNT; i++) {
            _medianFilter(ch, 0.0f);
            _iirFilter(ch, 0.0f);
        }
    }
}

SampleRecord Sampler::tick() {
    AdcSample s = _adc.readData();
    uint8_t ch  = _adc.currentChannel();

    // Switch MUX immediately for maximum settling time
    _adc.setChannel(ch == CH_LOADCELL ? CH_PRESSURE : CH_LOADCELL);

    SampleRecord rec;
    rec.channel     = ch;
    rec.timestamp_us = micros();
    rec.raw          = s.raw;
    rec.status       = s.status;
    rec.pga_clip     = (s.status & 0x30) != 0;

    if (s.error) {
        rec.filtered  = 0.0f;
        rec.clip_flag = false;
        return rec;
    }

    float corrected  = (float)(s.raw - _offset[ch]);
    float medOut     = _medianFilter(ch, corrected);
    float iirOut     = _iirFilter(ch, medOut);
    bool  clipped    = false;
    rec.filtered     = _clip(ch, iirOut, clipped);
    rec.clip_flag    = clipped;
    return rec;
}

float Sampler::_medianFilter(uint8_t ch, float value) {
    _medianBuf[ch][_medianIdx[ch]] = value;
    _medianIdx[ch] = (_medianIdx[ch] + 1) % MEDIAN_WINDOW;
    // Selection sort the window (MEDIAN_WINDOW=5 — cheap enough)
    float tmp[MEDIAN_WINDOW];
    memcpy(tmp, _medianBuf[ch], sizeof(tmp));
    for (int i = 0; i < MEDIAN_WINDOW - 1; i++)
        for (int j = i + 1; j < MEDIAN_WINDOW; j++)
            if (tmp[j] < tmp[i]) { float t = tmp[i]; tmp[i] = tmp[j]; tmp[j] = t; }
    return tmp[MEDIAN_WINDOW / 2];
}

float Sampler::_iirFilter(uint8_t ch, float value) {
    _iirState[ch] = IIR_ALPHA[ch] * value + (1.0f - IIR_ALPHA[ch]) * _iirState[ch];
    return _iirState[ch];
}

float Sampler::_clip(uint8_t ch, float value, bool& clipped) {
    float lo = (float)(ch == CH_LOADCELL ? LOADCELL_CLIP_MIN : PRESSURE_CLIP_MIN);
    float hi = (float)(ch == CH_LOADCELL ? LOADCELL_CLIP_MAX : PRESSURE_CLIP_MAX);
    float c  = (value < lo) ? lo : (value > hi) ? hi : value;
    clipped  = (c != value);
    return c;
}
```

- [ ] **Step 4.3: Static inspection checklist**

Read `pico_firmware_arduino/sampler.cpp` and verify:
- [ ] `begin()` calls `verifyId()` and halts if false
- [ ] `begin()` calls `sfocal()`
- [ ] `_collectZeroSamples()` iterates both channels, sets `_offset[ch]`
- [ ] `tick()` switches channel immediately after read
- [ ] `_medianFilter` window size = `MEDIAN_WINDOW` (5)
- [ ] `_iirFilter` uses per-channel alpha from `IIR_ALPHA[ch]`
- [ ] `_clip` uses `PRESSURE_CLIP_MIN=0` for pressure (no negative pressure)

- [ ] **Step 4.4: Commit**

```
git add pico_firmware_arduino/sampler.h pico_firmware_arduino/sampler.cpp
git commit -m "feat(arduino): sampler — dual-channel, median+IIR filters, zero-mean init"
```

---

## Task 5: SD Logger — MicroPython

**Files:**
- Create: `pico_firmware/sd_logger.py`
- Create (extend): `tests/firmware/test_sd_logger.py`

- [ ] **Step 5.1: Write failing sd_logger tests**

Create `tests/firmware/test_sd_logger.py`:

```python
import sys, types, io
from unittest.mock import MagicMock, patch

for mod in ('machine', 'uos'):
    if mod not in sys.modules:
        sys.modules[mod] = types.ModuleType(mod)

config = types.ModuleType('config')
config.SD_SPI_ID   = 1
config.SD_SCK_PIN  = 10
config.SD_MOSI_PIN = 11
config.SD_MISO_PIN = 8
config.SD_CS_PIN   = 9
config.SD_FLUSH_INTERVAL = 5  # small for testing
sys.modules['config'] = config

sys.path.insert(0, 'pico_firmware')


def _make_logger_with_mock_file():
    from sd_logger import SDLogger
    logger = SDLogger.__new__(SDLogger)
    logger._buf  = []
    logger._file = io.StringIO()
    logger._flush_interval = 5
    return logger


def test_buffer_does_not_flush_early():
    logger = _make_logger_with_mock_file()
    from sd_logger import SDLogger
    flush_calls = [0]
    original_flush = SDLogger.flush
    def counting_flush(self):
        flush_calls[0] += 1
        original_flush(self)
    SDLogger.flush = counting_flush

    for i in range(4):
        logger.log_sample((0, i * 1000, i, float(i), 0x08, False, False))

    assert flush_calls[0] == 0, f"Should not flush before {logger._flush_interval} samples"
    print("PASS buffer holds samples before flush threshold")
    SDLogger.flush = original_flush


def test_auto_flush_at_threshold():
    logger = _make_logger_with_mock_file()
    flushed = [False]
    original_flush = type(logger).flush
    def mock_flush(self):
        flushed[0] = True
        self._buf.clear()
    type(logger).flush = mock_flush

    for i in range(5):  # SD_FLUSH_INTERVAL = 5
        logger.log_sample((0, i * 1000, i, float(i), 0x08, False, False))

    assert flushed[0], "Should auto-flush at threshold"
    assert len(logger._buf) == 0
    print("PASS auto-flush triggers at threshold")
    type(logger).flush = original_flush


def test_flush_writes_csv_rows():
    logger = _make_logger_with_mock_file()
    logger._buf = [
        (0, 1000, 100, 99.5, 0x08, False, False),
        (1, 2000, 200, 198.1, 0x08, False, False),
    ]
    logger.flush()
    content = logger._file.getvalue()
    assert '1000' in content
    assert '2000' in content
    print("PASS flush writes rows to file")


def test_log_event_writes_immediately():
    logger = _make_logger_with_mock_file()
    logger.log_event("IGNITION", 9999_000)
    content = logger._file.getvalue()
    assert 'EVENT' in content
    assert 'IGNITION' in content
    assert '9999000' in content
    print("PASS log_event writes EVENT row immediately")


def test_close_flushes_remaining():
    logger = _make_logger_with_mock_file()
    logger._buf = [(0, 1000, 50, 49.0, 0x08, False, False)]
    logger.close()
    content = logger._file.getvalue()
    assert '1000' in content
    print("PASS close() flushes remaining buffer")


if __name__ == '__main__':
    test_buffer_does_not_flush_early()
    test_auto_flush_at_threshold()
    test_flush_writes_csv_rows()
    test_log_event_writes_immediately()
    test_close_flushes_remaining()
    print("\nAll SD logger tests PASS")
```

- [ ] **Step 5.2: Run to verify failures**

```
python tests/firmware/test_sd_logger.py
```

Expected: `ModuleNotFoundError: No module named 'sd_logger'`

- [ ] **Step 5.3: Create `pico_firmware/sd_logger.py`**

```python
"""
SD card logger for ARROW test stand.
Buffers SampleRecords in RAM and flushes to SD card every SD_FLUSH_INTERVAL samples.
Event rows (e.g. IGNITION) are written immediately without buffering.
"""
import uos
from machine import SPI, Pin
from config import *


class SDLogger:
    CSV_HEADER = "channel,timestamp_us,raw_counts,filtered,status,clip_flag,pga_clip\n"

    def __init__(self):
        self._buf            = []
        self._file           = None
        self._flush_interval = SD_FLUSH_INTERVAL

    def init(self) -> None:
        import sdcard
        spi = SPI(SD_SPI_ID,
                  baudrate=1_000_000,
                  sck=Pin(SD_SCK_PIN),
                  mosi=Pin(SD_MOSI_PIN),
                  miso=Pin(SD_MISO_PIN))
        cs  = Pin(SD_CS_PIN, Pin.OUT)
        sd  = sdcard.SDCard(spi, cs)
        uos.mount(sd, '/sd')

        import time
        filename = f"/sd/ARROW_{time.ticks_ms()}.csv"
        self._file = open(filename, 'w')
        self._file.write(self.CSV_HEADER)
        self._file.flush()

    def log_sample(self, record: tuple) -> None:
        self._buf.append(record)
        if len(self._buf) >= self._flush_interval:
            self.flush()

    def log_event(self, label: str, timestamp_us: int) -> None:
        self.flush()
        self._file.write(f"EVENT,{label},{timestamp_us}\n")
        self._file.flush()

    def flush(self) -> None:
        if not self._buf or self._file is None:
            return
        for ch, ts, raw, filt, status, clip, pga in self._buf:
            self._file.write(
                f"{ch},{ts},{raw},{filt:.4f},{status},{int(clip)},{int(pga)}\n"
            )
        self._file.flush()
        self._buf.clear()

    def close(self) -> None:
        self.flush()
        if self._file:
            self._file.close()
            self._file = None
```

- [ ] **Step 5.4: Run sd_logger tests**

```
python tests/firmware/test_sd_logger.py
```

Expected:
```
PASS buffer holds samples before flush threshold
PASS auto-flush triggers at threshold
PASS flush writes rows to file
PASS log_event writes EVENT row immediately
PASS close() flushes remaining buffer

All SD logger tests PASS
```

- [ ] **Step 5.5: Commit**

```
git add pico_firmware/sd_logger.py tests/firmware/test_sd_logger.py
git commit -m "feat(upy): sd_logger — RAM buffer, auto-flush, event log, graceful close"
```

---

## Task 6: SD Logger — Arduino

**Files:**
- Create: `pico_firmware_arduino/sd_logger.h`
- Create: `pico_firmware_arduino/sd_logger.cpp`

- [ ] **Step 6.1: Create `pico_firmware_arduino/sd_logger.h`**

```cpp
#pragma once
// sd_logger.h — SD card buffered logger for ARROW.
// Buffers SampleRecords in RAM, flushes to SD every SD_FLUSH_INTERVAL samples.
// Event rows (IGNITION etc.) are written and flushed immediately.
//
// Requires: SD library (standard Arduino), SPI1 on SD_SCK/MOSI/MISO/CS pins.
// SD card must be FAT32 formatted.

#include <Arduino.h>
#include <SD.h>
#include "config.h"
#include "sampler.h"

class SDLogger {
public:
    SDLogger();

    // Mount SD, open log file. Returns false if SD init fails.
    bool begin();

    // Append record to RAM buffer. Auto-flushes when buffer reaches SD_FLUSH_INTERVAL.
    void logSample(const SampleRecord& rec);

    // Write EVENT row immediately (flushes buffer first).
    void logEvent(const char* label, uint32_t timestamp_us);

    // Write buffer to SD and clear it.
    void flush();

    // Final flush + close file.
    void close();

    bool isReady() const { return _ready; }

private:
    File   _file;
    bool   _ready;
    SampleRecord _buf[SD_FLUSH_INTERVAL];
    uint16_t     _bufCount;
};
```

- [ ] **Step 6.2: Create `pico_firmware_arduino/sd_logger.cpp`**

```cpp
#include "sd_logger.h"
#include <SPI.h>

// SPI1 instance for SD card
static SPIClassRP2040 sdSpi(spi1, SD_MISO_PIN, SD_CS_PIN, SD_SCK_PIN, SD_MOSI_PIN);

SDLogger::SDLogger() : _ready(false), _bufCount(0) {}

bool SDLogger::begin() {
    sdSpi.begin();
    if (!SD.begin(SD_CS_PIN, sdSpi)) {
        return false;
    }
    char filename[32];
    snprintf(filename, sizeof(filename), "/ARROW_%lu.csv", millis());
    _file = SD.open(filename, FILE_WRITE);
    if (!_file) return false;
    _file.println("channel,timestamp_us,raw_counts,filtered,status,clip_flag,pga_clip");
    _file.flush();
    _ready = true;
    return true;
}

void SDLogger::logSample(const SampleRecord& rec) {
    if (!_ready) return;
    if (_bufCount < SD_FLUSH_INTERVAL) {
        _buf[_bufCount++] = rec;
    }
    if (_bufCount >= SD_FLUSH_INTERVAL) {
        flush();
    }
}

void SDLogger::logEvent(const char* label, uint32_t timestamp_us) {
    if (!_ready) return;
    flush();
    _file.print("EVENT,");
    _file.print(label);
    _file.print(",");
    _file.println(timestamp_us);
    _file.flush();
}

void SDLogger::flush() {
    if (!_ready || _bufCount == 0) return;
    for (uint16_t i = 0; i < _bufCount; i++) {
        const SampleRecord& r = _buf[i];
        _file.print(r.channel);      _file.print(',');
        _file.print(r.timestamp_us); _file.print(',');
        _file.print(r.raw);          _file.print(',');
        _file.print(r.filtered, 4);  _file.print(',');
        _file.print(r.status);       _file.print(',');
        _file.print(r.clip_flag ? 1 : 0); _file.print(',');
        _file.println(r.pga_clip  ? 1 : 0);
    }
    _file.flush();
    _bufCount = 0;
}

void SDLogger::close() {
    flush();
    if (_file) _file.close();
    _ready = false;
}
```

- [ ] **Step 6.3: Static inspection checklist**

Read `sd_logger.cpp` and verify:
- [ ] `begin()` initialises `sdSpi` on SPI1 with `SD_MISO/CS/SCK/MOSI` pins
- [ ] `logSample()` does not flush until `_bufCount >= SD_FLUSH_INTERVAL`
- [ ] `logEvent()` calls `flush()` before writing the event row
- [ ] `flush()` calls `_file.flush()` after writing (ensures data on disk)
- [ ] `close()` calls `flush()` before closing the file handle

- [ ] **Step 6.4: Commit**

```
git add pico_firmware_arduino/sd_logger.h pico_firmware_arduino/sd_logger.cpp
git commit -m "feat(arduino): sd_logger — SPI1 SD card, buffered flush, event log"
```

---

## Task 7: Calibration Updates (Both Targets)

**Files:**
- Modify: `pico_firmware/calibration.py`
- Modify: `pico_firmware_arduino/calibration.h`
- Modify: `pico_firmware_arduino/calibration.cpp`

- [ ] **Step 7.1: Update `pico_firmware/calibration.py`**

Update `load_calibration()` to include `pressure_offset`:
```python
def load_calibration() -> dict:
    try:
        with open(CAL_FILE, 'r') as f:
            cal = json.load(f)
            return {
                'offset':           int(cal.get('offset', 0)),
                'scale':            float(cal.get('scale', 1.0)),
                'pressure_offset':  int(cal.get('pressure_offset', 0)),
            }
    except (OSError, json.JSONDecodeError):
        return {'offset': 0, 'scale': 1.0, 'pressure_offset': 0}
```

Update `save_calibration()` to preserve `pressure_offset` if present:
```python
def save_calibration(cal: dict) -> None:
    with open(CAL_FILE, 'w') as f:
        json.dump(cal, f)
```

(No change needed to `save_calibration` — it already writes the full dict.)

Add `save_zero_offsets(loadcell_offset: int, pressure_offset: int)` helper:
```python
def save_zero_offsets(loadcell_offset: int, pressure_offset: int) -> None:
    cal = load_calibration()
    cal['offset']          = loadcell_offset
    cal['pressure_offset'] = pressure_offset
    save_calibration(cal)
```

- [ ] **Step 7.2: Update `pico_firmware_arduino/calibration.h`**

Find the `CalibrationData` struct (or equivalent) and add `pressureOffset`:
```cpp
struct CalibrationData {
    int32_t offset;
    float   scale;
    int32_t pressureOffset;
};
```

Add declaration for new helper:
```cpp
void saveZeroOffsets(int32_t loadcellOffset, int32_t pressureOffset);
```

- [ ] **Step 7.3: Update `pico_firmware_arduino/calibration.cpp`**

In `loadCalibration()`, add fallback for `pressureOffset`:
```cpp
data.pressureOffset = doc["pressure_offset"] | 0;
```

In `saveCalibration()`, add:
```cpp
doc["pressure_offset"] = data.pressureOffset;
```

Add `saveZeroOffsets()` implementation:
```cpp
void saveZeroOffsets(int32_t loadcellOffset, int32_t pressureOffset) {
    CalibrationData cal = loadCalibration();
    cal.offset          = loadcellOffset;
    cal.pressureOffset  = pressureOffset;
    saveCalibration(cal);
}
```

- [ ] **Step 7.4: Verify calibration test**

```python
# Quick inline test — run from repo root
python -c "
import sys, types
for m in ('machine','time','struct','json','_thread','uos','ads1262'):
    sys.modules.setdefault(m, types.ModuleType(m))
import json; sys.modules['json'] = json
sys.path.insert(0,'pico_firmware')
import tempfile, os
import calibration
calibration.CAL_FILE = tempfile.mktemp(suffix='.json')
calibration.save_zero_offsets(1234, 567)
cal = calibration.load_calibration()
assert cal['offset'] == 1234
assert cal['pressure_offset'] == 567
print('PASS calibration dual-channel offset round-trip')
"
```

Expected: `PASS calibration dual-channel offset round-trip`

- [ ] **Step 7.5: Commit**

```
git add pico_firmware/calibration.py pico_firmware_arduino/calibration.h pico_firmware_arduino/calibration.cpp
git commit -m "feat: calibration — pressure_offset field + save_zero_offsets helper"
```

---

## Task 8: Main Wiring (Both Targets)

**Files:**
- Modify: `pico_firmware/main.py`
- Modify: `pico_firmware_arduino/pico_firmware_arduino.ino`

- [ ] **Step 8.1: Update `pico_firmware/main.py`**

Replace the full file:

```python
"""
Entry point. Dual-core operation.
Core 1: DRDY IRQ + Sampler.tick() → sample_queue
Core 0: drain queue → BT PKT_DATA + SD log + state machine
"""
import _thread
import time
import struct
from config import *
from ads1262 import ADS1262
from sampler import Sampler
from sd_logger import SDLogger
from calibration import load_calibration, save_zero_offsets
from ignition import Ignition
from comms import BTComms
from state_machine import StateMachine
from leds import LEDs
from watchdog import init_watchdog, feed_watchdog

sample_queue = []
_queue_lock  = _thread.allocate_lock()

_drdy_ready = bytearray(1)  # [0]=1 when DRDY fires

def _drdy_handler(pin):
    _drdy_ready[0] = 1


def core1_adc_loop(sampler: Sampler) -> None:
    sampler._adc.enable_drdy_irq(_drdy_handler)
    while True:
        if _drdy_ready[0]:
            _drdy_ready[0] = 0
            try:
                record = sampler.tick()
                _queue_lock.acquire()
                try:
                    if len(sample_queue) < QUEUE_DEPTH:
                        sample_queue.append(record)
                finally:
                    _queue_lock.release()
            except Exception:
                pass


def main() -> None:
    init_watchdog()

    adc      = ADS1262(0, SPI_CS, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN)
    ignition = Ignition()
    bt       = BTComms()
    leds     = LEDs()
    logger   = SDLogger()

    sampler  = Sampler(adc)  # runs boot sequence (verify_id, sfocal, zero samples)

    cal = load_calibration()
    save_zero_offsets(sampler._offset[CH_LOADCELL], sampler._offset[CH_PRESSURE])

    logger.init()

    sm = StateMachine(bt, ignition, leds)
    _thread.start_new_thread(core1_adc_loop, (sampler,))

    last_status_time = time.ticks_ms()

    try:
        while True:
            _queue_lock.acquire()
            try:
                snapshot = sample_queue[:]
                sample_queue.clear()
                adc_sample = snapshot[-1].raw if snapshot else None
            finally:
                _queue_lock.release()

            for rec in snapshot:
                payload = struct.pack(
                    '<IifBBB',
                    rec.timestamp_us & 0xFFFFFFFF,
                    rec.raw,
                    rec.filtered,
                    sm.state,
                    rec.channel,
                    rec.status,
                )
                bt.send_packet(PKT_DATA, payload)
                logger.log_sample((
                    rec.channel, rec.timestamp_us, rec.raw,
                    rec.filtered, rec.status, rec.clip_flag, rec.pga_clip,
                ))

            now = time.ticks_ms()
            if time.ticks_diff(now, last_status_time) >= 500:
                sm._send_status()
                last_status_time = now

            sm.update(adc_sample)
            feed_watchdog()
            time.sleep_ms(10)

    except KeyboardInterrupt:
        pass
    except Exception as e:
        ignition.force_safe()
        leds.all_off()
        raise
    finally:
        logger.close()
        ignition.force_safe()


if __name__ == "__main__":
    main()
```

Note: `StateMachine` must call `logger.log_event("IGNITION", ts)` when transitioning to STATE_FIRING. Add this call in `state_machine.py` inside the FIRE command handler:
```python
# In handle_fire() or equivalent — after setting STATE_FIRING:
# (caller passes logger reference or use a module-level callback)
```

For now, the IGNITION event is logged from `main()` by monitoring state transitions:
```python
# In the main loop, after sm.update():
if sm.state == STATE_FIRING and _prev_state != STATE_FIRING:
    logger.log_event("IGNITION", time.ticks_us())
_prev_state = sm.state
```

Add `_prev_state = STATE_IDLE` before the loop.

- [ ] **Step 8.2: Update `pico_firmware_arduino/pico_firmware_arduino.ino`**

Replace with updated version wiring in Sampler, SDLogger, extended Sample struct, and IGNITION event:

```cpp
#include <Arduino.h>
#include <pico/mutex.h>

#include "config.h"
#include "crc16.h"
#include "ads1262.h"
#include "sampler.h"
#include "sd_logger.h"
#include "ignition.h"
#include "leds.h"
#include "watchdog.h"
#include "comms.h"
#include "calibration.h"
#include "state_machine.h"

// ── Inter-core ring buffer ────────────────────────────────────────────────
static SampleRecord s_buf[QUEUE_DEPTH];
static uint16_t     s_head = 0, s_tail = 0;
static mutex_t      s_mutex;

static bool pushSample(const SampleRecord& r) {
    mutex_enter_blocking(&s_mutex);
    uint16_t next = (s_head + 1) % QUEUE_DEPTH;
    bool ok = false;
    if (next != s_tail) { s_buf[s_head] = r; s_head = next; ok = true; }
    mutex_exit(&s_mutex);
    return ok;
}

static bool popSample(SampleRecord& out) {
    mutex_enter_blocking(&s_mutex);
    bool ok = false;
    if (s_head != s_tail) { out = s_buf[s_tail]; s_tail = (s_tail+1)%QUEUE_DEPTH; ok = true; }
    mutex_exit(&s_mutex);
    return ok;
}

static bool peekLatest(SampleRecord& out) {
    mutex_enter_blocking(&s_mutex);
    bool ok = false;
    if (s_head != s_tail) {
        uint16_t latest = (s_head == 0) ? QUEUE_DEPTH-1 : s_head-1;
        out = s_buf[latest]; ok = true;
    }
    mutex_exit(&s_mutex);
    return ok;
}

// ── DRDY interrupt flag ───────────────────────────────────────────────────
static volatile bool drdy_ready = false;
static void drdy_isr() { drdy_ready = true; }

// ── Subsystems ────────────────────────────────────────────────────────────
static ADS1262     adc(0, SPI_CS_PIN, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN);
static Sampler     sampler(adc);
static SDLogger    logger;
static Ignition    ignition;
static LEDs        leds;
static BTComms     bt;
static StateMachine* sm = nullptr;

// ── Core 0 ────────────────────────────────────────────────────────────────
void setup() {
    initWatchdog();
    ignition.begin();
    leds.begin();
    analogReadResolution(12);
    bt.begin();

    mutex_init(&s_mutex);

    sm = new StateMachine(bt, ignition, leds);

    if (!logger.begin()) {
        // SD init failed — continue without logging; LEDs can signal this
        leds.setFault();
    }
}

void loop() {
    static uint32_t lastStatusMs = 0;
    static uint8_t  prevState    = STATE_IDLE;

    SampleRecord rec;
    while (popSample(rec)) {
        // Build PKT_DATA: [ts:uint32][raw:int32][filtered:float32][state:uint8][ch:uint8][status:uint8]
        uint8_t payload[15];
        memcpy(payload + 0, &rec.timestamp_us, 4);
        memcpy(payload + 4, &rec.raw,          4);
        memcpy(payload + 8, &rec.filtered,     4);
        payload[12] = sm->state;
        payload[13] = rec.channel;
        payload[14] = rec.status;
        bt.sendPacket(PKT_DATA, payload, 15);
        logger.logSample(rec);
    }

    uint32_t now = millis();
    if (now - lastStatusMs >= 500) {
        sm->sendStatus();
        lastStatusMs = now;
    }

    if (sm->state == STATE_FIRING && prevState != STATE_FIRING) {
        logger.logEvent("IGNITION", micros());
    }
    prevState = sm->state;

    SampleRecord latest;
    bool hasLatest = peekLatest(latest);
    sm->update(hasLatest, hasLatest ? latest.raw : 0);

    feedWatchdog();
    delay(10);
}

// ── Core 1 ────────────────────────────────────────────────────────────────
void setup1() {
    delay(200);
    sampler.begin();  // verify_id, sfocal, zero-sample collection
    adc.enableDrdyIrq(drdy_isr);
}

void loop1() {
    if (drdy_ready) {
        drdy_ready = false;
        SampleRecord rec = sampler.tick();
        pushSample(rec);
    }
}
```

- [ ] **Step 8.3: Static inspection checklist**

Read the updated `.ino` and verify:
- [ ] `setup()` calls `logger.begin()` (SD init before any samples arrive)
- [ ] `setup1()` calls `sampler.begin()` then `adc.enableDrdyIrq(drdy_isr)`
- [ ] `loop1()` clears `drdy_ready` before calling `sampler.tick()` (prevents double-read)
- [ ] `loop()` logs IGNITION event exactly on `STATE_IDLE→STATE_FIRING` transition
- [ ] PKT_DATA payload is 15 bytes in correct order: ts(4)+raw(4)+filtered(4)+state(1)+ch(1)+status(1)
- [ ] `logger.close()` is NOT called in `loop()` — it's called in the fault handler in `state_machine.cpp`

Add `logger.close()` call to the fault path in `state_machine.cpp`. Find the `force_safe()` or fault transition and add:
```cpp
// In StateMachine::forceSafe() or equivalent:
extern SDLogger logger;  // declared extern — logger is global in .ino
logger.close();
```

Actually, pass logger reference to StateMachine constructor instead:
- Modify `StateMachine` constructor to accept `SDLogger&` and store it, call `_logger.close()` in `forceSafe()`.
- This is a larger refactor; for now, declare `logger` as `extern` in `state_machine.cpp` and call `logger.close()` in the fault path.

Add to top of `state_machine.cpp`:
```cpp
#include "sd_logger.h"
extern SDLogger logger;
```

Add `logger.close();` in `forceSafe()` before transitioning state.

- [ ] **Step 8.4: Commit**

```
git add pico_firmware/main.py pico_firmware_arduino/pico_firmware_arduino.ino pico_firmware_arduino/state_machine.cpp pico_firmware_arduino/state_machine.h
git commit -m "feat: main wiring — sampler+sd_logger integration, DRDY irq, PKT_DATA extended to 15 bytes"
```

---

## Task 9: Desktop Protocol Update

**Files:**
- Modify: `desktop_app/core/config_shared.py`
- Modify: `desktop_app/core/comms.py`
- Test: run existing desktop test suite + new PKT_DATA test

- [ ] **Step 9.1: Write failing PKT_DATA parse test**

Add to an inline test script (run from repo root):

```python
# tests/test_pkt_data_v2.py
import sys, struct
sys.path.insert(0, 'desktop_app')
from core.comms import build_packet, parse_packet
from core.config_shared import PKT_DATA, PACKET_START_BYTE, PKT_DATA_V2_LEN

def test_pkt_data_v2_round_trip():
    ts_us    = 1_234_567
    raw      = -50000
    filtered = 9.81
    state    = 0x01  # STATE_ARMED
    channel  = 0
    status   = 0x08

    payload = struct.pack('<IifBBB', ts_us, raw, filtered, state, channel, status)
    assert len(payload) == PKT_DATA_V2_LEN, f"payload must be {PKT_DATA_V2_LEN} bytes, got {len(payload)}"

    pkt    = build_packet(PKT_DATA, payload, seq=1)
    result = parse_packet(pkt)
    assert result is not None, "parse_packet returned None"
    assert result['type'] == PKT_DATA
    assert result['payload'] == payload

    ts2, raw2, filt2, state2, ch2, status2 = struct.unpack('<IifBBB', result['payload'])
    assert ts2    == ts_us
    assert raw2   == raw
    assert abs(filt2 - filtered) < 0.001
    assert state2 == state
    assert ch2    == channel
    assert status2 == status
    print(f"PASS PKT_DATA v2 round-trip: ts={ts2}, raw={raw2}, filt={filt2:.3f}, ch={ch2}, status={status2:#04x}")

if __name__ == '__main__':
    test_pkt_data_v2_round_trip()
    print("PASS PKT_DATA v2 test")
```

- [ ] **Step 9.2: Run to verify failure**

```
python tests/test_pkt_data_v2.py
```

Expected: `ImportError: cannot import name 'PKT_DATA_V2_LEN' from 'core.config_shared'`

- [ ] **Step 9.3: Update `desktop_app/core/config_shared.py`**

Add after the existing PKT_DATA constants:
```python
# PKT_DATA v2 payload (15 bytes)
# [timestamp_us: uint32 LE][raw_counts: int32 LE][filtered: float32 LE]
# [state: uint8][channel: uint8][status: uint8]
PKT_DATA_V2_LEN = 15
PKT_DATA_CH_LOADCELL = 0
PKT_DATA_CH_PRESSURE = 1
```

- [ ] **Step 9.4: Update `desktop_app/core/comms.py`**

Find the method that handles `PKT_DATA` packets (likely `_process_data_packet` or equivalent in `CommsThread`). Update to unpack the new 15-byte payload:

```python
import struct as _struct

def _parse_data_payload(payload: bytes) -> dict | None:
    if len(payload) == 15:
        ts_us, raw, filtered, state, channel, status = _struct.unpack('<IifBBB', payload)
        return {
            'timestamp_us': ts_us,
            'raw_counts':   raw,
            'filtered':     filtered,
            'state':        state,
            'channel':      channel,
            'status':       status,
        }
    elif len(payload) == 9:
        # Legacy 9-byte format (firmware not yet updated)
        ts_us, raw, state = _struct.unpack('<IiB', payload)
        return {
            'timestamp_us': ts_us,
            'raw_counts':   raw,
            'filtered':     0.0,
            'state':        state,
            'channel':      0,
            'status':       0,
        }
    return None
```

Replace the existing PKT_DATA handling in `CommsThread._process_packet()` to call `_parse_data_payload(result['payload'])` and emit the signal with the resulting dict.

- [ ] **Step 9.5: Run PKT_DATA test**

```
python tests/test_pkt_data_v2.py
```

Expected:
```
PASS PKT_DATA v2 round-trip: ts=1234567, raw=-50000, filt=9.810, ch=0, status=0x08
PASS PKT_DATA v2 test
```

- [ ] **Step 9.6: Run full desktop test suite**

```
cd desktop_app && python -c "
import sys
sys.path.insert(0,'.')
import core.comms, core.analysis, core.exporter, core.data_buffer, core.config_shared
from ui.arm_panel import ArmPanel
from ui.connect_panel import ConnectPanel
from ui.live_plot import LivePlotWidget
print('All imports OK')
"
```

Expected: `All imports OK`

- [ ] **Step 9.7: Commit**

```
git add desktop_app/core/config_shared.py desktop_app/core/comms.py tests/test_pkt_data_v2.py
git commit -m "feat: desktop — PKT_DATA v2 (15-byte, dual-channel, status byte), legacy 9-byte fallback"
```

---

## Task 10: Documentation Update

**Files:**
- Modify: `PIN_REFERENCE.md`
- Modify: `HARDWARE_REF.md`
- Modify: `FIRMWARE_SETUP.md`

- [ ] **Step 10.1: Update `PIN_REFERENCE.md`**

Change GPIO 10 row from `MOSFET_GATE` to `SD_SCK` and add the new rows:

```markdown
| GPIO | Signal | Direction | Notes |
|------|--------|-----------|-------|
|  7   | MOSFET_GATE | OUT | Ignition MOSFET gate. HIGH=fire. Default LOW=SAFE. **Moved from GPIO 10.** |
|  8   | SD_MISO     | IN  | SD card SPI1 MISO |
|  9   | SD_CS       | OUT | SD card chip select (active LOW) |
| 10   | SD_SCK      | OUT | SD card SPI1 clock (**was MOSFET_GATE**) |
| 11   | SD_MOSI     | OUT | SD card SPI1 MOSI |
```

- [ ] **Step 10.2: Update `HARDWARE_REF.md`**

Add a new section:

```markdown
## Dual-Channel ADS1262 Setup

### Load Cell Channel (CH0)
- Input: AIN0(+), AIN1(−) differential
- PGA Gain: ×32
- Reference: **Ratiometric** — connect REFP0 to Pico 3V3 rail; connect REFN0 to AGND

### Pressure Sensor Channel (CH1)
- Input: AIN2(+), AINCOM(−) single-ended
- PGA Gain: ×1
- Reference: Internal 2.5V
- **Voltage divider required:** 0–5V sensor output → 10kΩ/10kΩ divider → AIN2 (max 2.5V at AIN2)

### SD Card (SPI1)
- Module: Standard SPI SD card breakout, FAT32 formatted
- Pins: SCK=GPIO10, MOSI=GPIO11, MISO=GPIO8, CS=GPIO9
- Required Arduino library: `SD` (built into Arduino IDE)
- Required MicroPython module: `sdcard` (copy `sdcard.py` from MicroPython lib to Pico)
```

- [ ] **Step 10.3: Update `FIRMWARE_SETUP.md`**

Add SD card setup section:

```markdown
## SD Card Setup

1. Format SD card as FAT32
2. Insert into SPI SD module wired to GPIO 8–11
3. Arduino: `SD.h` is bundled with the IDE — no extra install needed
4. MicroPython: copy `sdcard.py` from the MicroPython extras repo to the Pico root filesystem

Log files are created as `ARROW_<boot_ms>.csv` on the SD card root.
Timestamps are relative to boot (microseconds). No RTC is present.
```

- [ ] **Step 10.4: Commit**

```
git add PIN_REFERENCE.md HARDWARE_REF.md FIRMWARE_SETUP.md
git commit -m "docs: update pin reference, hardware ref, firmware setup for dual-channel + SD card"
```

- [ ] **Step 10.5: Push all commits**

```
git push origin main
```

---

## Self-Review Checklist

### Spec coverage

| Spec requirement | Covered by |
|---|---|
| Verify ADS1262 ID on boot | Task 2 — `verify_id()` |
| DRDY interrupt, never poll | Task 2 — `enable_drdy_irq()`, Task 8 — `drdy_isr` |
| Log raw ADC counts alongside processed | Task 8 — PKT_DATA carries both `raw` and `filtered` |
| Write to SD card | Tasks 5–6 — `SDLogger` |
| PGA gain 64→32 load cell, gain 1 pressure | Task 1 — config + Task 2 — `set_channel()` |
| Ratiometric reference for load cell | Task 2 — `configure()` + `set_channel()` |
| Microsecond timestamp per sample | Task 8 — `SampleRecord.timestamp_us` |
| Flush SD every 500 samples | Tasks 5–6 — `SD_FLUSH_INTERVAL=500` |
| SFOCAL on startup | Task 2 — `sfocal()` |
| 200 zero samples per channel | Task 3–4 — `_collectZeroSamples()` |
| IIR pre-warm | Task 3–4 — filter pre-warm in `_collect_zero_samples` |
| 5-point median filter | Task 3–4 — `_medianFilter()` |
| IIR 100Hz load cell / 50Hz pressure | Task 3–4 — `IIR_ALPHA[]` |
| STATUS byte on every read | Task 2 — 7-byte response frame |
| Chop mode (MODE0) | Task 2 — `configure()` |
| Channel alternation + immediate MUX switch | Task 3–4 — `tick()` |
| Range clip + flag | Task 3–4 — `_clip()` |
| EVENT IGNITION row | Task 8 — `logEvent("IGNITION",...)` |
| PGA clip flag logged separately | Task 3–4 — `SampleRecord.pga_clip` |
| DRDY timeout + re-init | Task 2 — timeout in `readData()` |
| Graceful shutdown | Task 8 — `finally: logger.close()` (uPy), `logger.close()` in fault path (Arduino) |
| Desktop protocol updated | Task 9 |
| Docs updated | Task 10 |
