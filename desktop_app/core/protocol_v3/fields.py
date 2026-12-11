# Helpers for protocol v3 fields that need more than the generated layouts:
# stand file names, the packed continuity byte, init-mask bits and force scaling.
# The C++ twin is esp32_firmware/src/protocol/fields.h; both are checked against
# the same cases in tests/vectors/protocol_v3.json ("fields").
from __future__ import annotations

import re

from . import defs

_PREFIX = {defs.FileKind.BURST_BIN: ("BURST_", ".bin"),
           defs.FileKind.BURST_JSON: ("BURST_", ".json"),
           defs.FileKind.SESSION_CSV: ("ARROW_", ".csv")}
_NAME_RE = re.compile(r"(BURST|ARROW)_([0-9]{4,5})\.(bin|json|csv)")  # ASCII digits only
_KIND_BY_PARTS = {("BURST", "bin"): defs.FileKind.BURST_BIN,
                  ("BURST", "json"): defs.FileKind.BURST_JSON,
                  ("ARROW", "csv"): defs.FileKind.SESSION_CSV}
MAX_FILE_NUMBER = 0xFFFF


def file_name(kind: int, number: int) -> str:
    # Name of a stand file, e.g. (BURST_BIN, 55) -> "BURST_0055.bin".
    if kind not in _PREFIX:
        raise ValueError(f"unknown file kind {kind}")
    if not 0 <= number <= MAX_FILE_NUMBER:
        raise ValueError(f"file number {number} outside 0..{MAX_FILE_NUMBER}")
    prefix, suffix = _PREFIX[kind]
    return f"{prefix}{number:04d}{suffix}"


def parse_file_name(name: str) -> tuple[int, int] | None:
    # (kind, number) for a stand file name, None for anything else (paths included).
    m = _NAME_RE.fullmatch(name)
    if m is None:
        return None
    kind = _KIND_BY_PARTS.get((m.group(1), m.group(3)))
    number = int(m.group(2))
    if kind is None or number > MAX_FILE_NUMBER:
        return None
    return int(kind), number


def pack_cont_state(j9: int, j10: int) -> int:
    # Two ContState values in one byte: J9 in bits 0-1, J10 in bits 2-3.
    return (j9 & 0x3) | ((j10 & 0x3) << 2)


def unpack_cont_state(v: int) -> tuple[int, int]:
    return v & 0x3, (v >> 2) & 0x3


def init_bit(step: int) -> int:
    # Bit for an InitStep in STATUS.init_pass_mask / init_fail_mask.
    return 1 << (step - 1)


def force_n(raw: int, tare_offset: int, scale: float) -> float:
    # Raw ADC counts to newtons with the stand's tare and N/count scale.
    return (raw - tare_offset) * scale
