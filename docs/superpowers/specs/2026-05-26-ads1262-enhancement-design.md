# ADS1262 Enhancement Design
**Date:** 2026-05-26
**Status:** Approved
**Targets:** Arduino (`pico_firmware_arduino/`) primary; MicroPython (`pico_firmware/`) maintained in parallel

---

## Overview

Extend the ORBIT firmware from a single-channel load-cell ADC to a dual-channel (load cell + pressure) acquisition system with SD card data logging, hardware interrupt-driven sampling, a DSP filter pipeline, and full ADS1262 STATUS byte monitoring.

All three requirement tiers (Must Have, Should Have, Good to Have) are in scope for this implementation pass.

---

## Hardware Changes

### Pin Reassignments

| Signal | Old GPIO | New GPIO | Reason |
|---|---|---|---|
| `MOSFET_GATE` | 10 | 7 | Free GPIO10 for SPI1 SCK |

### New SD Card Block (SPI1)

| Signal | GPIO |
|---|---|
| SPI1 SCK | 10 |
| SPI1 MOSI | 11 |
| SPI1 MISO | 8 |
| SD CS | 9 |

### New Pressure Sensor Input

- 0–5V analog output sensor (e.g. MPX series)
- **Hardware requirement:** 2:1 resistor voltage divider on sensor output before AIN2 (5V → 2.5V max input)
- ADS1262 input: AIN2 (positive) vs AINCOM (negative), single-ended

---

## Architecture

### Module Structure (unchanged boundaries, two new modules)

```
ads1262      — pure register-level ADC driver (extended)
sampler      — NEW: dual-channel orchestration + filter pipeline
sd_logger    — NEW: RAM buffer + SD card flush
calibration  — updated: pressure_offset added
config       — updated: new pins, channel constants, filter params
main / .ino  — updated: wires sampler, sd_logger; Core 1 uses DRDY interrupt
```

### Dual-Core Assignment

| Core | Arduino | MicroPython |
|---|---|---|
| Core 1 | `setup1()` / `loop1()` — DRDY ISR + `sampler.tick()` | `core1_adc_loop()` — DRDY IRQ flag + `sampler.tick()` |
| Core 0 | `loop()` — queue drain, BT, SD log, state machine | `main()` — queue drain, BT, SD log, state machine |

---

## Section 1 — Config Changes

### New / changed constants (both `config.py` and `config.h`)

```
MOSFET_GATE_PIN     = 7       # was 10

SD_SPI              = 1
SD_SCK_PIN          = 10
SD_MOSI_PIN         = 11
SD_MISO_PIN         = 8
SD_CS_PIN           = 9

PRESSURE_MUXP       = 0x02    # AIN2
PRESSURE_MUXN       = 0x0A    # AINCOM
PRESSURE_GAIN_CODE  = GAIN_1  # 0x00

LOADCELL_REFMUX     = 0x01    # REFP0/REFN0 ratiometric
PRESSURE_REFMUX     = 0x00    # internal 2.5V

SD_FLUSH_INTERVAL   = 500     # samples between SD flushes
MEDIAN_WINDOW       = 5       # median filter tap count
DRDY_TIMEOUT_MS     = 5       # DRDY must assert within this
LOADCELL_LPF_HZ     = 100.0   # IIR cutoff for load cell channel
PRESSURE_LPF_HZ     = 50.0    # IIR cutoff for pressure channel
ZERO_SAMPLE_COUNT   = 200     # samples per channel for zero-mean init

# Physical range limits (after offset subtraction, in raw ADC counts)
# Populated from known sensor specs; samples outside range are flagged
LOADCELL_CLIP_MIN   = -2_147_483_648   # full 32-bit range; tighten after calibration
LOADCELL_CLIP_MAX   =  2_147_483_647
PRESSURE_CLIP_MIN   =  0
PRESSURE_CLIP_MAX   =  2_147_483_647   # 0–2.5V maps to 0–full-scale at gain 1
```

### Channel index constants

```
CH_LOADCELL = 0
CH_PRESSURE = 1
```

---

## Section 2 — ADS1262 Driver Changes

### Boot sequence additions

1. `verify_id()` — reads `REG_ID` (0x00), asserts value `== 0x21`; raises `RuntimeError("ADS1262 ID mismatch")` on failure. Called before any configuration.
2. `sfocal()` — sends command byte `0x16` (CMD_SFOCAL1, *self* offset calibration — no shorted-input external wiring needed). Waits one conversion period (1/DR seconds) for calibration to complete. Note: the user spec says "SYOCAL"; the ADS1262 command `0x14` is SYOCAL1 (requires externally shorted inputs) and `0x16` is SFOCAL1 (internal self-test, safe to call at boot). SFOCAL1 is used here.

