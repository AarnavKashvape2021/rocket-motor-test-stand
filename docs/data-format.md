# Data formats and analysis

What the stand records, how to read it without the app, and how the app turns it into
motor numbers.

## Files on the SD card

| File | Written | Contents |
|---|---|---|
| `ARROW_nnnn.csv` | Whole session, from the start-up checks on | Decimated samples (100 SPS idle and counting down, 200 SPS after the burn) and state events |
| `BURST_nnnn.bin` | Each fire, 2 s before T-0 to 12 s after | Every sample at 4800 SPS, in binary frames |
| `BURST_nnnn.json` | When the burst closes | What the decoder needs: rate, gain, tare, scale, gate times, CRC |

- `ARROW_nnnn` numbers come from a session counter in the ESP32's flash, so they go up
  across power cycles.
- `BURST_nnnn` numbers continue from the highest one already on the card, so a new burn
  never overwrites an old one, even on a card moved between stands.
- The SD copy is the master. After each fire the stand sends the `.bin` and `.json` to the
  app, which checks them against the stand's CRC-32; the files on the card are never
  modified or deleted.

## Burst capture (`BURST_nnnn.bin`)

A sequence of fixed 4096-byte frames, all little-endian (`esp32_firmware/burst_format.h`):

| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0 | 4 | `magic` | `0x46525241` as a uint32 (`ARRF` in the file). Lets a decoder resync on a damaged file |
| 4 | 4 | `seq` | Frame counter, +1 per frame the ADC task produced. **A gap means frames were lost** |
| 8 | 4 | `t_us` | ESP32 `micros()` at the frame's first sample |
| 12 | 2 | `count` | Valid samples in this frame: 1020, except in the last frame |
| 14 | 2 | `flags` | See below |
| 16 | 4080 | `samples` | 1020 × int32: raw ADS1262 counts, untared |

| Flag | Bit | Set when | Data |
|---|---|---|---|
| PGA clip | `0x0001` | The ADC's PGA alarm fired on some sample. At gain 32 the cell cannot do that, so it means an open or shorted signal wire | Frame invalid |
| Gap before | `0x0002` | The previous frame was dropped because the buffer was full | Missing data before this frame |
| DRDY miss | `0x0004` | The ADC missed a conversion while this frame was filling | Check the rate |
| Reference alarm | `0x0008` | The ADS1262 saw its reference collapse: framing error, +5VA failure or an open reference trace | Frame invalid |

