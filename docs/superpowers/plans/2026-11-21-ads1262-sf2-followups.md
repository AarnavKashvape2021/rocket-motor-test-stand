# ADS1262 + Static Fire 2 Follow-ups Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Fix every defect found in the 2026-11-21 ADS1262 review and the static fire 2 (SF2) forensics, so the next static fire produces trustworthy, calibrated, correctly timed thrust data on the first try.

**Architecture:** All software work lands on the open PR #5 branch `fix/ads1262-interface-framing`, so one bench session verifies everything before one merge to `main`. Decoder and desktop-analysis changes are TDD with pytest. Firmware changes are verified by `arduino-cli compile` plus the Task 8 bench checklist (no host harness exists for SPI/SD code). Hardware changes (Task 9) and repo docs (Task 10) are gated on the user's decision.

**Tech Stack:** ESP32 Arduino core 3.3.x (`esp32:esp32:esp32doit-devkit-v1`), C++17; Python 3.11+ stdlib for `decode_burst.py`; numpy + scipy for `desktop_app/core/analysis.py`; pytest.

**Spec:** the Findings section below. Evidence: `C:\Users\aarna\Desktop\Projects\Rocket\Static Fire 2 data\reconstruct_burst_0005.py` and its plots. Datasheet: SBAS661B, local copy at `C:\Users\aarna\Desktop\Projects\Rocket\code\libraries\ProtoCentral_ADS1262_32-bit_precision_ADC_Library\extras\ads1262_datasheet.pdf` (section numbers below refer to it).

## Findings (the spec)

- **F1.** `INTERFACE` is written `0x08` (TIMEOUT on, STATUS off). The read path decodes `[cmd][STATUS][D1..D4]`, so every sample is shifted one byte. PR #5 changes it to `0x04`. Status: unmerged, not yet tested on the bench.
- **F2.** SF2 is exactly recoverable. Continued SCLK repeats the data bytes (datasheet 9.4.7, "Read Conversion Data"), so each stored sample is `D2 D3 D4 D1`. Then `true = int8(low byte) << 24 | (stored >>> 8)`. PR #5's unwrap gets 3 of 271,320 SF2 samples wrong, because the igniter transients exceed its 2^23-count step limit.
- **F3.** `decode_burst.py` assumes the nominal 38,400 SPS. The ADC actually ran at 38,557 SPS, so CSV timestamps go backwards at all 265 frame boundaries (up to 88 us).
- **F4.** Old sidecars all have `tare_offset_counts: 0`, so a re-tare window is needed. The decoder also has no way to apply a real calibration to old captures.
- **F5.** `analysis.detect_burn_window` uses the first and last sample above 2% of the raw peak. On SF2 the +362 N gate-on spike makes it report a 5.41 s burn and a 131 N average. The truth is 1.02 s and 685 N.
- **F6.** `POWER` is never written. Its RESET flag stays 1, so STATUS bit 0 is always 1. INTREF is on by default, but `config.h:330-332` says it is off.
- **F7.** `IDACMUX` is written `0xFF`. Code 1111 is reserved; "no connection" is 1011 (reset `0xBB`).
- **F8.** Only INTERFACE, MODE1 and MODE2 are read back at boot, and a mismatch only prints. SF2 fired with garbage framing.
- **F9.** `SDLogger::begin()` copies `cal` (`sd_logger.cpp:21`) before `bootTare()` runs (`.ino:395` vs `:420`). As a result, the sidecar and the CSV `force_n` column are untared.
- **F10.** REF_ALM trips when VREF < 0.4 V (9.3.8.4). With `REFMUX = 0x24` (AVDD/AVSS) it can never trip while the chip works (AVDD minimum is 4.75 V). The docs claim it catches excitation sag or a lost wire (`burst_format.h:44-48`, `README.md:225`, `decode_burst.py:256`). At gain 32 the cell uses 6.4% of the range, so PGA alarms mean an input wiring fault, not overload.
- **F11.** Datasheet 9.3.8.3 discourages the AVDD reference for precision work. It recommends driving the reference inputs from the bridge excitation (hardware choice).
- **F12.** SF2 gate switching couples into the bridge: +362 N at gate-on and -409 N at gate-off, about 1.45 mV at the ADC input.
- **F13.** SF2 thrust began 4.30 s after gate-on. The 7 s capture window left only 1.7 s of margin, and "no thrust" at +2 s was not a dud.
- **F14.** N/count is theoretical (300 kg cell, 2.000 mV/V). There is no calibration path in the main firmware (`saveCalibration()` is never called).
- **F15.** `CLAUDE.md` describes the Pico build, and the untracked `CODEBASE_INDEX.md` describes the Teensy.

