# ARROW — ESP32 firmware

Standalone motor test stand firmware for an **ESP32 DevKit v1** (ESP32-WROOM-32)
socketed on the **TEST STAND DAQ (ESP32) PCB rev A** (KiCad project
[`hardware/test_stand_esp32`](../hardware/test_stand_esp32)). One load cell, one SD card,
two pyro channels behind an arm key, operated over WiFi from the desktop app (the PCB has
no button).

- **ADC:** ADS1262, load cell on **AIN2 / AIN3** (read inverted, AIN3(+) / AIN2(−), so thrust is positive: `LOADCELL_INVERTED` in `config.h`), **PGA gain 32**,
  **4800 SPS through the sinc4 filter** (−3 dB at 1077 Hz), ratiometric to the **external
  reference on AIN0/AIN1** (the +5VA bridge excitation rail). Until 2026-11 it ran
  38400 SPS, which the chip can only do with sinc5: about 12× the noise (datasheet
  Table 1) for bandwidth a thrust curve doesn't use.
- **Also on the board, not sampled yet:** a strain bridge (AIN4/5), a 0.5–4.5 V pressure
  transducer (AIN6/7) and an NTC (AIN8/9). Their mux codes and gain/bypass settings are
  in `config.h`. Sampling them needs the ADC multiplexed away from the load cell, which
  is a separate change.
- **ESP32 ADC1 sense:** arm key / pyro bus voltage, battery voltage, igniter continuity
  per channel (`pyro_sense.h`).
- **Build:** Arduino IDE or `arduino-cli`, board **DOIT ESP32 DEVKIT V1**
  (`esp32:esp32:esp32doit-devkit-v1`), Arduino-ESP32 core 3.x.
- **Dependencies:** none beyond the ESP32 core. `SPI`, `FS`, `SD`, and `Preferences`
  all ship with it — nothing to install.

```
arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware
arduino-cli upload  --fqbn esp32:esp32:esp32doit-devkit-v1 -p COM<N> esp32_firmware
```

Current build: 29% of flash, 25 KB static RAM.

---

## Wiring (PCB rev A)

All pins live in `config.h` and nowhere else. They are taken from the schematic's
netlist (net names in brackets in `config.h`). The pre-PCB jumper-harness map is in git
history. The `tools/` sketches mirror these pins by hand.

### ADS1262 (U3) → ESP32 (VSPI), 47 Ω series on every line

| ADS1262 | Net | GPIO | Notes |
|---|---|---|---|
| SCLK | ADC_SCLK | 18 | |
| DOUT/DRDY | ADC_DOUT | 19 | MISO |
| DIN | ADC_DIN | 23 | MOSI |
| CS | ADC_CS | 5 | 10 kΩ pull-up (R26) |
| DRDY | ADC_DRDY | 4 | dedicated DRDY pin, polled |
| RESET/PWDN | ADC_RESET | 21 | 10 kΩ pull-up (R27) |
| START | ADC_START | 22 | 10 kΩ pull-down (R28) |

### ADS1262 analog inputs

