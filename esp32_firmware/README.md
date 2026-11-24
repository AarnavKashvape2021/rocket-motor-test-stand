# ARROW — ESP32 firmware

Standalone, button-triggered motor test stand firmware for an **ESP32 DevKit v1**
(ESP32-WROOM-32). Ported from `teensy_firmware/`, with the strain gauges and thermal
sensors removed: one load cell, one SD card, one button, two pyro channels.

- **ADC:** ADS1262, differential pair on **AIN0(+) / AIN1(−)**, **PGA gain 32**,
  **4800 SPS through the sinc4 filter** (−3 dB at 1077 Hz), ratiometric AVDD/AVSS
  reference. Until 2026-11 it ran 38400 SPS, which the chip can only do with sinc5: about
  12× the noise (datasheet Table 1) for bandwidth a thrust curve doesn't use.
- **Build:** Arduino IDE or `arduino-cli`, board **DOIT ESP32 DEVKIT V1**
  (`esp32:esp32:esp32doit-devkit-v1`), Arduino-ESP32 core 3.x.
- **Dependencies:** none beyond the ESP32 core. `SPI`, `FS`, `SD`, and `Preferences`
  all ship with it — nothing to install.

```
arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware
arduino-cli upload  --fqbn esp32:esp32:esp32doit-devkit-v1 -p COM<N> esp32_firmware
```

Current build: 28% of flash, 25 KB static RAM, ~302 KB heap free.

---

## Wiring

All pins live in `config.h` and nowhere else.

### ADS1262 → ESP32 (VSPI)

| ADS1262 | ESP32 silkscreen | GPIO |
|---|---|---|
| DRDY | D21 | 21 |
| MISO / DOUT | D19 | 19 |
| MOSI / DIN | D18 | 18 |
| SCLK | D5 | 5 |
| CS | TX2 | 17 |
| START | RX2 | 16 |
| RESET | D4 | 4 |

### microSD → ESP32 (HSPI)

| SD | ESP32 silkscreen | GPIO |
|---|---|---|
| MISO | D33 | 33 |
| MOSI | **D26** | 26 |
| SCK | D25 | 25 |
| CS | D27 | 27 |

> **SD MOSI:** the spec said *D29*, but **the ESP32 has no GPIO29** — it skips 20, 24,
> and 28–31. GPIO26 is the header neighbour of SD_SCK (25) and SD_CS (27), so that is
> what is configured. If your card is actually on a different pin, change
> `SD_MOSI_PIN` in `config.h`.

The two SPI buses are deliberately separate. A microSD card can stall for 100–250 ms
during internal garbage collection; sharing a bus with the ADC would turn every one of
those stalls into lost samples.

### Control

| Function | GPIO | Notes |
|---|---|---|
| Pyro ch1 gate | 12 | **strapping pin — see below** |
| Pyro ch2 gate | 13 | fired simultaneously with ch1 |
| Button | 15 | `INPUT_PULLUP`, active LOW, button to GND |
| LED red / green / blue | 32 / 22 / 23 | **placeholder — set to your wiring** |
| Buzzer | 14 | **placeholder — set to your wiring** |

> **LED and buzzer pins are placeholders.** They are the free output-capable GPIOs left
> after everything else, marked `TODO: confirm` in `config.h`. Change those four lines
> and nothing else needs to move.

### ⚠ Strapping pins — read before first power-up

**GPIO12 (pyro ch1) is MTDI.** It must be LOW when the ESP32 releases reset, or the chip
selects a 1.8 V flash supply and will not boot at all. The 10 kΩ gate pull-down holds it
LOW, so the wiring as specified is safe — but **confirm that pull-down is actually
populated**, and never fit a pull-*up* on this gate.

**GPIO15 (button) is MTDO.** Holding the button through boot silences the ROM bootloader
log on TX0. Harmless, but it explains a missing boot banner.

GPIO16/17 are PSRAM pins on WROVER modules. The DevKit v1 is a plain WROOM-32 with no
PSRAM, so they are free for ADS CS/START.

---

## Sequence

```
IDLE --press--> COUNTDOWN (25 s, red 2 Hz) --> WARNING (5 s, red solid + buzzer)
     --> FIRING (12 s capture, 2 s MOSFET pulse) --> POSTBURN (20 s) --> IDLE
```

A second press during COUNTDOWN or WARNING cancels and returns to IDLE.

---

## What it writes to the card

Files are numbered from a session counter kept in the ESP32's internal flash, so they
increment across power cycles instead of colliding.

| File | Contents |
|---|---|
| `ARROW_nnnn.csv` | `t_us,raw_counts,force_n,event` — decimated samples and state events |
| `BURST_nnnn.bin` | the full-rate burn, as fixed 4096-byte binary frames |
| `BURST_nnnn.json` | capture metadata: rate, gain, tare offset, N/count scale |