## Global Constraints

- MOSFET gates default LOW, and `forceSafe()` is called on every fault path. Do not weaken state gating. A boot failure halts with the gates LOW via `haltWithRedBlink()`.
- Any change touching ignition, the state machine or the watchdog includes a rationale and a validation note in its commit message (`SAFETY_GUIDE.md` change control).
- Pin numbers live only in `esp32_firmware/config.h`.
- Units end to end: force in N, time in s, raw ADC in counts.
- Firmware must compile: `arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware`, plus the same for `esp32_firmware/tools/lc_test` and `esp32_firmware/tools/throughput_test`.
- `decode_burst.py` stays standard-library only (it runs on any laptop next to an SD card).
- Python tests run from the repo root: `python -m pytest tests -q`. The fix branch has no `conftest.py`, so new test files insert their own path the way `tests/test_decode_burst.py` does.
- Do not edit `CLAUDE.md` or `.gitignore` without the user's explicit OK.
- Commit messages end with the session's attribution lines.

## Review Focus

1. **A dropped frame (seq gap).** Timestamps after the gap must start at that frame's own `t_us`, and the measured rate must ignore the gap. Pinned by `test_rate_ignores_dropped_frame` (Task 2).
2. **`micros()` wraps mid-capture (every 71.6 min of uptime).** Rate and time stay monotonic and correct. Pinned by `test_time_survives_micros_wrap` (Task 2).
3. **Power lost before the sidecar was written.** `--recover-misaligned` must still work on a bare `.bin`. Pinned by `test_recovery_without_sidecar` (Task 1).
4. **An igniter spike a few ms before the thrust rise.** The burn start must stay at the real rise. Pinned by `test_spike_just_before_onset` (Task 3).
5. **A register write that silently doesn't take** (marginal SPI wiring). The stand must refuse to run, not fire with bad framing. Pinned by the Task 8 bench step that pulls DIN.

---

## Setup

- [ ] **S1: Worktree on the PR #5 branch.** `git worktree add ../arrow-pr5 fix/ads1262-interface-framing`, then work in `../arrow-pr5`. This plan file lives untracked in the main checkout; read it from there.
- [ ] **S2: Baseline.** Run `python -m pytest tests -q` and expect `5 passed` (decode_burst 4 plus pkt_data_v2 1). Run the three `arduino-cli compile` commands and expect all three to succeed. Record any unrelated failure in the PR before changing anything.
- [ ] **S3: Reference capture.** Copy `BURST_0005.bin`, `BURST_0005.json` and `BURST_0005_exact.csv` from `Static Fire 2 data` into a scratch folder outside the repo. Tasks 1 and 2 check against them. Never commit them (1 MB and 7 MB).

### Task 1: Exact recovery of misaligned captures

Covers F2 and the decoder half of F10.

**Files:**
- Modify: `esp32_firmware/tools/decode_burst.py`: the module docstring's recovery paragraph, `residue24`/`Unwrapper` (~lines 76-104), the recovery branch of `decode()` (~147-150), and the PGA/REF messages (~250-258)
- Test: `tests/test_decode_burst.py`

**Interfaces:**
- Produces: `reconstruct_misaligned(stored: int) -> int`, the exact signed count from one misaligned stored int32. `residue24()` stays, used only for the sidecar tare offset (an average of misaligned reads, whose low byte is not D1). `Unwrapper` is deleted. `decode()` keeps its signature.

- [ ] **Step 1: Make the fixture match the hardware.** In `_write_capture`, store `_misaligned(v, trailing=(v >> 24) & 0xFF)`, since the trailing byte is D1 repeated. Set each frame header's flags the way the buggy firmware did: `0x0008` if any sample's `(v >> 24) & 0x10`, and `0x0001` if any sample's `(v >> 24) & 0x0E`. Add a `corrupt_flags_frame: int | None = None` parameter that XORs `0x0008` into that frame's flags.
- [ ] **Step 2: Write the failing tests**

