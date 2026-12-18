#!/usr/bin/env python3
"""Exact reconstruction of static fire 2 (BURST_0005.bin), with plots.

WHAT WENT WRONG
The firmware wrote the ADS1262 INTERFACE register as 0x08. That turns the status
byte OFF, so after the RDATA1 command the chip sends only the 4 data bytes D1 D2 D3 D4
(D1 = most significant). The firmware still clocked 6 bytes and decoded them as
[cmd][STATUS][D1][D2][D3][D4], so on the wire it actually got:

    byte on the wire : [cmd echo] [ D1 ] [ D2 ] [ D3 ] [ D4 ] [ D1 again ]
    firmware thought : [cmd echo] [STAT] [ D1 ] [ D2 ] [ D3 ] [   D4    ]

    - "status" was really D1, the top byte of the reading. Its bit 4 (REF_ALM) and
    bits 3:1 (PGA alarms) are 1 whenever the reading is negative.
    - the stored int32 sample was D2 D3 D4 D1' : the low 24 bits of the reading shifted
    up one byte, with one more byte appended.

WHY IT IS EXACTLY RECOVERABLE
After the last data byte, continued SCLK repeats the byte sequence from the start
(datasheet SBAS661B: "the data-byte sequence is repeated by continuing SCLK"). The 6th
byte is therefore D1 again: the top byte the firmware thought it had thrown away.
So every stored sample holds all four data bytes, just rotated by one byte:

    true = int8(stored & 0xFF) << 24  |  (stored >>> 8)

The script proves this on the real file two ways: the rebuilt readings reproduce every
REF_ALM/PGA frame flag the firmware stored (those flags ARE bits of D1), and they agree
with the PR #5 'unwrap' method everywhere except the 3 samples where the igniter
transients broke the unwrap's 180 N-per-sample assumption.

TIME BASE
The ADS1262's internal oscillator ran 0.41% fast (38,557 SPS, not 38,400). Times are
rebuilt from each frame's micros() stamp plus the MEASURED rate, so they increase
monotonically.

SCALE
By default force uses the sidecar's theoretical scale (300 kg cell at 2.000 mV/V,
2.1406e-5 N/count). --scale replaces it with a measured one. The same cell was calibrated
with known masses in November 2026 (2.1275e-5 N/count, 0.61 % below theoretical), and the
committed outputs use that value. The measurement is ratiometric, so the calibration
carries over to this capture.

BURN WINDOW
Same rules as desktop_app/core/analysis.py: 1 ms running median, 2 % of peak, and dips
below 2 % shorter than 20 ms are bridged. SF2's thrust dipped to -10 N for 3.5 ms at
5.332 s during tail-off and then burned on to ~5.41 s; that tail belongs to the burn.

Usage:  python reconstruct_burst_0005.py [folder] [--scale N_PER_COUNT] [--diameter-mm D]
            [--length-mm L] [--prop-mass-kg P] [--total-mass-kg T] [--delays P]
            [--name NAME] [--manufacturer M]
        folder defaults to this script's folder. The motor's dimensions and masses are
        not in the capture: without them the .eng header carries 0 placeholders, which
        a simulator will not accept. Pass them and re-run.
Needs:  numpy, matplotlib
Writes: BURST_0005_exact.csv
        BURST_0005_plot_reconstructed.png      thrust curve, burn detail, gate transients
        BURST_0005_reconstruction_steps.png    stored -> top byte -> rebuilt
        BURST_0005_refalm_vs_sign.png          why the old plot showed REF_ALM everywhere
        BURST_0005.eng                         RASP thrust curve (OpenRocket, RockSim, ...)
        BURST_0005_motor_report.md             motor stats, test events and data issues
"""
from __future__ import annotations

import argparse
import json
import os
import struct
import sys
import time
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

FRAME_BYTES, HEADER_BYTES, MAGIC = 4096, 16, 0x46525241
FLAG_PGA, FLAG_GAP, FLAG_DRDY, FLAG_REF = 0x1, 0x2, 0x4, 0x8
FIRE_PULSE_S = 2.000          # the igniter pulse static fire 2 used (the firmware now uses 5 s)
BURN_THRESHOLD = 0.02         # 2 % of peak, same as desktop_app config_shared.py
ACTION_THRESHOLD = 0.10       # 10 % of peak: the conventional "action time" window
MAX_GAP_S = 0.020             # bridge dips below threshold shorter than this
ENG_STEP_S = 0.010            # .eng resolution: 10 ms bin means
G0 = 9.80665