The ADC free-runs at 4800 SPS in every state, but only `STATE_FIRING` streams every
sample. Other states decimate into the CSV (100 SPS idle, 200 SPS post-burn) so an idle
stand does not log full rate into the card indefinitely.

### Decoding a burst

```
python esp32_firmware/tools/decode_burst.py BURST_0001.bin
```

Produces `BURST_0001.csv` with `t_s,raw_counts,force_n`. It reads the sidecar `.json`
automatically, falls back to `config.h` defaults if the sidecar is missing, and reports
dropped frames, PGA clipping, and reference alarms on stderr.

**Captures made before the ADS1262 INTERFACE fix** (commit `7c0cc35`, which includes static fire 2) stored every sample shifted by one byte. Their sidecar has no `ads_interface` field, and the decoder warns about them. Recover them with:

```
python esp32_firmware/tools/decode_burst.py BURST_0005.bin --recover-misaligned
```

The recovery is exact. The 6th byte clocked on every read was the ADC repeating the data's top byte, so each stored sample is the true count rotated by one byte. The decoder also checks the stored PGA/REF frame flags (really bits of that top byte) against the rebuilt values and prints `status flags match on N/N frames`. Static fire 2 matches on 266/266.

The decoder also re-zeroes or re-scales a capture: `--tare-window START END` (median of a quiet span before ignition) and `--scale N_PER_COUNT` (a newer calibration).

### Calibrating the load cell

Until calibrated, force uses the theoretical scale from `config.h`: a 300 kg cell at 2.000 mV/V, about 2.14e-5 N/count. The boot log shows the source in use: `(theoretical)`, `(config.h)` or `(NVS)`.

1. Flash `tools/lc_test` with `CAL_MODE = 1` and open the Serial Monitor at 115200.
2. With the cell unloaded, let the tare settle. Then hang at least three known masses (5, 10, 20 kg), loading them up and then back down, and note the tared counts for each.
3. Fit N/count as the slope of (mass × 9.80665) against counts. Check the residuals; loading and unloading should agree.
4. Put the slope in `CALIBRATED_N_PER_COUNT` in `config.h`, flash `esp32_firmware`, and confirm the boot log says `(config.h)`.
5. Check a fourth mass reads within 0.5%.
6. Re-decode older captures with `decode_burst.py --scale <value>`.

`lc_test` runs a different data rate and filter than the main firmware. That doesn't matter: the ADS1262's sinc filters have unity DC gain, so N/count carries over.

---

## Why this is not just the Teensy sketch with the pins changed

The Teensy held the entire 7 s burn in a 453 KB OCRAM buffer and wrote CSV afterwards.
**The ESP32-WROOM-32 has ~320 KB of DRAM in total**, so that approach is not available,
and three things had to change.

**1. The burn streams to the card as it happens.** This was designed for 38400 SPS,
where a 7 s capture with per-sample timestamps is 2.15 MB. Dropping the per-sample
timestamp halves the byte rate: the ADS1262 free-runs off its internal oscillator at a
fixed rate, so sample *N*'s time is recoverable from one timestamp per 1020-sample frame.
`decode_burst.py` measures the real rate from the stamps (static fire 2 ran 0.41% fast).
At 38400 SPS that made the stream 154 kB/s. At today's 4800 SPS it is 19 kB/s, so the
margins are now very large. Frames are exactly 4096 B so every write lands sector-aligned.

**2. Internal flash is not usable as the burst buffer.** This was the original plan, and
it does not work on this chip: an `esp_partition_write` disables the instruction cache
and **halts the other core** for roughly 8 ms per 4 KB. At 307 kB/s that is ~600 ms of
halt per second — most of the burn lost. The same hazard is why calibration and the
session counter (which do write internal flash, via NVS) are touched only during
`setup()`, never while the ADC task is running.

**3. Three tasks across two cores.**

| Core | Task | Prio | Role |
|---|---|---|---|
| 0 | `adcTask` | 21 | busy-polls DRDY, reads the ADS1262, packs frames |
| 1 | `stateTask` | 5 | button, state machine, ignition timing, LEDs (2 ms tick) |
| 1 | `sdTask` | 3 | drains the frame ring to the card; allowed to block |
| 1 | `loop()` | 1 | 5 s serial heartbeat |

A 128 KB lock-free ring sits between `adcTask` and `sdTask` and absorbs ~6.8 s of SD
stall at 4800 SPS (it was ~0.85 s at 38400). `stateTask` sits deliberately **above** `sdTask`: a card stall must never delay
the fire pulse or a cancel press.

### Safety changes worth knowing about

- **The fire pulse cutoff is hardware-timed.** The Teensy ended the pulse from a
  `millis()` check in `loop()`. Here the authoritative cutoff is a one-shot `esp_timer`
  whose callback preempts everything, because on this chip `loop()`'s core is shared
  with SD writes that can block for a quarter second — which would have silently
  extended a live ignition pulse. `ignition.update()` still polls as a backup.