```python
def test_recovers_step_larger_than_half_wrap(tmp_path):
    base = -1_090_000
    sig = [base] * 50 + [base + 19_000_000] + [base] * 50   # one-sample +407 N spike, > 2^23
    out = tmp_path / 'out.csv'
    assert db.decode(_write_capture(tmp_path, sig), out, raw_only=True, recover_misaligned=True) == 0
    assert [int(r['raw_counts']) for r in _read_rows(out)] == sig

def test_recovery_without_sidecar(tmp_path):
    sig = _true_signal()
    bin_path = _write_capture(tmp_path, sig)
    bin_path.with_suffix('.json').unlink()
    out = tmp_path / 'out.csv'
    assert db.decode(bin_path, out, raw_only=True, recover_misaligned=True) == 0
    assert [int(r['raw_counts']) for r in _read_rows(out)] == sig

def test_flag_self_check_passes(tmp_path, capsys):
    db.decode(_write_capture(tmp_path, _true_signal()), tmp_path / 'o.csv', raw_only=True, recover_misaligned=True)
    assert 'status flags match on 6/6 frames' in capsys.readouterr().err

def test_flag_self_check_reports_disagreement(tmp_path, capsys):
    bin_path = _write_capture(tmp_path, _true_signal(), corrupt_flags_frame=2)
    db.decode(bin_path, tmp_path / 'o.csv', raw_only=True, recover_misaligned=True)
    assert '!! status flags disagree on 1 frame' in capsys.readouterr().err
```

- [ ] **Step 3: Run them.** `python -m pytest tests/test_decode_burst.py -v`. Expected: the step test fails (the unwrap picks the wrong wrap), the two self-check tests fail (no such message), and the existing tests pass.
- [ ] **Step 4: Implement.** `reconstruct_misaligned` is `(int8(u & 0xFF) << 24) | (u >> 8)` with `u = stored & 0xFFFFFFFF`. In the recovery branch, compare each frame's stored `flags & 0x0009` with the value predicted from its recovered samples' D1, and print `  status flags match on {ok}/{n} frames (recovery self-check)`. If any frame disagrees, also print `  !! status flags disagree on {k} frame(s), first seq {s}: check the curve there`. Delete the "unwrapping continued across lost frames" warning, because the recovery is now per-sample. Rewrite the docstring paragraph: the trailing byte is D1 repeated (datasheet 9.4.7, "Read Conversion Data"), and neither old assumption is needed. Change the post-fix messages to say that a REF_ALM frame means misaligned framing or a collapsed analog supply (it cannot be excitation sag with the AVDD/AVSS reference), and that a PGA frame means an input near a rail, i.e. an open or shorted signal wire (the cell cannot overload the PGA at gain 32).
- [ ] **Step 5: Run.** `python -m pytest tests -q`. Expected: all pass.
- [ ] **Step 6: SF2 acceptance.** Run `python esp32_firmware/tools/decode_burst.py <scratch>/BURST_0005.bin --recover-misaligned --raw-only -o <scratch>/t1.csv`. Expected stderr: `status flags match on 266/266 frames`. Then run `python -c "import csv,sys; c=lambda p:[r[1] for r in csv.reader(open(p))][1:]; print(c(sys.argv[1])==c(sys.argv[2]), len(c(sys.argv[1])))" <scratch>/t1.csv <scratch>/BURST_0005_exact.csv` and expect `True 271320`.
- [ ] **Step 7: Commit.** `git add esp32_firmware/tools/decode_burst.py tests/test_decode_burst.py`, then `git commit -m "fix(decode_burst): exact recovery from the repeated D1 byte; flag self-check"`. The body gives the SF2 numbers: 266/266, and the 3 samples the unwrap got wrong.

### Task 2: Measured time base, tare window and scale override in the decoder

Covers F3 and F4.

**Files:**
- Modify: `esp32_firmware/tools/decode_burst.py`: restructure `decode()` into read, then derive, then write; add CLI flags in `main()`
- Test: `tests/test_decode_burst.py`

**Interfaces:**
- Consumes: `reconstruct_misaligned` (Task 1).
- Produces: `measured_rate(frames: list[tuple[int, int, int]], fallback: float) -> float`, where each tuple is `(seq, t_us, count)`. `decode(bin_path, out_path, raw_only, recover_misaligned=False, tare_window: tuple[float, float] | None = None, scale: float | None = None) -> int`. CLI flags: `--tare-window START END` (seconds) and `--scale N_PER_COUNT`.