### Register configuration changes

| Register | Field | Old value | New value | Effect |
|---|---|---|---|---|
| `INTERFACE` (0x02) | STATUS+CRC | `0x04` (CRC only) | `0x0C` (STATUS bit3 + CRC bits[2:1]) | Prepends STATUS byte to every read |
| `MODE0` (0x03) | CHOP[2:1] | `0x00` | `0x02` (bits[2:1]=01) | Input chop for offset cancellation |
| `REFMUX` (0x0F) | — | `0x00` (internal) | Per-channel (see `set_channel`) | Ratiometric for load cell |

### Response frame change

With STATUS byte enabled, `RDATA1` returns 7 bytes:

```
[STATUS][DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L]
```

CRC-16 is computed over all 5 bytes `[STATUS, DATA3, DATA2, DATA1, DATA0]`.

### `read_data()` return type change

```
Before: int               (raw_32)
After:  (int, int)        (raw_32, status_byte)
```

STATUS byte bit definitions (from ADS1262 datasheet):
- Bit 6: `PGAD_ALM` — PGA differential alarm
- Bit 5: `PGAH_ALM` — PGA high-side alarm  
- Bit 4: `PGAL_ALM` — PGA low-side alarm (clip indicator)
- Bit 3: `RDY` — conversion ready
- Bit 2: `EXTCLK` — external clock detected
- Bit 1-0: `ADC2` / `ADC1` flags

`PGAL_ALM | PGAH_ALM` set = PGA clipping; logged separately.

### `set_channel(ch: int)` — new method

Writes `REG_INPMUX`, `REG_MODE2` (gain), `REG_REFMUX` for the given channel.
Called *immediately after* reading the current channel so the ADS1262 has maximum
settling time before the next DRDY.

```
ch=0 (load cell): INPMUX=0x01, MODE2=(DR_7200<<4)|GAIN_32, REFMUX=0x01
ch=1 (pressure):  INPMUX=0x2A, MODE2=(DR_7200<<4)|GAIN_1,  REFMUX=0x00
```

### DRDY timeout + re-init

If DRDY does not assert within `DRDY_TIMEOUT_MS` (5ms):
1. Log timeout event
2. Call `reset()` then `_configure()`
3. Resume; do not raise (recovery should be transparent to Core 0)

### DRDY interrupt

- **Arduino:** `attachInterrupt(digitalPinToInterrupt(ADS_DRDY_PIN), drdy_isr, FALLING)` called from `setup1()`. ISR sets `volatile bool drdy_ready = true`.
- **MicroPython:** `drdy_pin.irq(handler=_drdy_handler, trigger=Pin.IRQ_FALLING)`. Handler sets `_drdy_flag = True`.

---

## Section 3 — New: `sampler` Module

### Responsibility

Owns the `ADS1262` instance. Runs the full per-sample pipeline: channel alternation → offset subtraction → median filter → IIR low-pass → range clip. Exposes a single `tick()` method to Core 1.

### Init sequence (called once before Core 1 starts)

```
1. adc.verify_id()
2. adc.syocal()
3. adc.start_continuous()
4. For each channel (0, 1):
   a. adc.set_channel(ch)
   b. Collect ZERO_SAMPLE_COUNT (200) samples at CAL_RATE_CODE (400 SPS)
   c. offset[ch] = mean(samples)
   d. Pre-warm IIR state: run all 200 samples through median + IIR filter
5. adc.set_channel(0)  # start on load cell
6. adc.set_data_rate(DR_7200)
```

Pre-warming the IIR with zero samples eliminates the startup transient at t=0.

### `tick()` — called from Core 1 when `drdy_ready` flag is set

```
1. raw, status = adc.read_data()
2. ch = adc.current_channel
3. adc.set_channel(next_channel)         # switch immediately for settling
4. ts_us = time.ticks_us() / time_us()
5. corrected = raw - offset[ch]
6. median_out = median_filter(ch, corrected)
7. iir_out = iir_filter(ch, median_out)
8. clipped, clip_flag = clip(ch, iir_out)
9. pga_clip = bool(status & 0x30)        # PGAH_ALM | PGAL_ALM
10. return SampleRecord(ch, ts_us, raw, clipped, status, clip_flag, pga_clip)
```

### Filter parameters

Effective sample rate per channel = 7200 / 2 = 3600 SPS (with chop, may halve; α values adjusted accordingly in implementation).

```
IIR first-order: y[n] = α*x[n] + (1-α)*y[n-1]
α = 2π*fc / (2π*fc + fs_per_channel)

Load cell (fc=100Hz, fs=3600): α ≈ 0.149
Pressure  (fc=50Hz,  fs=3600): α ≈ 0.080
```