| Input | Connected to | Use |
|---|---|---|
| AIN0 / AIN1 | +5VA / GND (net ties NT1, NT2), 100 nF across | **reference** (REFMUX 0x09) |
| AIN2 / AIN3 | J2 load cell SIG+ / SIG− | **sampled**, gain 32 (INPMUX 0x32: read inverted so thrust is positive; 0x23 with `LOADCELL_INVERTED` false) |
| AIN4 / AIN5 | J3 strain bridge SIG+ / SIG− | wired, not sampled |
| AIN6 / AIN7 | J4 pressure SIG / return | wired, not sampled (needs PGA bypass) |
| AIN8 / AIN9 | J5 NTC top / return (10 kΩ R36 to +5VA) | wired, not sampled (needs PGA bypass) |
| AINCOM | REFOUT (2.5 V) | needs `POWER.INTREF` on (static_assert'd) |

Every signal pair has a 10 kΩ + 2.2 nF differential + 220 pF common-mode RC filter. AVDD
is +5VA from a TPS7A4700 set to 5.0 V; DVDD is the DevKit's 3V3. The clock is the internal
oscillator.

### microSD module (J6) → ESP32 (HSPI), 22 Ω series

| SD | Net | GPIO | Notes |
|---|---|---|---|
| SCK | SD_SCK | 14 | |
| MISO | SD_MISO | 27 | 10 kΩ pull-up (R45). HSPI's native MISO (12) is a strap pin |
| MOSI | SD_MOSI | 13 | |
| CS | SD_CS | 15 | 10 kΩ pull-up (R44) |

J6 is a 6-pin header in Catalex order (GND VCC MISO MOSI SCK CS). JP1 picks the module's
supply (5 V or 3V3). The two SPI buses are deliberately separate. A microSD card can
stall for 100–250 ms during internal garbage collection; sharing a bus with the ADC would
turn every one of those stalls into lost samples.

### Ignition, sense and indicators

| Function | Net | GPIO | Notes |
|---|---|---|---|
| Igniter 1 gate (J9) | PY1_FIRE | 25 | HIGH = fire, 10 kΩ pull-down (R73) |
| Igniter 2 gate (J10) | PY2_FIRE | 26 | HIGH = fire, 10 kΩ pull-down (R77) |
| Arm key / pyro bus | ARM_SENSE | 34 | 100k/10k divider + 100 nF, bus after the 10 A fuse and key J8 |
| Battery | VBAT_SENSE | 35 | 100k/10k divider + 100 nF |
| Igniter 1 continuity | PY1_CONT | 36 (VP) | 100k/10k divider on the igniter's low side |
| Igniter 2 continuity | PY2_CONT | 39 (VN) | 100k/10k divider on the igniter's low side |
| LED red / green / blue | LED_R/G/B | 32 / 33 / 2 | low-side FETs from +5 V, HIGH = on. GPIO2 also lights the DevKit LED |
| Buzzer BZ1 | BUZZER | 12 | low-side FET from +5 V. `BUZZER_IS_ACTIVE` picks tone() or DC |
| — | — | 0, 16, 17 | not connected. **There is no push-button** |

The igniters are switched low-side by CSD16327Q3 NexFETs. Both share the pyro bus
(battery → 10 A fuse F2 → arm key J8 → J9.1/J10.1), with Schottky flyback diodes and a
13 V TVS.

### ⚠ Strapping pins and power — read before first power-up

**GPIO12 (buzzer) is MTDI.** It must be LOW when the ESP32 releases reset, or the chip
selects a 1.8 V flash supply and will not boot at all. R60 (100 kΩ) holds it LOW through
the buzzer FET's gate. Never fit a pull-*up* there.

**GPIO15 (SD CS) is MTDO** and **GPIO5 (ADS CS)** must be HIGH at boot; R44 and R26 pull
them up. **GPIO2 (blue LED)** must be LOW for download mode; R58 pulls it down.

**The pyro gates (GPIO25/26) are not strapping pins.** Unlike the old harness, where
gate 1 was on GPIO12, nothing about ignition depends on boot-time pin state except
R73/R77.

**USB alone does not power the ADC.** +5VA (ADS1262 AVDD), the LEDs and the buzzer all
come from the main battery (J1). On USB only, the ADC stays in reset, `verifyId` fails and
the stand halts (the red LED cannot light either). Connect the battery for every run.

---

## Operating it: the desktop app over WiFi

The stand hosts its own WiFi network and the desktop app runs everything from there
(design: `docs/superpowers/specs/2026-12-11-arrow-wireless-link-design.md`).

**Once, before the first build:** `python tools/make_secrets.py` writes `secrets.h` (WiFi
passphrase and the key derived from your control passphrase; gitignored). Without it the
stand builds with `secrets.example.h` and boots into **FAULT** (`SELFTEST_FAIL`), so it can
never be armed with the example key. In the app, Settings > Control key takes the same
control passphrase; the fingerprints must match.

**Each session:**

1. Power the stand: gates LOW, LED/buzzer self-test, then **WAIT_LINK** (blue blink every
   2 s). The ADC, tare and SD card are not touched yet.
2. Join the **ARROW-Stand** WiFi network on the laptop and connect in the app
   (192.168.4.1). Taking control starts the **start-up checks**: SD card, ADS1262 ID,
   offset cal, tare, register read-back, sample rate, arm key and igniters. Each appears in
   the app as it passes or fails. A failure leaves the stand in **FAULT** with the reason
   (most often: main battery not connected, so the ADC does not answer); fix it and press
   **Retry start-up checks**.
3. IDLE: the app shows thrust and every subsystem once a second.
4. **ARM** (app) then **HOLD TO FIRE** (1.5 s) starts the stand's 30 s countdown, red solid
   and buzzer for the last 5 s. ARM needs: you in control, checks passed, SD card ready,
   arm key ON, pyro bus at least 9.0 V, continuity on at least one igniter, no download
   running. The channels with continuity at FIRE are the ones fired.
5. At **T-0** the gates fire for 5.0 s (cut by a GPTimer interrupt) and the stand goes
   **radio-silent** until the burst file is closed (capture 2 s before T-0 to 12 s after,
   20 s cap). ABORT still works in that window.
6. The stand announces `BURST_nnnn.bin` + `.json`; the app downloads them, checks the
   CRC-32, saves them to Documents/ARROW/tests/ and opens Results.

**Aborts** (gates LOW at once): ABORT in the app, Esc or Space in the app, the arm key
OFF, a latched igniter losing continuity, the arm window running out, the app's link lost
for 1.5 s (armed or counting down), and **any byte on the USB serial port**. During FIRING
an abort cuts the pulse and the capture continues; losing the link does not cut a pulse
that is already timed by hardware.

**No app? Practise first:** `python tools/stand_sim.py` runs a simulated stand on the
laptop; the app's Settings has a button for it too.

**Continuity** is read from each igniter's low side as a ratio to the bus: ≥ 0.80 is
`GOOD`, < 0.40 is `OPEN`, and in between is `UNKNOWN`. It needs the key ON (no bus, no
measurement), and it cannot tell an intact igniter from a dead short.

**Bench checks before a live fire:** B1 to B13 with the igniter replaced by a dummy load,
step by step in `docs/superpowers/2026-12-12-bench-procedure.md`.

---

## What it writes to the card

`ARROW_nnnn.csv` is numbered from a session counter kept in the ESP32's internal flash, so
it increments across power cycles instead of colliding. `BURST_nnnn` files are numbered one
past the highest `BURST_nnnn.bin` already on the card (scanned at boot), so a new burn never
overwrites an old one, even on a card moved between stands. Burst numbers are therefore
independent of session numbers.

| File | Contents |
|---|---|
| `ARROW_nnnn.csv` | `t_us,raw_counts,force_n,event` — decimated samples and state events |
| `BURST_nnnn.bin` | the full-rate burn, as fixed 4096-byte binary frames |
| `BURST_nnnn.json` | capture metadata: rate, gain, mux/reference codes, tare offset, N/count scale, gate-on time, fired channels, pulse-cut time |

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
   Load the cell the way the motor will. The counts must rise with load: if they fall, flip `LOADCELL_INVERTED` in `config.h` (and the INPMUX write in `lc_test`), because a negative scale is refused.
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

**3. The ADC alone on core 1, everything else on core 0.**

| Core | Task | Prio | Role |
|---|---|---|---|
| 1 | `adcTask` | 21 | busy-polls DRDY, reads the ADS1262, packs frames |
| 0 | `stateTask` | 10 | StandCore, arm/continuity sense, ignition backup check, LEDs (2 ms tick) |
| 0 | comms | 8 | WebSocket frames in and out through queues; never touches StandCore |
| 0 | httpd | 6 | the WebSocket server |
| 0 | `initTask` | 4 | the start-up checks, once a client takes control |
| 0 | `sdTask` | 3 | drains the frame ring to the card; allowed to block |
| 0 | `diagTask` | 1 | 5 s serial heartbeat |

An 8-frame (32 KB) lock-free ring sits between `adcTask` and `sdTask` and absorbs about
1.5 s of SD stall at 4800 SPS; it was cut from 128 KB to leave heap for WiFi.
`stateTask` sits deliberately **above** comms, httpd and `sdTask` (a `static_assert`
holds the order): a card stall or a stuck socket must never delay the fire pulse or an
abort. The whole layout is described in
[`docs/architecture.md`](../docs/architecture.md#tasks-and-cores).

### Safety changes worth knowing about

- **The fire pulse cutoff is hardware-timed.** The Teensy ended the pulse from a
  `millis()` check in `loop()`. Here the authoritative cutoff is a one-shot GPTimer alarm
  whose interrupt handler (in IRAM) writes the gates LOW straight to the GPIO register,
  preempting every task, because the core it shares with WiFi and SD writes can stall a
  task for a quarter second — which would have silently extended a live ignition pulse.
  `ignition.update()` still polls as a backup, but it is never the only cutoff: with no
  timer the stand boots into FAULT (`CUTOFF_TIMER`) and can never fire.
- **`ADC_TASK_PRIO` stays below 22.** The `esp_timer` service task is priority 22. When
  the ADC task shared its core and ran at 24 it starved `esp_timer` outright (and the
  cutoff was an `esp_timer` then). The ADC task now runs alone on core 1, and a
  `static_assert` keeps the limit in case it ever moves back.
- **Task watchdog:** `adcTask`, `stateTask` and `commsTask` must feed it every 8 s or the
  chip resets into its safe boot state. `sdTask` is deliberately not watched (a wedged card
  costs data, not a reset). The comms task's waits are all bounded for this: WebSocket
  sends give up after `WS_SEND_TIMEOUT_S` (1 s, against the IDF's 5 s) and it feeds the
  watchdog after each one. A client whose send fails is disconnected on the spot, so one
  laptop that stops reading cannot slow the link for the others (it reconnects like any
  dropped client).
- **Idle-task watchdog monitoring is disabled** (`idle_core_mask = 0`), because core 1's
  idle task is starved by design (the ADC task busy-polls there).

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

Every 5 s on the USB serial port (115200 baud):

```
[ARROW] state=0 quiet=0 ctrl=1 sps=4818 drdyMiss+=0 ring=1 drop=0 raw=-4213 key=ON bus=12.31V bat=12.40V J9=GOOD J10=OPEN rssi=-48 heap=112432 big=31732 min=98420 txDrop=0 stalled=0
```

- `state` — 0 IDLE, 1 ARMED, 2 COUNTDOWN, 3 FIRING, 4 POSTBURN, 5 WAIT_LINK, 6 INIT,
  7 WARNING, 255 FAULT. `quiet=1` inside the radio-silent window; `ctrl` is the client
  holding control (0 = nobody).
- `sps` — **actual** achieved rate over the last 5 s, not the configured one (0 until the
  start-up checks have run). The ADS1262 runs off its internal oscillator, so expect within
  about 2% of 4800 (static fire 2 ran 0.41% fast at its old 38400 setting). Far off that,
  the ADC is not running where MODE2 says it is. `drdyMiss+` is new DRDY timeouts since the
  last line; it should stay 0.
- `ring` — frames waiting for the card (of 8). Should sit near 0–2. Climbing means the
  card is falling behind.
- `drop` — frames lost because the ring filled, since boot. Should always be 0. The ring
  absorbs about 1.5 s of card stall at 4800 SPS (worst seen on the bench: ~250 ms).
- `key` / `bus` / `bat` — arm key state, pyro bus and battery voltage (ESP32 ADC,
  about ±3%). The ADC cannot read below about 0.14 V at the pin, so a dead bus or an
  unplugged battery shows about 1.56 V (the floor times the 11:1 divider), not 0.00 V.
- `J9` / `J10` — continuity per igniter channel (`UNKNOWN` while the key is OFF).
- `rssi` — the strongest connected client's signal.
- `heap` / `big` / `min` — free heap, the largest single free block, and the lowest free
  heap since boot, in bytes. `big` is the one that matters: WiFi, lwIP and any new task
  need contiguous blocks. The first wireless bench run (2026-12-12) failed start-up with
  44 KB free but `big` at 1.6 KB, which is why the SD mount and the ADC task now take their
  memory at boot and the ring is 8 frames. If `big` falls below about 8 KB, or `min` below
  about 30 KB, the link is in danger: report it.
- `txDrop` — frames to the app dropped because the outgoing queue was full, since boot.
- `stalled` — clients disconnected because a send to them failed or timed out (they had
  stopped reading: asleep, out of range, or frozen), since boot.

PGA and reference alarms, ADC resets and the worst SD stall are reported in STATUS (the
app's Load cell ADC and SD card cards) rather than on this line. A PGA alarm at gain 32
means an open or shorted load-cell signal wire (the cell's full output is 6.4% of the ADC
range). A reference alarm means the status byte is misaligned (bad framing), +5VA collapsed,
or the REF_P/REF_N traces are open; it does **not** detect excitation sag or a broken
excitation wire at the cell.

During the start-up checks the firmware reads back every ADS1262 register it wrote and
prints `[ADC] register check OK (9 registers)`. On any mismatch that check fails and the
stand goes to FAULT (red 4 Hz, gates LOW), because the data would be invalid; the app shows
the failed step. Only a failure before the network exists (the frame ring or the queues
cannot be allocated) still halts with the red LED blinking.

## Bring-up and bench sign-off on PCB rev A

The signal chain and timing were bench-qualified on the jumper harness with the wired
firmware. The PCB moves every pin, the reference, the mux and the trigger, and the wireless
firmware changes how the stand is driven, so the whole sign-off is repeated on the board
before a fire: **`docs/superpowers/2026-12-12-bench-procedure.md`**, checks B1 to B13 plus
the PCB checks P1 to P5, with a dummy load and no igniter. `tools/bench.py` does the
measurements the app cannot.

## Not yet done

- **Not yet signed off on PCB rev A.** The wireless firmware boots, runs its start-up
  checks and streams on the board (December 2026), and the stand logic (StandCore) is
  host-tested against the simulator scenario by scenario and by Monte Carlo fault
  injection. The formal bench procedure above (B1 to B13, P1 to P5) has not been run yet.
- The strain, pressure and NTC inputs are wired but not sampled.
