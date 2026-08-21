#!/usr/bin/env python3
"""Decode an ARROW ESP32 burst capture (BURST_nnnn.bin) into CSV.

The firmware streams the burn as fixed 4096-byte frames rather than CSV text, because
the ESP32 cannot buffer a 7 s capture at 38400 SPS in RAM and cannot format 38400 CSV
rows a second while also writing them. Each frame is:

    offset  size  field
    0       4     magic 'ARRF' (0x41525246 big-endian / 0x46525241 as LE uint32)
    4       4     seq        monotonic frame counter; GAPS MEAN LOST DATA
    8       4     t_us       micros() at the first sample of the frame
    12      2     count      valid samples in this frame
    14      2     flags      bit0 PGA clip, bit1 gap before, bit2 DRDY miss
    16      4080  samples    1020 x int32 little-endian raw ADC counts

Per-sample timestamps are reconstructed as t_us + i / sample_rate. That is exact, not an
approximation: the ADS1262 free-runs off its own crystal at a fixed rate, and the frame
stamp re-anchors the reconstruction every 1020 samples so error cannot accumulate.

Usage:
    python decode_burst.py BURST_0001.bin
    python decode_burst.py BURST_0001.bin -o thrust.csv
    python decode_burst.py BURST_0001.bin --raw-only

Metadata (sample rate, tare offset, N/count scale) is read from the sidecar
BURST_nnnn.json written alongside the .bin. If the sidecar is missing — e.g. power was
lost mid-burn before it could be written — built-in defaults matching config.h are used
and a warning is printed.
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

MAGIC = 0x46525241  # 'ARRF' as a little-endian uint32
FRAME_BYTES = 4096
HEADER_BYTES = 16
SAMPLES_PER_FRAME = (FRAME_BYTES - HEADER_BYTES) // 4

FLAG_PGA_CLIP = 0x0001
FLAG_GAP_BEFORE = 0x0002
FLAG_DRDY_MISS = 0x0004
FLAG_REF_ALM = 0x0008

# Fallbacks that mirror config.h, used only when the sidecar .json is missing.
DEFAULT_META = {
    "sample_rate_sps": 38400,
    "tare_offset_counts": 0,
    # 300 kg cell, 2.000 mV/V, 5.22 V excitation, PGA gain 32.
    "scale_n_per_count": (300 * 9.80665)
    / (2147483648.0 * ((2.000 * 5.22 / 1000.0) / (5.22 / 32.0))),
}

_HEADER = struct.Struct("<IIIHH")


def load_metadata(bin_path: Path) -> tuple[dict, bool]:
    """Return (metadata, found_sidecar)."""
    sidecar = bin_path.with_suffix(".json")
    if not sidecar.exists():
        return dict(DEFAULT_META), False
    try:
        with sidecar.open("r", encoding="utf-8") as fh:
            meta = json.load(fh)
    except (OSError, json.JSONDecodeError) as exc:
        print(f"warning: could not read {sidecar.name} ({exc}); using defaults",
              file=sys.stderr)
        return dict(DEFAULT_META), False

    merged = dict(DEFAULT_META)
    merged.update(meta)
    return merged, True


def decode(bin_path: Path, out_path: Path, raw_only: bool) -> int:
    meta, had_sidecar = load_metadata(bin_path)
    if not had_sidecar:
        print(f"warning: no sidecar {bin_path.with_suffix('.json').name}; "
              f"assuming {meta['sample_rate_sps']} SPS and the datasheet scale",
              file=sys.stderr)

    rate = float(meta["sample_rate_sps"])
    offset = int(meta["tare_offset_counts"])
    scale = float(meta["scale_n_per_count"])
    us_per_sample = 1_000_000.0 / rate

    size = bin_path.stat().st_size
    whole_frames, remainder = divmod(size, FRAME_BYTES)
    if remainder:
        print(f"warning: {bin_path.name} ends mid-frame "
              f"({remainder} trailing bytes); the last partial frame is ignored",
              file=sys.stderr)

    total_samples = 0
    frames_read = 0
    bad_magic = 0
    clip_frames = 0
    miss_frames = 0
    ref_alm_frames = 0
    gaps: list[tuple[int, int]] = []   # (expected_seq, actual_seq)
    prev_seq: int | None = None
    t0_us: int | None = None

    with bin_path.open("rb") as fh, out_path.open("w", encoding="utf-8", newline="") as out:
        if raw_only:
            out.write("t_s,raw_counts\n")
        else:
            out.write("t_s,raw_counts,force_n\n")

        for _ in range(whole_frames):
            frame = fh.read(FRAME_BYTES)
            if len(frame) < FRAME_BYTES:
                break

            magic, seq, t_us, count, flags = _HEADER.unpack_from(frame, 0)

            if magic != MAGIC:
                # A pure array of fixed-size frames means a corrupt or half-written
                # frame costs exactly one frame — skip it and resync on the next.
                bad_magic += 1
                continue

            if count > SAMPLES_PER_FRAME:
                bad_magic += 1
                continue

            if prev_seq is not None and seq != prev_seq + 1:
                gaps.append((prev_seq + 1, seq))
            prev_seq = seq

            if flags & FLAG_PGA_CLIP:
                clip_frames += 1
            if flags & FLAG_DRDY_MISS:
                miss_frames += 1
            if flags & FLAG_REF_ALM:
                ref_alm_frames += 1

            if t0_us is None:
                t0_us = t_us

            samples = struct.unpack_from(f"<{count}i", frame, HEADER_BYTES)

            # micros() wraps every ~71.6 minutes; mask the difference back into range.
            base_us = (t_us - t0_us) & 0xFFFFFFFF

            rows = []
            if raw_only:
                for i, raw in enumerate(samples):
                    t_s = (base_us + i * us_per_sample) / 1_000_000.0
                    rows.append(f"{t_s:.7f},{raw}\n")
            else:
                for i, raw in enumerate(samples):
                    t_s = (base_us + i * us_per_sample) / 1_000_000.0
                    force = (raw - offset) * scale
                    rows.append(f"{t_s:.7f},{raw},{force:.4f}\n")
            out.writelines(rows)

            frames_read += 1
            total_samples += count

    duration = total_samples / rate if rate else 0.0
    print(f"{bin_path.name}: {frames_read} frames, {total_samples} samples, "
          f"{duration:.3f} s at {rate:.0f} SPS -> {out_path.name}")

    if gaps:
        lost = sum(b - a for a, b in gaps)
        print(f"  !! {len(gaps)} gap(s), {lost} frame(s) lost "
              f"({lost * SAMPLES_PER_FRAME} samples, {lost * SAMPLES_PER_FRAME / rate:.3f} s). "
              f"The SD card could not keep up; raise BURST_RING_FRAMES.", file=sys.stderr)
        for expected, actual in gaps[:10]:
            print(f"     seq {expected} .. {actual - 1} missing", file=sys.stderr)
        if len(gaps) > 10:
            print(f"     ... and {len(gaps) - 10} more", file=sys.stderr)
    if clip_frames:
        print(f"  !! {clip_frames} frame(s) flagged PGA clip — the load cell drove the "
              f"amplifier out of its linear range; those counts understate real force.",
              file=sys.stderr)
    if ref_alm_frames:
        print(f"  !! {ref_alm_frames} frame(s) flagged REFERENCE ALARM — the excitation "
              f"this ratiometric measurement is scaled against collapsed. Force values "
              f"in those frames are not trustworthy at all, not merely clipped.",
              file=sys.stderr)
    if miss_frames:
        print(f"  !! {miss_frames} frame(s) saw a DRDY timeout", file=sys.stderr)
    if bad_magic:
        print(f"  !! {bad_magic} frame(s) had a bad header and were skipped",
              file=sys.stderr)

    return 0 if frames_read else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("binfile", type=Path, help="BURST_nnnn.bin from the SD card")
    ap.add_argument("-o", "--output", type=Path, default=None,
                    help="output CSV (default: alongside the input, .csv)")
    ap.add_argument("--raw-only", action="store_true",
                    help="omit the force_n column (skip calibration entirely)")
    args = ap.parse_args()

    if not args.binfile.is_file():
        print(f"error: {args.binfile} not found", file=sys.stderr)
        return 2

    out_path = args.output or args.binfile.with_suffix(".csv")
    if out_path.resolve() == args.binfile.resolve():
        print("error: refusing to overwrite the input file", file=sys.stderr)
        return 2

    return decode(args.binfile, out_path, args.raw_only)


if __name__ == "__main__":
    raise SystemExit(main())