Exact α values computed and verified in implementation against actual achieved sample rate.

### Per-channel state

```
offset[2]          — int, raw ADC counts at zero load
iir_state[2]       — float, last IIR output
median_buf[2][5]   — circular buffer for 5-point median
median_idx[2]      — write index into median buffer
current_channel    — int (0 or 1)
```

---

## Section 4 — New: `sd_logger` Module

### Responsibility

Buffers sample records in RAM and flushes to SD card every `SD_FLUSH_INTERVAL` samples. Writes event markers immediately (not buffered).

### Record format (CSV columns)

```
channel, timestamp_us, raw_counts, filtered_value, status_byte, clip_flag, pga_clip_flag
```

### File naming

```
ORBIT_<boot_ms>.csv   — created on init, where boot_ms = ticks_ms() / micros() at logger init
```

No RTC is available; the filename is the Pico's millisecond uptime at logger init. All sample timestamps are also relative to boot (`time.ticks_us()` / `micros()`), so they are self-consistent within a session.

### API

```
sd_logger.init()                          — mount SD, open file, write CSV header
sd_logger.log_sample(record)              — append to RAM buffer; auto-flush at 500
sd_logger.log_event(label, ts_us)         — write EVENT row immediately, flush buffer
sd_logger.flush()                         — write buffer to SD, clear buffer
sd_logger.close()                         — final flush + close file handle
```

### Flush strategy

- Auto-flush when buffer reaches `SD_FLUSH_INTERVAL` (500 samples)
- `log_event()` triggers immediate flush before writing the event row (ensures all preceding data is on disk before the ignition marker)
- `close()` called on graceful shutdown

### Graceful shutdown

- **MicroPython:** `try/except KeyboardInterrupt` in `main()` → `sd_logger.close()`
- **Arduino:** called from `setup()`'s exception handler and from watchdog/fault path in `state_machine`

---

## Section 5 — `calibration` and `main` Wiring

### `calibration` changes

- `/cal.json` gains `pressure_offset` field (int32, default 0)
- Zero-mean offsets from sampler init are saved back to `/cal.json` after collection so they survive reboot
- `load_calibration()` returns dict with both `loadcell_offset`, `pressure_offset`, `loadcell_scale`

### `main.py` / `.ino` wiring

**Arduino:**
```
setup():   init SD logger, init sampler (runs zero-mean collection), save cal
setup1():  attach DRDY interrupt
loop1():   if drdy_ready: record = sampler.tick(); push to shared queue; drdy_ready=false
loop():    drain queue → sd_logger.log_sample()
                       → bt.send_packet(PKT_DATA, record)
                       → state_machine.update()
           on FIRE command: sd_logger.log_event("IGNITION", ts_us)
           on exception/fault: sd_logger.close(); force_safe()
```

**MicroPython:**
```
main():    init sampler, init sd_logger, start Core 1
core1():   if _drdy_flag: record = sampler.tick(); queue.append(record); _drdy_flag=False
main loop: drain queue → sd_logger.log_sample()
                       → bt.send_packet()
                       → state_machine.update()
           KeyboardInterrupt: sd_logger.close(); force_safe()
```

### PKT_DATA payload extension

Add `channel` byte and `status_byte` to the existing payload so the desktop app receives both channels and the raw STATUS for post-processing.

New payload layout (little-endian):
```
[timestamp_us: uint32][raw_counts: int32][filtered: float32][state: uint8][channel: uint8][status: uint8]
```

`core/config_shared.py` and `comms.py` updated to match.

---

## Implementation Order

1. `config` — pin constants, new channel/filter/SD constants
2. `ads1262` — ID check, SYOCAL, STATUS byte, chop, set_channel, DRDY interrupt
3. `sampler` — new module (init sequence, tick, filters)
4. `sd_logger` — new module (buffer, flush, event log)
5. `calibration` — dual-channel cal file
6. `main` / `.ino` — wire everything, PKT_DATA extension
7. `core/config_shared.py` + `core/comms.py` — desktop protocol update

Commits: after each numbered step above.

---

## Hardware Notes

1. **Voltage divider required** on pressure sensor output: 10kΩ/10kΩ from sensor output to AIN2/GND brings 5V max down to 2.5V max, within ADS1262 AIN abs-max for 3.3V AVDD.
2. **REFP0 wiring** for ratiometric: connect REFP0 to Pico 3V3 rail; connect REFN0 to AGND.
3. **MOSFET gate** moves to GPIO7 — update PCB/breadboard accordingly.
4. **SD card module** on SPI1 (GPIO 8–11); SD card must be FAT32 formatted.
