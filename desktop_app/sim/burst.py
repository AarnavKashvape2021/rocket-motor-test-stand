# Synthetic burst capture in the firmware's on-card format (esp32_firmware/burst_format.h):
# 4096-byte frames of [magic u32][seq u32][t_us u32][count u16][flags u16][1020 x i32].
from __future__ import annotations

import json
import math
import random
import struct
import zlib

BURST_MAGIC = 0x46525241
FRAME_BYTES = 4096
SAMPLES_PER_FRAME = 1020
_HDR = struct.Struct("<IIIHH")

# A J-class shaped curve (newtons) against time since ignition, loosely after static fire 2.
_PROFILE = [(0.00, 0.0), (0.05, 400.0), (0.11, 1383.0), (0.16, 1000.0), (0.25, 820.0),
            (0.40, 740.0), (0.60, 680.0), (0.80, 620.0), (0.95, 560.0), (1.03, 200.0),
            (1.10, 20.0), (1.20, 0.0)]


def thrust_n(t_s: float) -> float:
    if t_s <= 0.0 or t_s >= _PROFILE[-1][0]:
        return 0.0
    for (t0, f0), (t1, f1) in zip(_PROFILE, _PROFILE[1:]):
        if t0 <= t_s <= t1:
            return f0 + (f1 - f0) * (t_s - t0) / (t1 - t0)
    return 0.0


def make_burst(rate_sps: int, duration_s: float, first_t_us: int, fire_t_us: int,
               ignition_delay_s: float, tare: int, scale: float, noise_n: float = 0.5,
               seed: int = 1) -> bytes:
    # Raw counts (untared, as the stand stores them) for duration_s starting at first_t_us.
    rng = random.Random(seed)
    total = int(rate_sps * duration_s)
    out = bytearray()
    seq = 0
    for start in range(0, total, SAMPLES_PER_FRAME):
        count = min(SAMPLES_PER_FRAME, total - start)
        t_us = first_t_us + int(start * 1e6 / rate_sps)
        samples = []
        for i in range(start, start + count):
            t = (first_t_us + i * 1e6 / rate_sps - fire_t_us) / 1e6
            force = thrust_n(t - ignition_delay_s) + rng.gauss(0.0, noise_n)
            samples.append(tare + int(round(force / scale)))
        samples += [0] * (SAMPLES_PER_FRAME - count)
        out += _HDR.pack(BURST_MAGIC, seq, t_us & 0xFFFFFFFF, count, 0)
        out += struct.pack(f"<{SAMPLES_PER_FRAME}i", *samples)
        seq += 1
    return bytes(out)


def make_sidecar(session: int, burst_number: int, rate_sps: int, burst: bytes, first_t_us: int,
                 fire_t_us: int, pulse_ms: int, channels: int, tare: int, scale: float,
                 pulse_cut_us: int = 0, unix_s: int = 0) -> bytes:
    frames = len(burst) // FRAME_BYTES
    samples = sum(_HDR.unpack_from(burst, i * FRAME_BYTES)[3] for i in range(frames))
    meta = {
        "session": session, "burst": burst_number, "sample_rate_sps": rate_sps, "pga_gain": 32,
        "ads_interface": 4, "ads_inpmux": 35, "ads_refmux": 9, "vref_v": 5.0,
        "samples_per_frame": SAMPLES_PER_FRAME, "frame_bytes": FRAME_BYTES,
        "tare_offset_counts": tare, "scale_n_per_count": scale, "frames_written": frames,
        "samples_written": samples, "first_frame_t_us": first_t_us, "fire_start_t_us": fire_t_us,
        "gate_pulse_ms": pulse_ms, "fire_channels": channels, "pulse_cut_t_us": pulse_cut_us,
        "write_errors": 0, "bin_crc32": zlib.crc32(burst) & 0xFFFFFFFF, "unix_time_s": unix_s,
    }
    return (json.dumps(meta, indent=2) + "\n").encode()


def decode_burst(burst: bytes, rate_sps: int, tare: int, scale: float,
                 fire_t_us: int) -> tuple[list[float], list[float]]:
    # Time since gate-on (s) and force (N) for every stored sample.
    times, forces = [], []
    for i in range(len(burst) // FRAME_BYTES):
        magic, _seq, t_us, count, _flags = _HDR.unpack_from(burst, i * FRAME_BYTES)
        if magic != BURST_MAGIC:
            continue
        vals = struct.unpack_from(f"<{count}i", burst, i * FRAME_BYTES + _HDR.size)
        dt = (t_us - fire_t_us) / 1e6
        if dt < -2**31 / 1e6:        # micros() wrapped between frame and fire stamp
            dt += 2**32 / 1e6
        for j, v in enumerate(vals):
            times.append(dt + j / rate_sps)
            forces.append((v - tare) * scale)
    return times, forces


def noise_rms(values: list[float]) -> float:
    if len(values) < 2:
        return 0.0
    m = sum(values) / len(values)
    return math.sqrt(sum((v - m) ** 2 for v in values) / (len(values) - 1))
