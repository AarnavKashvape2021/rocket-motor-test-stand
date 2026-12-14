# CaptureStore: turns the files the stand sends after a burn into a saved, analysed test.
#
# Each capture gets its own folder, Documents/ARROW/tests/<date>_<time>_BURST_nnnn/, with
# the stand's BURST_nnnn.bin and .json exactly as received, plus decoded.csv and, when
# asked, the .eng. Decoding follows esp32_firmware/burst_format.h (current framing, STATUS
# byte on); pre-2026-11 captures need esp32_firmware/tools/decode_burst.py instead.
from __future__ import annotations

import json
import time
import zlib
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from . import analysis
from .protocol_v3 import defs
from .protocol_v3.fields import file_name

BURST_MAGIC = 0x46525241
FRAME_DTYPE = np.dtype([("magic", "<u4"), ("seq", "<u4"), ("t_us", "<u4"), ("count", "<u2"),
                        ("flags", "<u2"), ("s", "<i4", (1020,))])


def default_root() -> Path:
    return Path.home() / "Documents" / "ARROW" / "tests"


@dataclass
class Capture:
    number: int
    folder: Path
    meta: dict
    times: np.ndarray            # s since gate-on
    force: np.ndarray            # N
    result: dict | None          # analysis.run_full_analysis(), None if no burn was found
    verified: bool | None
    noise_before: float | None   # N rms, the pre-trigger with the radio on
    noise_quiet: float | None    # N rms, after T-0 and before thrust, radio silent


def decode(bin_bytes: bytes, meta: dict) -> tuple[np.ndarray, np.ndarray]:
    usable = len(bin_bytes) - len(bin_bytes) % FRAME_DTYPE.itemsize
    frames = np.frombuffer(bin_bytes[:usable], dtype=FRAME_DTYPE)
    frames = frames[frames["magic"] == BURST_MAGIC]
    if len(frames) == 0:
        return np.zeros(0), np.zeros(0)
    rate = float(meta.get("sample_rate_sps", 4800))
    fire = int(meta.get("fire_start_t_us", frames["t_us"][0]))
    tare = int(meta.get("tare_offset_counts", 0))
    scale = float(meta.get("scale_n_per_count", 2.1275e-5))
    times, counts = [], []
    for f in frames:
        n = int(f["count"])
        dt = ((int(f["t_us"]) - fire + 2**31) % 2**32 - 2**31) / 1e6   # wrap-safe
        times.append(dt + np.arange(n) / rate)
        counts.append(f["s"][:n].astype(np.int64))
    t = np.concatenate(times)
    return t, (np.concatenate(counts) - tare) * scale


def _rms(x: np.ndarray) -> float | None:
    return float(np.std(x, ddof=1)) if len(x) > 50 else None


def quiet_noise(times: np.ndarray, force: np.ndarray, result: dict | None) -> tuple:
    # Noise before T-0 (radio on) and from T-0 to just before thrust (radio silent).
    before = force[times < -0.05]
    end = times[result["burn_start_idx"]] - 0.2 if result else times[-1] if len(times) else 0
    quiet = force[(times > 0.05) & (times < end)]
    return _rms(before), _rms(quiet)


class CaptureStore:
    def __init__(self, root: Path | None = None) -> None:
        self.root = root or default_root()
        self._pending: dict[int, dict[int, tuple[bytes, bool | None]]] = {}
        self._csv_dest: dict[int, Path] = {}

    def expect_session_csv(self, session: int, folder: Path) -> None:
        # The next ARROW_<session>.csv to arrive belongs to the fire saved in folder.
        self._csv_dest[session] = folder

    def find(self, number: int, size: int | None = None, crc32: int = 0) -> Path | None:
        # A saved test folder holding this fire, or None. Matched on the .bin's size and CRC-32,
        # because a reformatted card starts its burst numbers again.
        name = file_name(defs.FileKind.BURST_BIN, number)
        if not self.root.is_dir():
            return None
        for folder in sorted(self.root.glob(f"*_BURST_{number:04d}"), reverse=True):
            path = folder / name
            if not path.is_file() or not path.with_suffix(".json").is_file():
                continue
            data = path.read_bytes()
            if size is not None and len(data) != size:
                continue
            if crc32 and (zlib.crc32(data) & 0xFFFFFFFF) != crc32:
                continue
            return folder
        return None

    def add_file(self, kind: int, number: int, data: bytes, verified: bool | None) -> Capture | None:
        # Returns the Capture once both the .bin and its .json have arrived.
        if kind == defs.FileKind.SESSION_CSV:
            dest = self._csv_dest.pop(number, self.root)
            dest.mkdir(parents=True, exist_ok=True)
            (dest / file_name(kind, number)).write_bytes(data)
            return None
        files = self._pending.setdefault(number, {})
        files[kind] = (data, verified)
        if defs.FileKind.BURST_BIN in files and defs.FileKind.BURST_JSON in files:
            del self._pending[number]
            return self._build(number, files)
        return None

    def _build(self, number: int, files: dict) -> Capture:
        bin_bytes, bin_ok = files[defs.FileKind.BURST_BIN]
        json_bytes, json_ok = files[defs.FileKind.BURST_JSON]
        meta = json.loads(json_bytes.decode("utf-8"))
        stamp = time.strftime("%Y-%m-%d_%H%M", time.localtime(meta.get("unix_time_s") or time.time()))
        folder = self.root / f"{stamp}_BURST_{number:04d}"
        folder.mkdir(parents=True, exist_ok=True)
        (folder / file_name(defs.FileKind.BURST_BIN, number)).write_bytes(bin_bytes)
        (folder / file_name(defs.FileKind.BURST_JSON, number)).write_bytes(json_bytes)
        return self._analyse(number, folder, meta, bin_bytes, bool(bin_ok) and json_ok is not False)

    def _analyse(self, number, folder, meta, bin_bytes, verified) -> Capture:
        times, force = decode(bin_bytes, meta)
        result = None
        if len(times) > 100 and float(np.max(force)) > 20.0:
            result = analysis.run_full_analysis(times, force)
        before, quiet = quiet_noise(times, force, result)
        with open(folder / "decoded.csv", "w", encoding="utf-8") as fh:
            fh.write("t_s,force_n\n")
            fh.writelines(f"{t:.6f},{f:.3f}\n" for t, f in zip(times, force))
        return Capture(number, folder, meta, times, force, result, verified, before, quiet)

    def open_folder(self, folder: Path, verified: bool | None = None) -> Capture:
        # Re-open a saved test folder (Results > Open, or a fire already on this laptop).
        bins = sorted(folder.glob("BURST_*.bin"))
        if not bins:
            raise FileNotFoundError(f"no BURST_*.bin in {folder}")
        meta = json.loads(bins[0].with_suffix(".json").read_text(encoding="utf-8"))
        number = int(bins[0].stem.split("_")[1])
        return self._analyse(number, folder, meta, bins[0].read_bytes(), verified)


def save_log(folder: Path, lines: list[str]) -> Path:
    path = folder / "events.log"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path
