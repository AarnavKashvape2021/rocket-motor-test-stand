# FileFetcher: pulls one stand file over the link in FILE_CHUNK_MAX-byte pieces.
#
# The app asks for up to FILE_WINDOW chunks at a time by offset. A chunk that does not
# arrive within timeout_ms is asked for again, so a lost frame or a dropped link only
# costs a retry, and after a reconnect restart_inflight() resumes from the gaps. The
# stand's copy on the SD card is never changed by any of this.
from __future__ import annotations

import zlib

from ..protocol_v3 import defs


class FileFetcher:
    def __init__(self, kind: int, number: int, size: int, crc32: int = 0,
                 chunk: int = defs.FILE_CHUNK_MAX, window: int = defs.FILE_WINDOW,
                 timeout_ms: int = 1500, max_tries: int = 8) -> None:
        if size < 0 or chunk <= 0 or chunk > defs.FILE_CHUNK_MAX or window <= 0:
            raise ValueError("bad fetch parameters")
        # Unsigned, whatever arrives: a CRC-32 that crossed a signed 32-bit boundary comes in
        # negative and would otherwise never verify.
        self.kind, self.number, self.size, self.crc32 = kind, number, size, crc32 & 0xFFFFFFFF
        self.chunk, self.window = chunk, window
        self.timeout_ms, self.max_tries = timeout_ms, max_tries
        self._buf = bytearray(size)
        self._missing = list(range(0, size, chunk))       # chunk offsets not yet held
        self._inflight: dict[int, tuple[int, int]] = {}   # offset -> (sent_ms, tries)
        self.failed = False

    def _length(self, offset: int) -> int:
        return min(self.chunk, self.size - offset)

    def next_requests(self, now_ms: int) -> list[tuple[int, int]]:
        # (offset, length) pairs to send now: timed-out ones first, then new ones.
        if self.failed or self.done:
            return []
        out: list[tuple[int, int]] = []
        for off, (sent, tries) in sorted(self._inflight.items()):
            if now_ms - sent >= self.timeout_ms:
                if tries >= self.max_tries:
                    self.failed = True
                    return []
                self._inflight[off] = (now_ms, tries + 1)
                out.append((off, self._length(off)))
        for off in self._missing:
            if len(self._inflight) >= self.window:
                break
            if off not in self._inflight:
                self._inflight[off] = (now_ms, 1)
                out.append((off, self._length(off)))
        return out

    def on_chunk(self, offset: int, data: bytes) -> bool:
        # Accept a chunk only if it is one we asked for and has the expected length.
        if offset not in self._inflight or len(data) != self._length(offset):
            return False
        self._buf[offset:offset + len(data)] = data
        del self._inflight[offset]
        self._missing.remove(offset)
        return True

    def restart_inflight(self) -> None:
        # After a reconnect: everything outstanding is asked for again at once.
        self._inflight.clear()

    @property
    def done(self) -> bool:
        return not self._missing

    @property
    def received(self) -> int:
        return self.size - sum(self._length(o) for o in self._missing)

    @property
    def progress(self) -> float:
        return 1.0 if self.size == 0 else self.received / self.size

    def data(self) -> bytes:
        if not self.done:
            raise RuntimeError("transfer not finished")
        return bytes(self._buf)

    def verified(self) -> bool | None:
        # True/False against the stand's CRC-32, or None when the stand did not send one.
        if not self.done:
            return False
        if self.crc32 == 0:
            return None
        return (zlib.crc32(self._buf) & 0xFFFFFFFF) == self.crc32