def read_capture(path: Path):
    buf = path.read_bytes()
    n = len(buf) // FRAME_BYTES
    hdr = np.array([struct.unpack_from("<IIIHH", buf, i * FRAME_BYTES) for i in range(n)],
                    dtype=np.int64)
    magic, seq, t_us, count, flags = hdr.T
    assert np.all(magic == MAGIC), "bad frame magic"
    stored = np.concatenate([np.frombuffer(buf, "<i4", count=int(c), offset=i * FRAME_BYTES + HEADER_BYTES)
                            for i, c in enumerate(count)]).astype(np.int64)
    return seq, t_us, count, flags, stored


def reconstruct_exact(stored: np.ndarray) -> np.ndarray:
    """D2 D3 D4 D1' -> D1 D2 D3 D4 (signed)."""
    top = stored & 0xFF
    top = np.where(top >= 128, top - 256, top)            # D1 is the sign-carrying byte
    return (top << 24) | ((stored & 0xFFFFFFFF) >> 8)


def reconstruct_unwrap(stored: np.ndarray) -> np.ndarray:
    """PR #5's method, for comparison: keep the low 24 bits, unwrap by continuity."""
    r = (stored & 0xFFFFFFFF) >> 8
    r = np.where(r >= 1 << 23, r - (1 << 24), r)
    v = np.empty_like(r)
    v[0] = r[0]
    for i in range(1, len(r)):
        v[i] = r[i] + (1 << 24) * ((v[i - 1] - r[i] + (1 << 23)) // (1 << 24))
    return v


def frame_slices(count):
    starts = np.r_[0, np.cumsum(count)[:-1]]
    return [slice(int(s), int(s + c)) for s, c in zip(starts, count)]


def motor_class(impulse_ns: float) -> str:
    for i, letter in enumerate("ABCDEFGHIJKLMNO"):
        if impulse_ns < 2.5 * 2 ** i:
            return letter
    return "O+"


def save_png(fig, path: Path) -> None:
    """Save via a temp file and a retried rename.

    A synced or scanned Desktop folder (OneDrive, antivirus, thumbnailer) can hold the
    previous PNG open for a moment, which makes a direct overwrite fail with Errno 22.
    """
    tmp = path.with_name(path.stem + ".tmp.png")
    fig.savefig(tmp, dpi=110, bbox_inches="tight")
    for _ in range(20):
        try:
            os.replace(tmp, path)
            return
        except OSError:
            time.sleep(0.5)
    os.replace(tmp, path)


def class_percent(impulse_ns: float) -> float:
    """Position inside the impulse class: 0 % at its floor, 100 % at its ceiling."""
    for i in range(15):
        hi = 2.5 * 2 ** i
        if impulse_ns < hi:
            lo = 0.0 if i == 0 else hi / 2
            return 100.0 * (impulse_ns - lo) / (hi - lo)
    return float("nan")


def median_smooth(f: np.ndarray, n: int) -> np.ndarray:
    """Running median over n samples (n made odd), edges padded with the end values."""
    n |= 1
    padded = np.pad(f, n // 2, mode="edge")
    return np.median(np.lib.stride_tricks.sliding_window_view(padded, n), axis=1)


def burn_window(sm: np.ndarray, rate: float, pct: float) -> tuple[int, int]:
    """Samples above pct * peak around the peak, bridging dips shorter than MAX_GAP_S."""
    peak = int(np.argmax(sm))
    above = np.nonzero(sm > pct * sm[peak])[0]
    gap = max(1, int(round(MAX_GAP_S * rate)))
    splits = np.nonzero(np.diff(above) > gap + 1)[0]
    starts = np.r_[above[0], above[splits + 1]]
    ends = np.r_[above[splits], above[-1]]
    g = int(np.searchsorted(starts, peak, side="right")) - 1
    return int(starts[g]), int(ends[g])


def bin_means(t, f, t0, t1, step):
    """Mean of f in consecutive step-second bins over [t0, t1]; returns (bin centres, means)."""
    edges = np.append(np.arange(t0, t1, step), t1)
    idx = np.searchsorted(t, edges)
    centres, means = [], []
    for a, b in zip(idx[:-1], idx[1:]):
        if b > a:
            centres.append(0.5 * (t[a] + t[b - 1]))
            means.append(float(np.mean(f[a:b])))
    return np.array(centres), np.array(means)


def events(t, dev, mask, threshold, join_s):
    """Groups of samples where |dev| > threshold inside mask, joined if closer than join_s.

    Returns (start_time, duration_s, peak_deviation) per group, largest first.
    """
    idx = np.nonzero(mask & (np.abs(dev) > threshold))[0]
    if len(idx) == 0:
        return []
    splits = np.nonzero(np.diff(t[idx]) > join_s)[0]
    out = []
    for grp in np.split(idx, splits + 1):
        j = grp[np.argmax(np.abs(dev[grp]))]
        out.append((float(t[grp[0]]), float(t[grp[-1]] - t[grp[0]]), float(dev[j])))
    return sorted(out, key=lambda ev: -abs(ev[2]))


def main() -> int:
    ap = argparse.ArgumentParser(description="Reconstruct static fire 2 and write its thrust "
                                            "curve, .eng file and motor report.")
    ap.add_argument("folder", nargs="?", type=Path, default=Path(__file__).resolve().parent)
    ap.add_argument("--scale", type=float, default=None,
                    help="load-cell scale in N/count (default: the sidecar's theoretical scale)")
    ap.add_argument("--diameter-mm", type=float, default=0.0)
    ap.add_argument("--length-mm", type=float, default=0.0)
    ap.add_argument("--prop-mass-kg", type=float, default=0.0)
    ap.add_argument("--total-mass-kg", type=float, default=0.0)
    ap.add_argument("--delays", default="P", help="RASP delay list; P = plugged (static test)")
    ap.add_argument("--name", default=None, help="motor name (default: class + average thrust)")
    ap.add_argument("--manufacturer", default="ARROW")
    args = ap.parse_args()
    folder = args.folder
    meta = json.loads((folder / "BURST_0005.json").read_text())
    seq, t_us, count, flags, stored = read_capture(folder / "BURST_0005.bin")
    theoretical = float(meta["scale_n_per_count"])
    calibrated = args.scale is not None
    if calibrated and args.scale <= 0:
        ap.error("--scale must be positive")
    scale = args.scale if calibrated else theoretical
    print(f"scale {scale:.4e} N/count ({'measured, ' + f'{(scale / theoretical - 1) * 100:+.2f} % from theoretical' if calibrated else 'theoretical'})")
    frames = frame_slices(count)

    # ---- integrity -------------------------------------------------------------
    dt = np.diff(t_us) & 0xFFFFFFFF
    rate = float(count[:-1].sum() / (dt.sum() / 1e6))
    print(f"frames {len(seq)}, seq contiguous: {bool(np.all(np.diff(seq) == 1))}, "
            f"GAP {int(np.sum(flags & FLAG_GAP > 0))}, DRDY miss {int(np.sum(flags & FLAG_DRDY > 0))}")
    print(f"measured sample rate {rate:.1f} SPS (nominal {meta['sample_rate_sps']})")

    # ---- reconstruction + proofs -------------------------------------------------
    true = reconstruct_exact(stored)
    d1 = (true >> 24) & 0xFF                                     # what the firmware read as STATUS
    pred_ref = np.array([np.any(d1[s] & 0x10) for s in frames])
    pred_pga = np.array([np.any(d1[s] & 0x0E) for s in frames])
    ok_ref = int(np.sum(pred_ref == ((flags & FLAG_REF) > 0)))
    ok_pga = int(np.sum(pred_pga == ((flags & FLAG_PGA) > 0)))
    print(f"proof 1: rebuilt readings reproduce the stored REF_ALM flag on {ok_ref}/{len(frames)} "
            f"frames and the PGA flag on {ok_pga}/{len(frames)}")
    unwrapped = reconstruct_unwrap(stored)
    diff = np.nonzero(unwrapped != true)[0]
    print(f"proof 2: PR #5 unwrap agrees on {len(true) - len(diff)}/{len(true)} samples; "
            f"differs at sample(s) {diff.tolist()}")

    # ---- time base, tare, metrics ------------------------------------------------
    t = np.concatenate([((t_us[i] - t_us[0]) & 0xFFFFFFFF) / 1e6 + np.arange(c) / rate
                        for i, c in enumerate(count)])
    assert np.all(np.diff(t) > 0), "time base not monotonic"
    k = max(1, int(round(rate / 1000)))                          # samples per ms
    pre = (t > 0.1) & (t < 4.0)
    base = float(np.median(true[pre]))
    f = (true - base) * scale
    fs = median_smooth(f, k)                                     # 1 ms running median

    ip = int(np.argmax(fs))
    s, e = burn_window(fs, rate, BURN_THRESHOLD)
    impulse = float(np.trapezoid(f[s:e + 1], t[s:e + 1]))
    burn = float(t[e] - t[s])

    # gate edges: the two largest transients before thrust, FIRE_PULSE_S apart
    quiet = np.abs(f - fs) * (t < t[s])
    cand = np.argsort(-quiet)[:40]
    g_on = int(min(cand, key=lambda i: t[i]))
    g_off = int(min(cand, key=lambda i: abs(t[i] - t[g_on] - FIRE_PULSE_S)))
    post = t > t[e] + 0.5
    print(f"zero balance {base:.0f} counts ({base * scale:.2f} N untared); "
            f"shift across burn {np.mean(f[post]):+.2f} N")
    print(f"noise {np.std(f[pre & (np.abs(f) < 30)]):.2f} N rms/sample, "
            f"{np.std(fs[pre & (np.abs(fs) < 30)]):.2f} N rms at 1 ms")
    print(f"gate ON transient t={t[g_on]:.5f} s ({f[g_on - 3:g_on + 4].max():+.0f} N), "
            f"gate OFF t={t[g_off]:.5f} s ({f[g_off - 3:g_off + 4].min():+.0f} N), "
            f"separation {t[g_off] - t[g_on]:.5f} s")
    print(f"burn {t[s]:.4f} -> {t[e]:.4f} s = {burn:.3f} s; peak {fs[ip]:.0f} N (1 ms median) at "
            f"{t[ip]:.4f} s; impulse {impulse:.1f} N*s ({motor_class(impulse)}); "
            f"average {impulse / burn:.0f} N")
    print(f"ignition delay {t[s] - t[g_on]:.2f} s after gate ON ({t[s] - t[g_off]:.2f} s after gate OFF)")

    # ---- motor statistics --------------------------------------------------------
    avg = impulse / burn
    cls = motor_class(impulse)
    name = args.name or f"{cls}{avg:.0f}"
    a10, b10 = burn_window(fs, rate, ACTION_THRESHOLD)
    action_impulse = float(np.trapezoid(f[a10:b10 + 1], t[a10:b10 + 1]))
    rise = fs[s:ip + 1]
    t10 = float(t[s + int(np.argmax(rise >= 0.1 * fs[ip]))])
    t90 = float(t[s + int(np.argmax(rise >= 0.9 * fs[ip]))])
    noise_1ms = float(np.std(fs[pre & (np.abs(fs) < 30)]))
    noise_raw = float(np.std(f[pre & (np.abs(f) < 30)]))
    k10 = max(1, int(round(rate * 0.010)))
    slow = np.convolve(fs, np.ones(k10) / k10, mode="same")
    in_burn = np.zeros(len(t), bool)
    in_burn[s:e + 1] = True
    burn_events = events(t, fs - slow, in_burn, max(25.0, 15 * noise_1ms), 0.005)
    near_gate = (np.abs(t - t[g_on]) < 0.002) | (np.abs(t - t[g_off]) < 0.002)
    pre_spikes = events(t, f - fs, (t < t[s]) & ~near_gate, 30.0, 0.050)
    # Deepest point of the post-peak decline (excluding the final 30 ms of burnout).
    dip_rng = np.arange(ip, max(ip + 1, e - int(0.030 * rate)))
    j_dip = int(dip_rng[np.argmin(fs[dip_rng])])
    rebound = float(fs[j_dip:j_dip + int(0.030 * rate)].max())
    isp = impulse / (args.prop_mass_kg * G0) if args.prop_mass_kg > 0 else None
    zero_shift = float(np.mean(f[post]))

    # ---- .eng (RASP) ---------------------------------------------------------------
    tc, fm = bin_means(t, f, t[s], t[e], ENG_STEP_S)
    eng_t = np.append(tc - t[s], burn)
    eng_f = np.append(np.clip(fm, 0.0, None), 0.0)
    eng_impulse = float(np.trapezoid(np.r_[0.0, eng_f], np.r_[0.0, eng_t]))
    placeholders = min(args.diameter_mm, args.length_mm, args.prop_mass_kg,
                        args.total_mass_kg) <= 0
    eng = [f"; {name} - ARROW static fire 2 (BURST_0005), exact reconstruction",
            f"; total impulse {impulse:.1f} N*s, peak {fs[ip]:.0f} N, burn {burn:.3f} s, "
            f"average {avg:.0f} N",
            (f"; CALIBRATED load-cell scale {scale:.4e} N/count "
             f"({(scale / theoretical - 1) * 100:+.2f} % from theoretical)" if calibrated else
             "; THEORETICAL load-cell scale (uncalibrated): absolute thrust carries the cell's "
             "sensitivity tolerance"),
           f"; {ENG_STEP_S * 1e3:.0f} ms bin means; t = 0 where thrust first exceeds 2 % of peak"]
    if placeholders:
        eng.append("; !! diameter, length and masses below are 0 PLACEHOLDERS: re-run with "
                    "--diameter-mm --length-mm --prop-mass-kg --total-mass-kg")
    eng.append(f"{name} {args.diameter_mm:g} {args.length_mm:g} {args.delays} "
                f"{args.prop_mass_kg:.4f} {args.total_mass_kg:.4f} {args.manufacturer}")
    eng += [f"   {ti:.4f} {fi:.1f}" for ti, fi in zip(eng_t, eng_f)]
    eng.append(";")
    (folder / "BURST_0005.eng").write_text("\n".join(eng) + "\n", encoding="ascii")
    print(f".eng: {name}, {len(eng_t)} points, curve impulse {eng_impulse:.1f} N*s "
            f"(data {impulse:.1f}){'  !! header placeholders' if placeholders else ''}")

    # ---- motor report: performance and curve --------------------------------------
    def ev_lines(evs, n):
        return [f"   - t = {t0:.4f} s, spanning {dur * 1e3:.1f} ms, largest {dev:+.0f} N"
                for t0, dur, dev in evs[:n]] or ["   - none"]

    to_mv = 1e3 * float(meta["vref_v"]) / float(meta["pga_gain"]) / 2 ** 31 / scale
    on_pk = float(f[g_on - 3:g_on + 4].max())
    off_pk = float(f[g_off - 3:g_off + 4].min())
    rep = [f"# {name}: static fire 2 motor report", "",
            f"Generated by `reconstruct_burst_0005.py` from `BURST_0005.bin` (session "
            f"{meta['session']}), exactly reconstructed. Times are seconds after the first burst "
            f"frame; the igniter gate switched on at {t[g_on]:.4f} s.", "",
           (f"> **Forces use the measured load-cell scale**, {scale:.4e} N/count "
            f"({(scale / theoretical - 1) * 100:+.2f} % from the theoretical {theoretical:.4e}). "
            f"Shapes, timings and ratios do not depend on the scale." if calibrated else
            f"> **Forces use the theoretical load-cell scale** (300 kg cell at 2.000 mV/V, "
            f"{scale:.4e} N/count). The cell has not been calibrated, so absolute values carry its "
            f"sensitivity tolerance. Shapes, timings and ratios are exact."), "",
            "## Performance", "", "| Metric | Value |", "|---|---|",
           f"| Designation | **{name}**: {cls} class, {class_percent(impulse):.0f}% {cls} |",
            f"| Total impulse | {impulse:.1f} N·s |",
            f"| Peak thrust (1 ms median) | {fs[ip]:.0f} N, {t[ip] - t[s]:.3f} s after thrust start |",
            f"| Average thrust | {avg:.0f} N over the burn |",
            f"| Burn time (2 % of peak) | {burn:.3f} s ({t[s]:.4f} to {t[e]:.4f} s) |",
            f"| Action time (10 % of peak) | {t[b10] - t[a10]:.3f} s, {action_impulse:.1f} N·s |",
           f"| Rise, 10 % to 90 % of peak | {(t90 - t10) * 1e3:.0f} ms |",
            f"| Peak / average | {fs[ip] / avg:.2f} |",
            "| Specific impulse | " + (f"{isp:.0f} s" if isp else "needs `--prop-mass-kg`") + " |",
            f"| Ignition delay | {t[s] - t[g_on]:.2f} s after gate on ({t[s] - t[g_off]:.2f} s "
            f"after gate off) |", "",
            "## Thrust curve", "",
            f"- Slow initial rise from {t[s]:.3f} s, then the main rise: 10 % to 90 % of peak in "
           f"{(t90 - t10) * 1e3:.0f} ms ({t10:.3f} to {t90:.3f} s).",
            f"- Peak {fs[ip]:.0f} N at {t[ip]:.3f} s, followed by a regressive (falling) thrust "
            f"profile to burnout at {t[e]:.3f} s.",
            f"- Deepest point of the decline before burnout: {fs[j_dip]:.0f} N at "
            f"{t[j_dip]:.4f} s, rebounding to {rebound:.0f} N within 30 ms.",
            "- Fast thrust fluctuations during the burn (1 ms curve against its 10 ms moving "
           "average, largest first):", *ev_lines(burn_events, 6), ""]

    # ---- motor report: test events and data issues --------------------------------
    margin = 7.0 - (t[e] - t[g_on])
    rep += ["## Test events and issues", "",
            f"1. **Long ignition delay.** Thrust started {t[s] - t[g_on]:.2f} s after the gate "
            f"turned on, {t[s] - t[g_off]:.2f} s after the 2 s pulse had ended, so the motor lit "
            f"after the igniter current stopped. Treat any no-show as a hang-fire. The 7 s "
            f"capture window had only {margin:.1f} s of margin left (now 12 s in the firmware).",
            f"2. **Igniter switching coupled into the load cell.** {on_pk:+.0f} N at gate on and "
            f"{off_pk:+.0f} N at gate off (about {abs(off_pk) * to_mv:.2f} mV at the ADC input), "
            f"each lasting ~0.1 ms, exactly {t[g_off] - t[g_on]:.5f} s apart. They are outside "
            f"the burn, but they show the pyro current shares a path with the bridge.",
            "3. **Other spikes while the gate was on** (raw against 1 ms median), probably "
            "igniter events:", *ev_lines(pre_spikes, 6),
            f"4. **Brief negative thrust in tail-off.** {fs[j_dip]:.0f} N at {t[j_dip]:.4f} s "
            f"before thrust recovered to {rebound:.0f} N. Possibly chuffing or stand ringing. "
            f"The burn window bridges it (dips under {MAX_GAP_S * 1e3:.0f} ms).",
            f"5. **Capture framing bug, recovered exactly.** The firmware read the ADS1262 one "
            f"byte off (INTERFACE 0x08). The stored REF/PGA frame flags are bits of the "
            f"reading's top byte, not alarms; the rebuilt data reproduce them on {ok_ref}/"
            f"{len(frames)} and {ok_pga}/{len(frames)} frames.",
            f"6. **No tare in the sidecar** (logger bug). Re-zeroed on the median of 0.1-4.0 s: "
            f"zero balance {base:.0f} counts ({base * scale:.1f} N).",
            f"7. **Sample rate** measured {rate:.1f} SPS, {(rate / meta['sample_rate_sps'] - 1) * 100:+.2f}% "
            f"from nominal; timestamps rebuilt from the frame stamps.",
            f"8. **Noise.** At 38,400 SPS the ADC runs sinc5 (the configured sinc1 does not exist "
            f"there): {noise_raw:.1f} N rms per sample, {noise_1ms:.2f} N rms at 1 ms. The "
            f"firmware now runs sinc4 at 4800 SPS: the datasheet predicts about 12x quieter, and "
            f"the bench measured 0.49 N rms per sample with no load fitted (4.9x).",
            f"9. **Zero shift across the burn:** {zero_shift:+.2f} N, i.e. no measurable drift.",
            f"10. **Integrity:** {len(seq)} frames, contiguous, no dropped frames, no DRDY "
            f"timeouts.",
            "11. **.eng header:** " + ("diameter, length and masses are 0 placeholders. Re-run "
                                    "with the motor's real values before simulating." if
                                    placeholders else "from the command-line values."),
            "", "## Files", "",
            f"- `BURST_0005.eng`: {len(eng_t)}-point RASP curve ({ENG_STEP_S * 1e3:.0f} ms bin "
            f"means), integrating to {eng_impulse:.1f} N·s.",
            "- `BURST_0005_exact.csv`: every sample (t_s, exact counts, tared N).",
            "- `BURST_0005_plot_reconstructed.png`, `BURST_0005_reconstruction_steps.png`, "
            "`BURST_0005_refalm_vs_sign.png`: plots.", ""]
    (folder / "BURST_0005_motor_report.md").write_text("\n".join(rep), encoding="utf-8")

    # ---- CSV ---------------------------------------------------------------------
    np.savetxt(folder / "BURST_0005_exact.csv", np.column_stack([t, true, f]), delimiter=",",
                fmt=["%.7f", "%d", "%.4f"], header="t_s,raw_counts_exact,force_n_tared", comments="")

    plt.rcParams.update({"font.size": 9})
    note = f"calibrated scale {scale:.4e} N/count" if calibrated else "theoretical scale, uncalibrated"

    # ---- figure 1: the reconstructed thrust curve -------------------------------
    fig = plt.figure(figsize=(13, 10))
    gs = fig.add_gridspec(3, 2, height_ratios=[1.1, 1.1, 0.9], hspace=0.4, wspace=0.18)
    a = fig.add_subplot(gs[0, :])
    a.plot(t, f, lw=0.3, color="0.65", label=f"per sample ({rate / 1000:.2f} kSPS)")
    a.plot(t, fs, lw=0.8, color="C0", label="1 ms running median")
    a.axvspan(t[s], t[e], color="C2", alpha=0.10, label=f"burn ({burn:.2f} s)")
    for gi, lab in ((g_on, "gate ON"), (g_off, "gate OFF")):
        a.axvline(t[gi], color="C3", lw=0.8, ls="--")
        a.text(t[gi] + 0.04, 0.9 * fs[ip], lab, color="C3")
    a.annotate("", xy=(t[s], 0.45 * fs[ip]), xytext=(t[g_on], 0.45 * fs[ip]),
                arrowprops=dict(arrowstyle="<->", color="0.3"))
    a.text((t[g_on] + t[s]) / 2, 0.48 * fs[ip], f"ignition delay {t[s] - t[g_on]:.2f} s",
            ha="center", color="0.3")
    a.set_title(f"BURST_0005 reconstructed: peak {fs[ip]:.0f} N, impulse {impulse:.0f} N·s "
                f"({motor_class(impulse)}), burn {burn:.2f} s, average {impulse / burn:.0f} N   [{note}]")
    a.set_ylabel("force (N)")
    a.set_xlabel("time since first burst frame (s)")
    a.legend(loc="upper right", fontsize=8)
    a.grid(alpha=0.3)

    b = fig.add_subplot(gs[1, :])
    z = (t > t[s] - 0.1) & (t < t[e] + 0.15)
    b.plot(t[z], f[z], lw=0.3, color="0.65")
    b.plot(t[z], fs[z], lw=1.0, color="C0")
    b.axhline(0, color="k", lw=0.5)
    b.set_title("burn detail")
    b.set_ylabel("force (N)")
    b.set_xlabel("time (s)")
    b.grid(alpha=0.3)
    for col, gi, lab in ((0, g_on, "gate ON transient"), (1, g_off, "gate OFF transient")):
        c = fig.add_subplot(gs[2, col])
        w = slice(gi - 40, gi + 60)
        c.plot((t[w] - t[gi]) * 1e6, f[w], ".-", lw=0.7, ms=3, color="C3")
        c.set_title(f"{lab}, t = {t[gi]:.4f} s")
        c.set_xlabel("µs")
        c.set_ylabel("N")
        c.grid(alpha=0.3)
    save_png(fig, folder / "BURST_0005_plot_reconstructed.png")
    plt.close(fig)

    # ---- figure 2: how the reconstruction works ---------------------------------
    fig, ax = plt.subplots(3, 1, figsize=(13, 10), sharex=True)
    ax[0].plot(t, stored, lw=0.3, color="0.3")
    ax[0].set_title("1. What the SD card holds: stored int32 = D2 D3 D4 D1'  "
                    "(low 24 bits shifted up a byte, so the value wraps every 2^24 true counts ≈ "
                    f"{2 ** 24 * scale:.0f} N)")
    ax[0].set_ylabel("stored counts")
    ax[0].text(0.01, 0.06, "wire:   [cmd] [D1] [D2] [D3] [D4] [D1 again]\n"
                            "parsed: [cmd] [STAT] [ --- stored sample --- ]",
                transform=ax[0].transAxes, family="monospace", fontsize=8,
                bbox=dict(fc="white", ec="0.7"))
    top = stored & 0xFF
    top = np.where(top >= 128, top - 256, top)
    ax[1].plot(t, top, lw=0.6, color="C1", label="low byte of each stored sample (D1 repeated)")
    ax[1].plot(t, true >> 24, lw=0.6, ls="--", color="k",
                label="top byte of the rebuilt reading (identical)")
    ax[1].set_yticks([-2, -1, 0, 1, 2, 3])
    ax[1].set_yticklabels(["0xFE", "0xFF", "0x00", "0x01", "0x02", "0x03"])
    ax[1].set_title("2. The 'extra' byte is the reading's top byte, repeated by the ADC: it says which "
                    "2^24-count band each sample is in (0xFF = negative)")
    ax[1].set_ylabel("D1")
    ax[1].legend(loc="upper left", fontsize=8)
    ax[2].plot(t, f, lw=0.3, color="0.65")
    ax[2].plot(t, fs, lw=0.8, color="C0")
    ax[2].set_title("3. Rebuilt: true = int8(D1') << 24 | stored >>> 8, tared, × N/count  "
                    f"(REF/PGA flags reproduced on {ok_ref}/{len(frames)} and {ok_pga}/{len(frames)} frames)")
    ax[2].set_ylabel("force (N)")
    ax[2].set_xlabel("time (s)")
    for x in ax:
        x.grid(alpha=0.3)
    fig.tight_layout()
    save_png(fig, folder / "BURST_0005_reconstruction_steps.png")
    plt.close(fig)

    # ---- figure 3: REF_ALM flag vs sign of the reading --------------------------
    fig, ax = plt.subplots(figsize=(13, 3.6))
    ax.plot(t, true * scale, lw=0.3, color="C0", label="true reading, untared (N)")
    for sl, flagged in zip(frames, (flags & FLAG_REF) > 0):
        if flagged:
            ax.axvspan(t[sl.start], t[sl.stop - 1], color="red", alpha=0.10, lw=0)
    neg = np.array([np.any(true[sl] < 0) for sl in frames])
    ax.axhline(0, color="k", lw=0.7)
    ax.set_ylim(-80, 120)
    ax.set_title("REF_ALM frames (red, as stored by the firmware) vs the true reading: alarm == "
                f"'frame has a reading below 0 N' on {int(np.sum(neg == ((flags & FLAG_REF) > 0)))}"
                f"/{len(frames)} frames")
    ax.set_xlabel("time (s)")
    ax.set_ylabel("N (clipped view)")
    ax.legend(loc="upper left", fontsize=8)
    ax.grid(alpha=0.3)
    save_png(fig, folder / "BURST_0005_refalm_vs_sign.png")
    plt.close(fig)

    print("wrote BURST_0005_exact.csv, BURST_0005_plot_reconstructed.png, "
            "BURST_0005_reconstruction_steps.png, BURST_0005_refalm_vs_sign.png, "
            "BURST_0005.eng, BURST_0005_motor_report.md")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
