"""Protocol v3 framing: [AA 55][ver][type][seq u16][len u16][payload][crc32].

CRC-32 (zlib) covers ver..end of payload. All integers little-endian.
decode_frame() is strict (one WebSocket message == one frame); FrameParser handles
byte streams (Bluetooth SPP) and resyncs on AA 55 after any error.
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass

from . import defs

_HDR = struct.Struct("<BBBBHH")   # sync0 sync1 ver type seq len
_CRC = struct.Struct("<I")


class FrameError(ValueError):
    """A frame failed validation. .reason: truncated|sync|version|length|trailing|crc."""

    def __init__(self, reason: str, detail: str = "") -> None:
        super().__init__(f"{reason}: {detail}" if detail else reason)
        self.reason = reason


@dataclass(frozen=True)
class Frame:
    type: int
    seq: int
    payload: bytes


@dataclass
class ParserStats:
    frames: int = 0
    crc_errors: int = 0
    length_errors: int = 0
    version_errors: int = 0
    resync_bytes: int = 0


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def encode_frame(msg_type: int, seq: int, payload: bytes) -> bytes:
    if len(payload) > defs.MAX_PAYLOAD:
        raise ValueError(f"payload {len(payload)} > {defs.MAX_PAYLOAD}")
    if not 0 <= msg_type <= 0xFF or not 0 <= seq <= 0xFFFF:
        raise ValueError("type or seq out of range")
    body = _HDR.pack(defs.SYNC0, defs.SYNC1, defs.VERSION, msg_type, seq, len(payload)) + payload
    return body + _CRC.pack(crc32(body[2:]))


def decode_frame(buf: bytes) -> Frame:
    if len(buf) < defs.HEADER_LEN + defs.CRC_LEN:
        raise FrameError("truncated")
    s0, s1, ver, msg_type, seq, n = _HDR.unpack_from(buf, 0)
    if (s0, s1) != (defs.SYNC0, defs.SYNC1):
        raise FrameError("sync")
    if ver != defs.VERSION:
        raise FrameError("version", str(ver))
    if n > defs.MAX_PAYLOAD:
        raise FrameError("length", str(n))
    end = defs.HEADER_LEN + n
    if len(buf) < end + defs.CRC_LEN:
        raise FrameError("truncated")
    if len(buf) > end + defs.CRC_LEN:
        raise FrameError("trailing")
    if _CRC.unpack_from(buf, end)[0] != crc32(bytes(buf[2:end])):
        raise FrameError("crc")
    return Frame(msg_type, seq, bytes(buf[defs.HEADER_LEN:end]))


class FrameParser:
    """Byte-stream parser. Never discards more than one byte on an error, so a valid frame
    that follows a corrupt one is always recovered."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self.stats = ParserStats()

    def feed(self, data: bytes) -> list[Frame]:
        self._buf += data
        out: list[Frame] = []
        while True:
            start = self._buf.find(defs.SYNC)
            if start < 0:
                keep = 1 if self._buf[-1:] == bytes([defs.SYNC0]) else 0
                self.stats.resync_bytes += len(self._buf) - keep
                del self._buf[:len(self._buf) - keep]
                return out
            if start:
                self.stats.resync_bytes += start
                del self._buf[:start]
            if len(self._buf) < defs.HEADER_LEN:
                return out
            _, _, ver, msg_type, seq, n = _HDR.unpack_from(self._buf, 0)
            if ver != defs.VERSION:
                self.stats.version_errors += 1
                self._drop_one()
                continue
            if n > defs.MAX_PAYLOAD:
                self.stats.length_errors += 1
                self._drop_one()
                continue
            end = defs.HEADER_LEN + n
            if len(self._buf) < end + defs.CRC_LEN:
                return out
            if _CRC.unpack_from(self._buf, end)[0] != crc32(bytes(self._buf[2:end])):
                self.stats.crc_errors += 1
                self._drop_one()
                continue
            out.append(Frame(msg_type, seq, bytes(self._buf[defs.HEADER_LEN:end])))
            self.stats.frames += 1
            del self._buf[:end + defs.CRC_LEN]

    def _drop_one(self) -> None:
        self.stats.resync_bytes += 1
        del self._buf[:1]