- [ ] **Step 1: Write the failing tests.** Make `_write_capture` stamp frame i with `t_us = 1_000_000 + i * t_step_us`, where `t_step_us: int = 26454` is a new parameter (SF2's measured frame spacing).

```python
def test_timestamps_monotonic_with_fast_adc(tmp_path):       # SF2: 1020 samples per 26454 us
    out = tmp_path / 'o.csv'
    db.decode(_write_capture(tmp_path, _true_signal()), out, raw_only=True, recover_misaligned=True)
    t = [float(r['t_s']) for r in _read_rows(out)]
    assert all(b > a for a, b in zip(t, t[1:]))
    assert abs((len(t) - 1) / (t[-1] - t[0]) - 38557) < 5

def test_rate_ignores_dropped_frame(tmp_path):
    frames = [(0, 0, 1020), (1, 26454, 1020), (3, 79362, 1020), (4, 105816, 1020)]
    assert abs(db.measured_rate(frames, 38400.0) - 1020 / 0.026454) < 1

def test_time_survives_micros_wrap(tmp_path):
    frames = [(0, 0xFFFFFFFF - 10_000, 1020), (1, (0xFFFFFFFF - 10_000 + 26454) & 0xFFFFFFFF, 1020)]
    assert abs(db.measured_rate(frames, 38400.0) - 1020 / 0.026454) < 1

def test_measured_rate_falls_back_with_one_frame():
    assert db.measured_rate([(0, 5, 1020)], 38400.0) == 38400.0

def test_tare_window_uses_median(tmp_path):
    out = tmp_path / 'o.csv'
    db.decode(_write_capture(tmp_path, _true_signal()), out, raw_only=False,
              recover_misaligned=True, tare_window=(0.0, 0.03))
    assert abs(float(_read_rows(out)[0]['force_n'])) < 0.01

def test_scale_override(tmp_path):
    out = tmp_path / 'o.csv'
    db.decode(_write_capture(tmp_path, _true_signal()), out, raw_only=False,
              recover_misaligned=True, scale=2 * SCALE)
    assert abs(max(float(r['force_n']) for r in _read_rows(out)) - 2 * 28_000_000 * SCALE) < 0.02
```

- [ ] **Step 2: Run them.** `python -m pytest tests/test_decode_burst.py -v`. Expected: the new tests fail (`measured_rate` and the keyword arguments don't exist yet).
- [ ] **Step 3: Implement.** `measured_rate` sums `count` over consecutive-seq pairs and divides by the summed `(t_us_next - t_us) & 0xFFFFFFFF`. It returns `fallback` when there is no such pair. Anchor timestamps once per contiguous run of frames: a run's first frame sets `t0`, and sample k of the run is at `t0 + k / rate`. A seq gap starts a new run at that frame's own `t_us`. This is monotonic by construction, unlike per-frame anchoring with `t_us` jitter. Print `  sample rate {measured:.1f} SPS measured (sidecar {nominal})`. `tare_window` sets the offset to the median recovered raw count in `[START, END)` seconds, and is reported on stderr. `scale` replaces the sidecar's N/count. Both apply to post-fix captures too.
- [ ] **Step 4: Run.** `python -m pytest tests -q`. Expected: all pass.
- [ ] **Step 5: SF2 acceptance.** Run `python esp32_firmware/tools/decode_burst.py <scratch>/BURST_0005.bin --recover-misaligned --tare-window 0.1 4.0 -o <scratch>/t2.csv`. Expected stderr includes `sample rate 38557.1 SPS measured`. The force peak (max of `force_n`) should be within 1 N of 1400 N; the 1 ms-average peak of 1384 N is analysis.py's job (Task 3).
- [ ] **Step 6: Commit.** `git commit -m "fix(decode_burst): measured sample rate, monotonic time, --tare-window, --scale"`

### Task 3: Glitch-proof burn detection in the desktop analysis

Covers F5. The spec's future Captures screen reuses this module.

**Files:**
- Modify: `desktop_app/core/analysis.py`: `detect_burn_window`, `peak_thrust`, `total_impulse`
- Create: `tests/test_analysis.py`

**Interfaces:**
- Produces: `smoothed_force(timestamps_s: np.ndarray, force_n: np.ndarray, window_s: float = 0.001) -> np.ndarray`, a running median whose window is an odd number of samples spanning `window_s` (minimum 1). The public signatures of `detect_burn_window`, `peak_thrust`, `total_impulse` and `run_full_analysis` are unchanged.

- [ ] **Step 1: Write the failing tests** in `tests/test_analysis.py`, starting with `sys.path.insert(0, 'desktop_app')`. Use a synthetic SF2-like fixture at 38,557 Hz over 7 s: a flat 700 N burn from 4.31 to 5.33 s, gate spikes `[221, 362, 73]` at 0.0166 s and `[-164, -409, -115]` at 2.0166 s, and `rng.normal(0, 2.5)` noise with seed 0.

```python
def test_gate_spikes_do_not_open_the_burn_window():
    t, f = _sf2_like()
    r = analysis.run_full_analysis(t, f)
    assert abs(t[r['burn_start_idx']] - 4.31) < 0.002
    assert abs(r['burn_time_s'] - 1.02) < 0.004
    assert abs(r['average_thrust_n'] - 700) < 5
    assert abs(r['total_impulse_ns'] - 714) < 5

def test_spike_just_before_onset():
    t, f = _sf2_like()
    k = int(4.305 * RATE); f[k:k + 3] += 400                # 5 ms before the rise
    assert abs(t[analysis.run_full_analysis(t, f)['burn_start_idx']] - 4.31) < 0.002

def test_single_sample_spike_inside_burn_does_not_set_peak():
    t, f = _sf2_like()
    f[int(4.8 * RATE)] += 600
    assert abs(analysis.run_full_analysis(t, f)['peak_thrust_n'] - 700) < 15

def test_low_rate_data_still_works():                       # 100 Hz: window degenerates to 1 sample
    t = np.arange(700) / 100.0
    f = np.where((t >= 4.3) & (t < 5.3), 500.0, 0.0)
    assert abs(analysis.run_full_analysis(t, f)['burn_time_s'] - 0.99) < 0.011
```

- [ ] **Step 2: Run them.** `python -m pytest tests/test_analysis.py -v`. Expected: the first three fail (burn start at 0.0166 s; peak about 1300 N). The low-rate test passes.
- [ ] **Step 3: Implement.** `smoothed_force` uses `scipy.ndimage.median_filter(force_n, size=n, mode='nearest')` with `n` derived from `np.median(np.diff(timestamps_s))`. `detect_burn_window` smooths, takes the smoothed peak, and walks outward from it to the last and first samples at or below `threshold_pct * peak`. That way a spike that isn't touching the burn can never join it. It returns `(0, 0)` if the peak is at or below 0. `peak_thrust` reports the smoothed peak inside the window, since single samples carry about ±8 N of noise at 38 kSPS. `total_impulse` integrates the raw force, using `getattr(np, 'trapezoid', None) or np.trapz` (requirements allow numpy 1.26, which lacks `trapezoid`).
- [ ] **Step 4: Run.** `python -m pytest tests -q`. Expected: all pass.
- [ ] **Step 5: Commit.** `git commit -m "fix(analysis): burn window is the contiguous region around a median-filtered peak"`

### Task 4: ADS1262 register hygiene, boot read-back gate, honest alarm docs

Covers F6, F7, F8 and the firmware half of F10. Safety-adjacent: it adds a boot halt path.

**Files:**
- Modify: `esp32_firmware/config.h`: add `ADS_POWER_VALUE = 0x01` and `IDACMUX_NO_CONNECTION = 0xBB` next to the INTERFACE block. Rewrite the comments at ~294-298 (STATUS_REF_ALM, STATUS_RESET) and ~330-332 (INTREF is on by default; POWER is now written).
- Modify: `esp32_firmware/ads1262.h` / `ads1262.cpp`: `configure()` (~81-110)
- Modify: `esp32_firmware/esp32_firmware.ino`: replace the read-back block (~423-440)
- Modify: `esp32_firmware/tools/lc_test/lc_test.ino:129`: IDACMUX `0xBB`
- Modify: `esp32_firmware/burst_format.h:44-48`, `esp32_firmware/README.md:225` (and the `pgaClip` line next to it)

**Interfaces:**
- Produces: `uint8_t ADS1262::verifyRegisters()`. It reads back every register `configure()` writes, prints `[ADC] !! <NAME>=0x%02X expect 0x%02X` for each mismatch, and returns the mismatch count. `configure()` and `verifyRegisters()` iterate one shared `static const` table of `{reg, value, name}` in `ads1262.cpp`, in this order: POWER `0x01`, INTERFACE `0x04`, MODE0 `0x00`, MODE1 `0x00`, MODE2 `(GAIN_32 << 4) | DR_38400` = `0x5F`, INPMUX `0x01`, REFMUX `LOADCELL_REFMUX`, IDACMUX `0xBB`, IDACMAG `0x00`. POWER is written first so the RESET flag is cleared before anything else.

- [ ] **Step 1: Implement the table, `configure()` and `verifyRegisters()`.** Writing `0x01` to POWER clears RESET (write 0 to clear, datasheet POWER register) and keeps INTREF at its default. The point is that STATUS bit 0 now means a reset happened since boot, not always 1.
- [ ] **Step 2: Gate boot on it.** In `setup()`, after `cal.offset = bootTare();`, run `if (adc.verifyRegisters() != 0) haltWithRedBlink("ADS1262 register read-back mismatch: sample data would be invalid");`. Otherwise print `[ADC] register check OK (9 registers)`. Delete the old INTERFACE/MODE1/MODE2 print block. Rationale for the commit: the halt happens before the state machine exists, so the gates stay LOW and the button stays inert. SF2 showed that firing with bad framing wastes a motor.
- [ ] **Step 3: Honest alarm text.** REF_ALM (VREF < 0.4 V, 9.3.8.4): with REFMUX `0x24`, a healthy stand always reads 0. A non-zero count means the status byte is misaligned or the analog supply collapsed. It does not detect excitation sag or a broken excitation wire. PGA alarms: an input is within 0.2 V of a rail, i.e. an open or shorted signal wire. At gain 32 the cell's full output is only 6.4% of the range, so these are not overload indicators. Put the same meaning in `burst_format.h`, `config.h` and `README.md`.
- [ ] **Step 4: Compile.** Run the three `arduino-cli compile` commands. Expected: all succeed. Then `git grep -n "0xFF" esp32_firmware | grep -i idac` should return nothing.
- [ ] **Step 5: Commit.** `git commit -m "fix(esp32_firmware): write POWER/IDACMUX correctly, halt on register read-back mismatch"`. The message body includes the rationale and "validation: compile OK; bench in Task 8".

### Task 5: Give the SD logger the boot tare

Covers F9.

**Files:**
- Modify: `esp32_firmware/sd_logger.h` (public API) and `sd_logger.cpp`
- Modify: `esp32_firmware/esp32_firmware.ino`, right after `cal.offset = bootTare();`

**Interfaces:**
- Produces: `void SDLogger::setCalibration(const Calibration& cal)`, which replaces `_cal`. It is called only from `setup()` before the tasks are created; say so in the header comment, since it has no locking. The protocol-v3 TARE/SET_CALIB commands will need it later, once they pause logging.

- [ ] **Step 1: Implement and call it.** `logger.setCalibration(cal);` goes immediately after the tare and before `verifyRegisters()` (Task 4), so even a halted boot has logged nothing wrong.
- [ ] **Step 2: Compile.** Main sketch only. Expected: success.
- [ ] **Step 3: Commit.** `git commit -m "fix(sd_logger): record the boot tare in the CSV force column and the BURST sidecar"`. Validation in Task 8: the sidecar's `tare_offset_counts` equals the boot log's `zero offset`.

### Task 6: 12 s capture window and hang-fire procedure

Covers F13. Safety-adjacent: STATE_FIRING lasts longer. The 2 s gate pulse and its esp_timer cutoff are unchanged.

**Files:**
- Modify: `esp32_firmware/config.h:157-159`
- Modify: `SAFETY_GUIDE.md`, the "After the test" list (~46-48)

- [ ] **Step 1: Change the window.** Set `FIRE_CAPTURE_DURATION_S = 12`, with a comment citing SF2: thrust began 4.30 s after gate-on and ended at 5.32 s, so 7 s left only 1.7 s of margin. 12 s gives a ~0.23 MB burst file at 4,800 SPS (Task 4b; it would have been 1.85 MB at 38,400). The ring size and SD rate are unaffected, because the rate is unchanged. Check that `g_fireEndUs = t0 + 12'000'000` still fits `uint32_t` (it does), and that nothing else assumes 7 s: `git grep -n "7 s\|7s\|FIRE_CAPTURE"`.
- [ ] **Step 2: Hang-fire step in `SAFETY_GUIDE.md`.** If no ignition is seen by the end of FIRING, treat it as a hang-fire. SF2 lit 2.3 s after the igniter current stopped. Keep clear for at least 60 s after T-0, then disable the firing supply and disconnect the igniter before approaching. Also note that IDLE now returns 32 s after T-0 (12 s FIRING plus 20 s POSTBURN).
- [ ] **Step 3: Compile.** Main sketch. Expected: success.
- [ ] **Step 4: Commit.** `git commit -m "feat(esp32_firmware): 12 s burst window; hang-fire procedure"`. The body gives the rationale (SF2 ignition delay) and the validation (compile; Task 8 dummy fire shows a 12.0 s burst).

### Task 7: Compile-time calibration constant

Covers F14 until protocol v3's SET_CALIB exists. The measurement itself happens in Task 8.

**Files:**
- Modify: `esp32_firmware/config.h`: add `constexpr float CALIBRATED_N_PER_COUNT = 0.0f;  // 0 = not calibrated yet` next to `DEFAULT_N_PER_COUNT`
- Modify: `esp32_firmware/calibration.h` / `calibration.cpp`: `loadCalibration()`
- Modify: `esp32_firmware/esp32_firmware.ino:390-392` (boot print)
- Modify: `esp32_firmware/README.md`: new section "Calibrating the load cell"

**Interfaces:**
- Produces: `enum class CalSource : uint8_t { Theoretical, Config, Nvs };` and `Calibration loadCalibration(CalSource* source = nullptr)`. The precedence is NVS (runtime calibration, which nothing writes yet), then `CALIBRATED_N_PER_COUNT` if it is > 0, then `DEFAULT_N_PER_COUNT`.

- [ ] **Step 1: Implement and print.** The boot line ends with the source: `(theoretical)`, `(config.h)` or `(NVS)`. That way a stale NVS value from an older build can't hide a new constant.
- [ ] **Step 2: README section.** Run `tools/lc_test` with `CAL_MODE = 1`. Load at least three known masses (5, 10, 20 kg), loading and then unloading, and fit N/count = slope of m·9.80665 against tared counts. Put the result in `CALIBRATED_N_PER_COUNT`, reflash, and check that a fourth mass reads within 0.5%. Re-decode old captures with `decode_burst.py --scale <value>`.
- [ ] **Step 3: Compile.** Main sketch and `lc_test`. Expected: success.
- [ ] **Step 4: Commit.** `git commit -m "feat(esp32_firmware): compile-time load-cell calibration with a reported source"`

### Task 8: Bench verification and merge (manual gate)

This gates the merge. The user runs it with the stand on the bench, igniter **not** connected to a motor. Record each result in the PR #5 description.

- [ ] **B1 Boot.** Flash `esp32_firmware`. Expected: `[ADC] register check OK (9 registers)`, a `zero offset` within ±1.4e6 counts (SF2's true zero was -1,105,784), and the scale source `(theoretical)`.
- [ ] **B2 Idle heartbeat for 60 s or more.** Expected: `sps` between 4,700 and 4,900 (4,800 nominal since Task 4b; the internal oscillator ran +0.41% fast in SF2, 38,557 vs 38,400, so about 4,820) and `drdyMiss=0 pgaClip=0 refAlm=0 adcRst=0 drop=0` on every line.
- [ ] **B3 Status byte is real.** Flash `tools/throughput_test`. Expected: `STATUS sticky` is `0x40` or `0x41` (the ADC1 new-data bit is set; 0x41 because that sketch doesn't clear POWER.RESET), with no REF_ALM, PGA_ALM or EXTCLK warnings. Re-flash `esp32_firmware`.
- [ ] **B4 Review Focus 5.** With power off, pull the DIN jumper (GPIO18). On boot, expect a HALT line (a verifyId or register read-back failure), red blinking, and GPIO12/13 at 0 V. Reconnect.
- [ ] **B5 Alarm meaning.** While running, unplug the AIN0 signal wire. Expected: `pgaClip` climbs and `refAlm` stays 0. Reconnect.
- [ ] **B6 Calibrate.** Follow the Task 7 README procedure, set `CALIBRATED_N_PER_COUNT`, and reflash. Expected: the source reads `(config.h)` and the check mass is within 0.5%.
- [ ] **B7 Dummy-load fire.** Replace the igniter with a power resistor rated for the pyro supply, leave the cell unloaded, and run the full button sequence. Then run `decode_burst.py BURST_nnnn.bin`. Expected: no misalignment warning (the sidecar has `"ads_interface": 4`), sidecar `tare_offset_counts` equal to B1's zero offset, about 12.0 s of data (a ~0.23 MB `.bin`), `sample rate` about 4,820 SPS measured, and monotonic `t_s`. Record the largest |force_n| within 1 ms of the gate-on and gate-off edges (SF2: +362/-409 N). This is Task 9's grounding baseline.
- [ ] **B8 Merge (with the user's go-ahead).** Push the branch and update PR #5's title and body to cover all tasks, then merge to `main`. Then run `git checkout feat/protocol-v3 && git merge main` followed by `python -m pytest tests -q`; expect all pass. On that branch, update the spec `docs/superpowers/specs/2026-10-05-arrow-remote-link-design.md` for Tasks 4b and 6, then commit:
  - `:12`, `:18`, `:40`: the capture rate is 4,800 SPS through sinc4 (was 38,400 SPS, which forces sinc5).
  - `:100`: the telemetry boxcar is 4 samples for 1200 Hz (32 was for 38,400 SPS). `:195` DATA (`n = 60 at 1200 Hz`) is unchanged.
  - `:246`: "capture window ends (12 s)".
  - `:367`: "~0.23 MB for 12 s at 4.8 kSPS".
  - `:375`: the noise floor is about 0.17 N rms at sinc4 / 4,800 SPS (Table 1: 0.277 vs 3.276 uVrms at gain 32), not 2 N rms.
- [ ] **B9 Recompute SF2 with the real calibration.** Run `decode_burst.py BURST_0005.bin --recover-misaligned --tare-window 0.1 4.0 --scale <B6 value>` and note the calibrated peak and impulse alongside the theoretical 1384 N and 698 N·s.

### Task 9: Hardware: igniter grounding and the reference choice (decision-gated)

Covers F11 and F12. No code is needed unless Option B is chosen.

- [ ] **9A Grounding (do it either way).** Return the igniter current straight from the MOSFET source to the pyro supply's negative, not through the ADC/AGND path. Use one star point. Twist the igniter leads and route them away from the load-cell cable. Shield the load-cell cable with the shield grounded at the ADC end only. Carry this into the spec's 3S LiPo pyro bus (§4 Hardware changes). Verify by repeating B7. Target: gate transients under 10 N, against +362/-409 N in SF2.
- [ ] **9B Reference: the user picks one.**
  - *Option A (keep `REFMUX = 0x24`):* nothing beyond Task 4's docs. REF_ALM stays a framing and supply-collapse check.
  - *Option B (TI's recommendation, 9.3.8.3):* wire the bridge excitation (or SENSE+/SENSE- on a 6-wire cell) from the cell connector to AIN2/AIN3. Put 100 nF and 100 kΩ across AIN2-AIN3 at the ADC; the resistor makes an open wire read as VREF of about 0 (9.3.8.4). Set `LOADCELL_REFMUX = 0x12` (RMUXP 010 = AIN2, RMUXN 010 = AIN3). This needs VREF ≤ AVDD-AVSS and VREFP ≤ AVDD + 0.1 V (datasheet 7.3), which holds when the excitation comes from the same 5 V rail. Update the `ADS_VREF_V` comment ("excitation at the bridge") and the REF_ALM text ("excitation or sense wire open"). Bench: lift the AIN2 wire and expect `refAlm` to climb, then repeat B1, B2 and B6. Calibration shifts slightly, because cable drop is no longer in the measurement. Commit: `feat(esp32_firmware): ratiometric reference from the bridge excitation (REFMUX 0x12)`.

### Task 10: Repo docs (needs the user's explicit OK)

Covers F15. Earlier memory: the user rejected an unrequested `CLAUDE.md` edit once, so ask first.

- [ ] **10A `CLAUDE.md`:** with the user's OK, rewrite it for the ESP32 target. Cover the task and core layout, the pins from `config.h`, the `arduino-cli` and pytest commands, why SPI runs at 4 MHz (it replaces the Pico-era ≤2 MHz rule), and the safety rules as they apply to the button-triggered stand. Use the `claude-md-management:revise-claude-md` skill.
- [ ] **10B `CODEBASE_INDEX.md` (untracked, Teensy-era):** ask the user whether to delete it or regenerate it for the ESP32 tree. Don't commit it either way unless asked.
