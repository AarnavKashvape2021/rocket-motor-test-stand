# FileFetcher: windowed, resumable, CRC-checked download of a stand file.
import os
import zlib

import pytest

from core.link.files import FileFetcher
from core.protocol_v3 import defs


def _serve(fetcher, blob, now, drop=()):
    # Answer every request the fetcher makes at `now`, except offsets in `drop`.
    for off, length in fetcher.next_requests(now):
        if off in drop:
            continue
        assert fetcher.on_chunk(off, blob[off:off + length])


def test_whole_file_arrives_and_verifies():
    blob = os.urandom(270_336)
    f = FileFetcher(0, 56, len(blob), zlib.crc32(blob))
    now = 0
    while not f.done:
        _serve(f, blob, now)
        now += 10
    assert f.data() == blob and f.verified() is True and f.progress == 1.0


def test_a_crc_that_went_through_a_signed_int_still_verifies():
    # A CRC-32 at or above 0x80000000 arrived negative through a PyQt int signal and never
    # verified, so the app downloaded the file again forever (found 2026-12-12).
    blob = next(b for b in (os.urandom(4096) for _ in range(64)) if zlib.crc32(b) >= 0x80000000)
    signed = zlib.crc32(blob) - (1 << 32)
    f = FileFetcher(0, 4, len(blob), signed)
    now = 0
    while not f.done:
        _serve(f, blob, now)
        now += 10
    assert f.verified() is True


def test_window_limits_outstanding_requests():
    f = FileFetcher(0, 1, 100_000)
    first = f.next_requests(0)
    assert len(first) == defs.FILE_WINDOW
    assert f.next_requests(1) == []          # nothing new until something lands
    assert all(length == defs.FILE_CHUNK_MAX for _, length in first)


def test_lost_chunk_is_requested_again_after_timeout():
    blob = bytes(range(256)) * 20
    f = FileFetcher(1, 2, len(blob), zlib.crc32(blob), timeout_ms=100)
    _serve(f, blob, 0, drop={0})
    assert not f.done
    assert (0, defs.FILE_CHUNK_MAX) in f.next_requests(100)


def test_wrong_offset_or_length_is_ignored():
    f = FileFetcher(0, 1, 3000)
    reqs = f.next_requests(0)
    assert not f.on_chunk(7, b"x" * 10)                  # never asked for
    off, length = reqs[-1]
    assert not f.on_chunk(off, b"x" * (length - 1))      # short
    assert f.on_chunk(off, b"x" * length)


def test_crc_mismatch_is_reported():
    blob = b"abc" * 1000
    f = FileFetcher(0, 1, len(blob), zlib.crc32(blob) ^ 1)
    now = 0
    while not f.done:
        _serve(f, blob, now)
        now += 1
    assert f.verified() is False


def test_unknown_crc_and_empty_file():
    f = FileFetcher(2, 3, 0)
    assert f.done and f.next_requests(0) == [] and f.verified() is None


def test_gives_up_after_max_tries():
    f = FileFetcher(0, 1, 10, timeout_ms=10, max_tries=3)
    for t in range(0, 100, 10):
        f.next_requests(t)
    assert f.failed


def test_resume_after_reconnect():
    blob = os.urandom(5000)
    f = FileFetcher(0, 1, len(blob), zlib.crc32(blob))
    f.next_requests(0)            # all sent, none answered: the link dropped
    f.restart_inflight()
    _serve(f, blob, 5)
    assert f.done and f.verified()


def test_bad_parameters_rejected():
    with pytest.raises(ValueError):
        FileFetcher(0, 1, 10, chunk=defs.FILE_CHUNK_MAX + 1)
