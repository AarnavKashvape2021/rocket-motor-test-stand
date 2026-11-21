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

Captures recorded before the INTERFACE fix (7c0cc35, e.g. static fire 2) are misaligned:
the firmware had the ADS1262 status byte switched off but still decoded
[STATUS][D1..D4], so every stored sample is D2 D3 D4 X: the true code's low 24 bits
shifted up a byte, plus a trailing byte X. Their sidecar has no "ads_interface" field.
Recover them with:

    python decode_burst.py BURST_0005.bin --recover-misaligned

X is not undefined: while SCLK continues past the data, the ADS1262 repeats the data
bytes from the first one (datasheet SBAS661B 9.4.7, "Read Conversion Data"), so X is D1,
the true code's top byte. Each sample is the true code rotated left by one byte and is
rebuilt exactly, with no assumption about the signal: true = int8(X) << 24 | stored >>> 8.

The PGA-clip / reference-alarm frame flags from those builds were bits of D1, not STATUS.
They are not reported as alarms; instead they are checked against the rebuilt values as a
self-test of the recovery (every frame should match).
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

# Misaligned-capture recovery (see module docstring).
_WRAP = 1 << 24
_HALF = 1 << 23


def residue24(stored: int) -> int:
    """The true count's low 24 bits (D2 D3 D4) from a misaligned value, sign-extended.

    Only for the sidecar tare offset: that is an AVERAGE of misaligned reads, so its low
    byte is not D1 and reconstruct_misaligned() does not apply. The zero balance is well
    inside +/-2^23 counts, so the low 24 bits are the whole value.
    """
    r = (stored & 0xFFFFFFFF) >> 8
    return r - _WRAP if r >= _HALF else r


def reconstruct_misaligned(stored: int) -> int:
    """The exact signed count from one misaligned sample (D2 D3 D4 D1 -> D1 D2 D3 D4)."""
    u = stored & 0xFFFFFFFF
    d1 = u & 0xFF
    return ((d1 - 256 if d1 >= 128 else d1) << 24) | (u >> 8)


def _predicted_flags(samples) -> int:
    """The PGA/REF frame flags a misaligned build stored: bits of each sample's D1."""
    flags = 0
    for v in samples:
        d1 = (v >> 24) & 0xFF
        if d1 & 0x10:
            flags |= FLAG_REF_ALM
        if d1 & 0x0E:
            flags |= FLAG_PGA_CLIP
    return flags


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


def decode(bin_path: Path, out_path: Path, raw_only: bool,
           recover_misaligned: bool = False) -> int:
    meta, had_sidecar = load_metadata(bin_path)
    if not had_sidecar:
        print(f"warning: no sidecar {bin_path.with_suffix('.json').name}; "
              f"assuming {meta['sample_rate_sps']} SPS and the datasheet scale",
              file=sys.stderr)

    if recover_misaligned and "ads_interface" in meta:
        print(f"error: sidecar records ads_interface={meta['ads_interface']}, so this capture "
              f"was made after the framing fix; refusing --recover-misaligned",
              file=sys.stderr)
        return 2
    if had_sidecar and "ads_interface" not in meta and not recover_misaligned:
        print("warning: this capture predates the ADS1262 INTERFACE fix — its raw counts are "
              "misaligned by one byte. Re-run with --recover-misaligned.", file=sys.stderr)

    rate = float(meta["sample_rate_sps"])
    offset = int(meta["tare_offset_counts"])
    scale = float(meta["scale_n_per_count"])
    us_per_sample = 1_000_000.0 / rate

    if recover_misaligned:
        # The boot tare averaged misaligned reads too; it needs the same correction.
        offset = residue24(offset)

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
    flags_ok = 0                       # recovery self-check: stored flags == D1 bits
    flags_bad = 0
    first_bad_seq: int | None = None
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
            if recover_misaligned:
                samples = [reconstruct_misaligned(s) for s in samples]
                if _predicted_flags(samples) == flags & (FLAG_PGA_CLIP | FLAG_REF_ALM):
                    flags_ok += 1
                else:
                    flags_bad += 1
                    if first_bad_seq is None:
                        first_bad_seq = seq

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

    if recover_misaligned:
        print(f"  recovered misaligned capture: tare offset {offset} counts "
              f"(sidecar {int(meta['tare_offset_counts'])}); PGA/REF frame flags were D1 bits, "
              f"not STATUS, so they are not alarms", file=sys.stderr)
        print(f"  status flags match on {flags_ok}/{flags_ok + flags_bad} frames "
              f"(recovery self-check)", file=sys.stderr)
        if flags_bad:
            print(f"  !! status flags disagree on {flags_bad} frame(s), first seq "
                  f"{first_bad_seq}: check the curve there", file=sys.stderr)
        clip_frames = ref_alm_frames = 0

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
        print(f"  !! {clip_frames} frame(s) flagged PGA alarm — an ADC input was driven to "
              f"within 0.2 V of a rail, i.e. an open or shorted load-cell signal wire. At gain "
              f"32 the cell cannot overload the PGA, so this is a wiring fault, not high "
              f"thrust. Treat those frames as invalid.", file=sys.stderr)
    if ref_alm_frames:
        print(f"  !! {ref_alm_frames} frame(s) flagged REFERENCE ALARM — with the AVDD/AVSS "
              f"reference this cannot be excitation sag: either the status byte is misaligned "
              f"(framing) or the ADC's analog supply collapsed. Treat those frames as invalid.",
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
    ap.add_argument("--recover-misaligned", action="store_true",
                    help="recover a capture recorded before the INTERFACE fix "
                         "(sidecar without ads_interface), e.g. static fire 2")
    args = ap.parse_args()

    if not args.binfile.is_file():
        print(f"error: {args.binfile} not found", file=sys.stderr)
        return 2

    out_path = args.output or args.binfile.with_suffix(".csv")
    if out_path.resolve() == args.binfile.resolve():
        print("error: refusing to overwrite the input file", file=sys.stderr)
        return 2

    return decode(args.binfile, out_path, args.raw_only, args.recover_misaligned)


if __name__ == "__main__":
    raise SystemExit(main())