- **`ADC_TASK_PRIO` must stay below 22.** The `esp_timer` service task is priority 22 and
  is pinned to core 0 by this core's sdkconfig — the same core as the ADC task, which
  busy-polls and never blocks. At priority 24 it starved `esp_timer` outright and the
  pyro cutoff above would never have fired. There is a `static_assert` guarding this.
- **Idle-task watchdog monitoring is disabled** (`idle_core_mask = 0`), because core 0's
  idle task is starved by design.

### Two bugs corrected from the Teensy source

- **PGA clip mask.** The Teensy masked `status & 0x30` as "PGA clip". Per the ADS1262
  datasheet those bits are EXTCLK (5) and REF_ALM (4); the PGA alarms are bits 3:1
  (`0x0E`). Its own separate EXTCLK diagnostic used `0x20`, which is what makes the
  layout unambiguous. Fixed, with named constants in `config.h`, and the reference alarm
  is now tracked separately. See "Reading the heartbeat" for what each alarm can and
  cannot mean with this reference and gain.
- **Countdown blink rate.** `leds.cpp` used `_blinkOn(1000, 500)` (1 Hz) under a comment
  saying 2 Hz. Now actually 2 Hz.

### Carried over deliberately

- The ADS1262 register setup keeps the hard-won `MODE2 = (GAIN << 4) | DR` field order,
  and MODE1 selects a sinc filter instead of the FIR power-on default. Getting MODE2
  backwards is what silently ran the Teensy at 50 SPS with the PGA bypassed. `setup()`
  now reads back all nine registers it writes and halts on any mismatch.
- The iterative boot tare zeroes whatever load is present. It stops once two passes agree
  within `TARE_STABLE_COUNTS` (2500 counts, about 0.05 N) and uses their mean. Before that,
  the ADC's system offset calibration (SYOCAL1, `systemOffsetCal()`) has already
  subtracted the bridge offset and preload in hardware. `recover()` restores that
  calibration after an ADC reset.
- `calibration.h` keeps a `saveCalibration()` that nothing currently calls — the same
  arrangement as the Teensy's `calibration.cpp`. It is the hook for a span calibration.

### Deviation from the project SPI limit

`CLAUDE.md` specifies SPI ≤ 2 MHz. **`ADS_SPI_BAUDRATE` is 4 MHz here.** It was raised
for 38400 SPS, where 2 MHz could not keep up: one 6-byte RDATA1 frame is 48 bits, 24 µs at
2 MHz against a 26 µs sample period. At today's 4800 SPS (208 µs period) 2 MHz would also
work. 4 MHz is kept because static fire 2's wiring ran clean at it. The ADS1262 datasheet
permits up to 8 MHz SCLK.

---

## Reading the heartbeat

```
[ARROW] state=0 sps=4818 drdyMiss=0 pgaClip=0 refAlm=0 ring=1/32 drop=0
        sd=3kB/s maxWr=812us adcRst=0 raw=-4213 heap=168432
```

- `sps` — **actual** achieved rate, not the configured one. The ADS1262 runs off its
  internal oscillator, so expect within about 2% of 4800 (static fire 2 ran 0.41% fast
  at its old 38400 setting). Far off that, the ADC is not running where MODE2 says it is.
- `ring` — current depth / capacity. Should sit near 0–2. Climbing means the card is
  falling behind.
- `drop` — frames lost because the ring filled. Should always be 0. If not, raise
  `BURST_RING_FRAMES` or lower `SD_SPI_FREQ_HZ` for reliability.
- `maxWr` — worst single SD write, in µs. This is the stall the ring had to absorb;
  compare against the ring's ~850 ms budget.
- `pgaClip` — samples with a PGA alarm. At gain 32 the load cell cannot trip it (its
  full output is 6.4% of the ADC range), so anything non-zero means an open or shorted
  load-cell signal wire. Should always be 0.
- `refAlm` — samples with the reference alarm (VREF below ~0.4 V). With the AVDD/AVSS
  reference a working stand always reads 0. Non-zero means the status byte is
  misaligned (bad framing) or the ADC's analog supply collapsed. It does **not** detect
  excitation sag or a broken excitation wire.

At boot the firmware reads back every ADS1262 register it wrote and prints
`[ADC] register check OK (9 registers)`. On any mismatch it halts with the red LED
blinking and the gates LOW, because the data would be invalid.

## Not yet done

- **Untested on hardware.** It compiles clean at `--warnings all` and the burst decoder
  is verified against synthesized frames, but nothing here has been run on a real board,
  a real card, or a real load cell.
- No wireless. The desktop app's packet protocol is not implemented on this target.
