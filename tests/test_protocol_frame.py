"""Protocol v3 framing: CRC, strict decode, stream resync."""
import struct

import pytest

from core.protocol_v3 import defs
from core.protocol_v3.frame import FrameError, FrameParser, crc32, decode_frame, encode_frame


def test_round_trip():
    f = encode_frame(defs.MsgType.HEARTBEAT, 513, b"\x01\x02\x03\x04")
    assert f[:4] == b"\xaa\x55\x03\x40"
    assert f[4:8] == struct.pack("<HH", 513, 4)
    frame = decode_frame(f)
    assert (frame.type, frame.seq, frame.payload) == (0x40, 513, b"\x01\x02\x03\x04")


def test_crc_covers_version_through_payload():
    f = encode_frame(0x40, 1, b"abcd")
    assert struct.unpack_from("<I", f, len(f) - 4)[0] == crc32(f[2:-4])


def test_seq_wraps_at_65535():
    assert decode_frame(encode_frame(0x40, 0xFFFF, b"")).seq == 0xFFFF
    with pytest.raises(ValueError):
        encode_frame(0x40, 0x10000, b"")


def test_max_payload_boundary():
    big = bytes(range(256)) * 4                       # exactly 1024
    assert decode_frame(encode_frame(0x03, 0, big)).payload == big
    with pytest.raises(ValueError):
        encode_frame(0x03, 0, big + b"\x00")


@pytest.mark.parametrize("mutate, reason", [
    (lambda f: f[:-1], "truncated"),
    (lambda f: f + b"\x00", "trailing"),
    (lambda f: b"\xab" + f[1:], "sync"),
    (lambda f: f[:2] + b"\x02" + f[3:], "version"),
    (lambda f: f[:-1] + bytes([f[-1] ^ 0x01]), "crc"),
    (lambda f: f[:6] + struct.pack("<H", 1025) + f[8:], "length"),
    (lambda f: f[:5], "truncated"),
])
def test_strict_decode_rejects(mutate, reason):
    good = encode_frame(0x02, 7, b"\x10" * 46)
    with pytest.raises(FrameError) as exc:
        decode_frame(mutate(good))
    assert exc.value.reason == reason


def test_any_single_bit_flip_is_detected():
    good = encode_frame(0x04, 9, b"\x01\x02\x03\x04\x05\x06\x07\x08\x09")
    for i in range(len(good)):
        bad = bytearray(good)
        bad[i] ^= 0x10
        with pytest.raises(FrameError):
            decode_frame(bytes(bad))


def test_parser_splits_concatenated_and_byte_fed_frames():
    a = encode_frame(0x40, 1, b"\x00\x00\x00\x01")
    b = encode_frame(0x41, 2, b"")
    p = FrameParser()
    assert [f.seq for f in p.feed(a + b)] == [1, 2]
    p2 = FrameParser()
    got = []
    for byte in a + b:
        got += p2.feed(bytes([byte]))
    assert [f.seq for f in got] == [1, 2]


def test_parser_resyncs_after_garbage_and_corruption():
    good = encode_frame(0x40, 5, b"\x01\x02\x03\x04")
    corrupt = bytearray(encode_frame(0x40, 4, b"\x09\x09\x09\x09"))
    corrupt[-1] ^= 0xFF
    p = FrameParser()
    frames = p.feed(b"\x00\x13\xaa\x00" + bytes(corrupt) + good)
    assert [f.seq for f in frames] == [5]
    assert p.stats.crc_errors == 1
    assert p.stats.resync_bytes > 0


def test_parser_keeps_split_sync_byte():
    good = encode_frame(0x40, 6, b"\x01\x02\x03\x04")
    p = FrameParser()
    assert p.feed(b"\x00\x00" + good[:1]) == []        # ends on 0xAA
    assert [f.seq for f in p.feed(good[1:])] == [6]


def test_parser_rejects_bad_version_and_length():
    p = FrameParser()
    bad_ver = bytearray(encode_frame(0x40, 1, b""))
    bad_ver[2] = 2
    bad_len = b"\xaa\x55\x03\x40\x00\x00" + struct.pack("<H", 2000)
    good = encode_frame(0x40, 2, b"")
    assert [f.seq for f in p.feed(bytes(bad_ver) + bad_len + good)] == [2]
    assert p.stats.version_errors == 1
    assert p.stats.length_errors == 1
