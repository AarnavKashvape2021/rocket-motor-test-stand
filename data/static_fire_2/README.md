# Static fire 2: J637

![Reconstructed thrust curve](BURST_0005_plot_reconstructed.png)

The second static fire of a home-made solid motor on the ARROW stand, on 2026-08-22. The
raw capture is here exactly as the stand wrote it to the SD card, together with the script
that recovers it, the thrust curve as a RASP `.eng` file, and a motor report.

The capture was written with a firmware bug that shifted every sample by one byte. The
script undoes that exactly (see [below](#how-the-capture-was-recovered)), and proves it.

## Results

| | Calibrated scale (used here) | Theoretical scale |
|---|---|---|
| Designation | **J637** | J641 |
| Total impulse | **700.2 N·s** | 704.6 N·s |
| Peak thrust (1 ms median) | **1375 N** | 1383 N |
| Average thrust | **637 N** | 641 N |
| Burn time (2 % of peak) | 1.100 s | 1.100 s |
| Action time (10 % of peak) | 0.918 s | 0.918 s |
| Rise, 10 % to 90 % of peak | 110 ms | 110 ms |
| Specific impulse | 106 s | 107 s |
| Ignition delay | 4.30 s after the gate turned on | |

**Which scale.** The capture's sidecar carries the theoretical scale for a 300 kg cell at
exactly 2.000 mV/V (2.1406e-5 N/count). The same cell was calibrated with weighed masses in
November 2026 and read 0.61 % lower (2.1275e-5 N/count, fit residual 1.9 g rms). The
measurement is ratiometric (the bridge excitation is the ADC's reference), so that
calibration applies to this capture too, and the committed outputs use it. Times and the
curve's shape do not depend on the scale.

Specific impulse uses the design propellant mass, 0.674 kg; the burnt propellant was not
weighed.

## The test

**Motor.** A 67 mm × 300 mm motor, 1.444 kg loaded, built to an OpenMotor design: two
BATES grains (59 mm diameter, 25 mm core, 83.5 mm long, 0.674 kg in all) of
potassium-nitrate sugar propellant (modelled with Nakka's KNSU data), and a nozzle with an
11.15 mm throat and 25 mm exit. These are the design values; the capture itself records
only thrust.

**Stand electronics.** This was before the [DAQ PCB](../../hardware/test_stand_esp32)
existed: an ESP32 DevKit and an ADS1262 on a hand-wired harness, with the 300 kg load
cell. The firmware of the time (August 2026, the first ESP32 port of the stand) was
button-triggered and ran the ADC very differently from today's:

| | Static fire 2 | Firmware today |
|---|---|---|
| Sample rate | 38,400 SPS (measured 38,557) | 4800 SPS |
| Digital filter | sinc5 (the only one at that rate) | sinc4 |
| Igniter pulse | 2 s | 5 s, cut by a hardware timer |
| Capture window | 7 s from the gate turning on | 2 s before T-0 to 12 s after |
| ADC framing | one byte off (the bug below) | fixed in `7c0cc35` |
| Trigger | push-button, both channels | ARM and FIRE over WiFi, channels with continuity |

## Files

| File | What it is |
|---|---|
| `BURST_0005.bin` | The raw capture from the SD card: 266 frames of 4096 bytes, 271,320 samples. Untouched |
| `BURST_0005.json` | Its sidecar: nominal rate, gain, reference, scale, frame count |
| `reconstruct_burst_0005.py` | Recovers the capture exactly and writes everything below. Needs Python 3.9+, numpy 2 and matplotlib |
| `BURST_0005.eng` | Thrust curve in RASP format (111 points, 10 ms bins) for OpenRocket, RockSim and other simulators |
| `BURST_0005_motor_report.md` | Every metric, the curve's features, and the test's events and data issues |
| `BURST_0005_plot_reconstructed.png` | Thrust curve, burn detail, and the igniter switching transients |
| `BURST_0005_reconstruction_steps.png` | Stored value → repeated top byte → rebuilt reading |
| `BURST_0005_refalm_vs_sign.png` | Why the original decode showed a reference alarm on most frames |

The script also writes `BURST_0005_exact.csv` (every sample: time, exact counts, tared
newtons). At 7.5 MB it is left out of the repository; run the script to get it.

The `.eng` header holds the motor's design dimensions and masses. Check them against your
own motor if you reuse the curve.

## Reproducing the numbers

```
pip install "numpy>=2" matplotlib
cd data/static_fire_2
python reconstruct_burst_0005.py --scale 2.1275e-5 --diameter-mm 67 --length-mm 300 \
    --prop-mass-kg 0.674275 --total-mass-kg 1.444303 --manufacturer AarnavKashyape
```

That regenerates every output in this folder, byte for byte apart from the PNGs. Leave out
`--scale` to get the theoretical-scale numbers. The script prints its two proofs as it
goes:

```
proof 1: rebuilt readings reproduce the stored REF_ALM flag on 266/266 frames and the PGA flag on 266/266
proof 2: PR #5 unwrap agrees on 271317/271320 samples; differs at sample(s) [641, 642, 77753]
```

The stand's own decoder recovers the same capture to CSV, without the plots and report.
Its counts and forces match the script's exactly, and its times agree to within 0.1 ms:

```
python esp32_firmware/tools/decode_burst.py data/static_fire_2/BURST_0005.bin \
    --recover-misaligned --scale 2.1275e-5 --tare-window 0.1 4.0 -o sf2.csv
```

The capture's sidecar has no tare (a logger bug of the time), so both re-zero on the median
of 0.1 to 4.0 s, after the gate transients and before thrust.

## How the capture was recovered

![Reconstruction steps](BURST_0005_reconstruction_steps.png)

The firmware wrote the ADS1262's INTERFACE register as `0x08`, which switches the status
byte **off**. After a read command the chip then sent four data bytes, but the firmware
still clocked six and decoded them as command, status and four data bytes:

```
on the wire       : [cmd echo] [ D1 ] [ D2 ] [ D3 ] [ D4 ] [ D1 again ]
firmware thought  : [cmd echo] [STAT] [ D1 ] [ D2 ] [ D3 ] [   D4    ]
```

So every stored sample was `D2 D3 D4 D1`: the reading rotated by one byte. It still looked
like a plausible number, which is why the bug survived to a live fire. The original decode
showed ±46 kN spikes and a "reference alarm" on 227 of 266 frames, because the byte taken
as status was really the top byte of the reading, whose bits are set whenever the reading
is negative.

**Why nothing was lost.** Clocking past the last data byte makes the ADS1262 repeat the
sequence from the start (datasheet SBAS661B, "the data-byte sequence is repeated by
continuing SCLK"). The sixth byte was therefore D1 again, so every sample holds all four
data bytes:

```
true = int8(stored & 0xFF) << 24  |  (stored >>> 8)
```

**The proofs.** The rebuilt readings reproduce the alarm flags the firmware stored with
each frame (they were bits of D1) on all 266 frames. An earlier recovery, which kept 24
bits and unwrapped by continuity, agrees everywhere except 3 samples, where the igniter
switching transients broke its assumption.

The firmware fix is commit `7c0cc35`. The full story, and the other bugs found the same
way, are in [`docs/lessons-learned.md`](../../docs/lessons-learned.md).

## What the data showed

Each finding changed the stand. The motor report lists them all with numbers.

| Finding | What changed |
|---|---|
| **Long ignition delay.** Thrust began 4.30 s after the gate turned on, 2.30 s after the 2 s pulse had ended. The motor lit after the igniter current stopped, and the 7 s capture had only 1.6 s to spare | The capture is now 12 s and starts 2 s before T-0. The pulse is 5 s. The safety guide treats any no-show as a hang-fire: keep clear for 60 s |
| **Igniter switching showed on the load cell:** +360 N at gate on and −407 N at gate off, each about 0.1 ms, exactly 2.00000 s apart (about 1.45 mV at the ADC) | The PCB returns pyro current to the battery on its own path, away from the bridge. A later bench test with no igniter current showed no step at either edge |
| **Noise:** 2.4 N rms per sample, 0.62 N rms at 1 ms | 4800 SPS with the sinc4 filter instead of 38,400 SPS (where only sinc5 exists). The bench now measures 0.49 N rms per sample |
| **No tare in the sidecar**, and no gate times | The sidecar now carries the tare, the scale, the gate-on time, the channels fired and the pulse-cut time |
| **Brief negative thrust in tail-off:** −10 N for 3.5 ms at 5.334 s, then back to 243 N | Kept in the burn: dips shorter than 20 ms are bridged, the same rule the app uses |
| No drift (−0.21 N across the burn), no dropped frames, no DRDY timeouts | Nothing |