**Why this layout.** The ESP32 has too little RAM to hold a burn, so it streams to the card
while the motor burns. Frames of exactly 4096 bytes keep every SD write sector-aligned, and
storing one timestamp per frame instead of per sample halves the data. The ADS1262 runs
from its own oscillator at a steady rate, so the time of each sample is rebuilt from the
frame stamps and the measured rate (static fire 2's oscillator ran 0.41 % fast).

**Times.** Sample *k* of a frame is at `t_us + k / rate`, with `rate` measured from the
stamps over the whole file, not the nominal 4800. After a gap, re-anchor on the next
frame's stamp. `t_us` wraps at 2³² µs (71.6 minutes), so take differences modulo 2³².

## Sidecar (`BURST_nnnn.json`)

| Field | Meaning |
|---|---|
| `session`, `burst` | The session (CSV) and burst numbers |
| `capture_start_t_us` | `micros()` when the pre-trigger capture began |
| `bin_crc32` | CRC-32 (zlib) of the whole `.bin`, as sent to the app |
| `unix_time_s` | Wall-clock time, if the app set the stand's clock (0 otherwise) |
| `sample_rate_sps` | Nominal rate (4800). Use the measured rate for timing |
| `pga_gain` | 32 |
| `ads_interface` | The INTERFACE register value. **Its absence marks a capture made before the framing fix**: decode those with `--recover-misaligned` |
| `ads_inpmux`, `ads_refmux` | Input and reference multiplexer codes. On PCB rev A: `0x32` (AIN3+/AIN2−, inverted so thrust is positive) and `0x09` (external reference on AIN0/AIN1) |
| `vref_v` | Reference voltage (5.0) |
| `samples_per_frame`, `frame_bytes` | 1020 and 4096 |
| `tare_offset_counts` | Zero, in counts, from the stand's last tare |
| `scale_n_per_count` | Newtons per count in use at the time |
| `frames_written`, `samples_written` | Totals in the `.bin` |
| `first_frame_t_us` | `t_us` of the first frame |
| `fire_start_t_us` | Gate on (T-0), on the same clock as the frames |
| `gate_pulse_ms` | Pulse length the stand was set to |
| `fire_channels` | Igniters fired: bit 0 = J9, bit 1 = J10 |
| `pulse_cut_t_us` | When an abort cut the pulse short; 0 if it ran its full length |
| `write_errors` | SD write errors during the capture |

Older captures have fewer fields. Static fire 2's sidecar, for example, has no tare, no
gate times and no `ads_interface`.

## Session log (`ARROW_nnnn.csv`)

```
t_us,raw_counts,force_n,event
```

One row per decimated sample, with `event` empty, plus one row per event with only `t_us`
and `event` filled. Events: `READY` (start-up checks passed), `ARMED`, `COUNTDOWN_START`,
`WARNING` (T-5 s), `IGNITION` (stamped at the moment the gates turned on), `PULSE_CUT`,
`POSTBURN_START`, `POSTBURN_END`, `ABORTED`, `FAULT`, `TARE` and `SET_CALIB`.

The session log is for context around a test (the idle baseline, what happened when). Use
the burst for thrust: it has every sample.

## From counts to newtons

```
force_N = (raw_counts - tare_offset_counts) * scale_n_per_count
```

The theoretical scale for a bridge excited by the ADC's own reference (ratiometric) is:

```
scale = capacity_N / (sensitivity_V_per_V * gain * 2^31)
      = (300 kg * 9.80665) / (0.002 * 32 * 2^31)  =  2.1406e-5 N/count   (300 kg cell, 2 mV/V)
```

The reference voltage cancels, which is why the measurement does not drift with the 5 V
rail. A real cell differs from its nominal sensitivity by up to a few percent, so
calibrate it with known masses (see the
[firmware README](../esp32_firmware/README.md#calibrating-the-load-cell) or the app's
Calibration screen). The stand's cell came out at 2.1275e-5 N/count, 0.61 % below
theoretical.

Noise at 4800 SPS with the sinc4 filter is about 0.5 N rms per sample with this cell,
which the 1 ms smoothing below reduces further.

## Decoding without the app

```
python esp32_firmware/tools/decode_burst.py BURST_0012.bin               # writes BURST_0012.csv
python esp32_firmware/tools/decode_burst.py BURST_0012.bin -o thrust.csv
python esp32_firmware/tools/decode_burst.py BURST_0012.bin --t0-at-fire  # t = 0 at gate on
python esp32_firmware/tools/decode_burst.py BURST_0012.bin --tare-window 0.1 1.5 --scale 2.1275e-5
python esp32_firmware/tools/decode_burst.py BURST_0005.bin --recover-misaligned   # pre-fix captures
```

It reads the `.json` next to the `.bin` (falling back to `config.h` defaults), writes
`t_s,raw_counts,force_n`, and reports dropped frames, clipping and reference alarms on
stderr. It needs only the Python standard library.

Reading a frame yourself, in Python:

```python
import struct, numpy as np
buf = open("BURST_0012.bin", "rb").read()
for off in range(0, len(buf), 4096):
    magic, seq, t_us, count, flags = struct.unpack_from("<IIIHH", buf, off)
    samples = np.frombuffer(buf, "<i4", count=count, offset=off + 16)
```

## How the app analyses a burn

`desktop_app/core/analysis.py`, which `data/static_fire_2/reconstruct_burst_0005.py` also
follows:

1. **Smooth** with a 1 ms running median. A median, not a mean: it removes few-sample
   spikes such as igniter switching transients completely and leaves the burn's edges
   where they are.
2. **Find the burn.** Take the smoothed peak. The burn is the stretch around it where the
   smoothed force stays above **2 % of the peak**, bridging dips below 2 % that last less
   than **20 ms**. Both rules came from static fire 2: its gate-on spike, 4.3 s before
   ignition, must not open the window, and its thrust dipped to −10 N for 3.5 ms during
   tail-off before burning for another 77 ms.
3. **Total impulse:** trapezoidal integral of the unsmoothed force over the burn.
4. **Peak thrust:** maximum of the smoothed force, so a single noisy sample cannot set it.
5. **Average thrust:** mean force over the burn. **Burn time:** end minus start.
6. **Motor class:** the NAR/TRA letter for the total impulse (A up to 2.5 N·s, each letter
   doubling: J is 640 to 1280 N·s). The designation is the letter plus the average thrust,
   such as J637.

**The `.eng` export** (RASP format, for OpenRocket and RockSim) averages the force in
10 ms bins over the burn window, with t = 0 at burn start and a final zero point. The app
asks for the motor's diameter, length, propellant mass and loaded mass, because the
capture cannot know them and simulators refuse a header of zeros.

The Results screen also compares the noise in the 2 s before T-0 (radio on) with the noise
after T-0 (radio silent), to show whether the radio disturbs the measurement.

## Where the app saves tests

```
Documents/ARROW/
├── tests/
│   └── 2026-12-18_1532_BURST_0012/
│       ├── BURST_0012.bin       exactly as received, CRC-checked against the stand
│       ├── BURST_0012.json
│       ├── decoded.csv          t_s, raw_counts, force_n
│       └── J637_20261218.eng    when exported (named after the motor)
└── app.log                      the app's own log and any crash report
```

The test folder can be changed in Settings. **Open a saved test** in Results reloads any of
these folders without the stand.
