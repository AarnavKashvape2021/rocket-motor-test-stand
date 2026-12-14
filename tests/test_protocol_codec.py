"""Protocol v3 payload codec, driven by the generated layouts."""
import pytest

from core.protocol_v3 import defs
from core.protocol_v3.codec import CodecError, decode_payload, encode_payload, message_name
from protocol_samples import file_chunk_max_fields, sample_fields


@pytest.mark.parametrize("name", list(defs.MESSAGES))
def test_round_trip_every_message(name):
    fields = sample_fields(name)
    payload = encode_payload(name, fields)
    got_name, got = decode_payload(defs.MESSAGES[name]["type"], payload)
    assert got_name == name
    assert got == fields


def test_fixed_sizes_match_spec():
    assert len(encode_payload("STATUS", sample_fields("STATUS"))) == 95
    assert len(encode_payload("HELLO", sample_fields("HELLO"))) == 43
    assert encode_payload("CLAIM_REQUEST", {}) == b""


def test_file_chunk_max_is_exactly_max_payload():
    payload = encode_payload("FILE_CHUNK", file_chunk_max_fields())
    assert len(payload) == defs.MAX_PAYLOAD
    assert decode_payload(defs.MsgType.FILE_CHUNK, payload)[1] == file_chunk_max_fields()


def test_file_chunk_count_mismatch_and_overflow_rejected():
    f = file_chunk_max_fields()
    f["n"] = 3
    with pytest.raises(CodecError) as exc:
        encode_payload("FILE_CHUNK", f)
    assert exc.value.reason == "value"
    big = dict(file_chunk_max_fields(), n=1016, data=[0] * 1016)
    with pytest.raises(CodecError):
        encode_payload("FILE_CHUNK", big)


def test_file_chunk_wrong_length_rejected():
    payload = encode_payload("FILE_CHUNK", sample_fields("FILE_CHUNK"))
    for bad in (payload[:-1], payload + b"\x00"):
        with pytest.raises(CodecError) as exc:
            decode_payload(defs.MsgType.FILE_CHUNK, bad)
        assert exc.value.reason == "length"


def test_file_chunk_byte_values_out_of_range_rejected():
    f = dict(file_chunk_max_fields(), n=2, data=[0, 256])
    with pytest.raises(CodecError):
        encode_payload("FILE_CHUNK", f)


def test_status_and_hello_carry_the_wireless_fields():
    status = sample_fields("STATUS")
    _, got = decode_payload(defs.MsgType.STATUS, encode_payload("STATUS", status))
    for key in ("lc_mean", "lc_min", "lc_max", "init_pass_mask", "cont_state", "sd_free_mb", "heap_min"):
        assert got[key] == status[key]
    hello = sample_fields("HELLO")
    _, got = decode_payload(defs.MsgType.HELLO, encode_payload("HELLO", hello))
    assert got["quiet_max_ms"] == hello["quiet_max_ms"] and got["pretrigger_ms"] == hello["pretrigger_ms"]


@pytest.mark.parametrize("name", ["STATUS", "ARM", "CLAIM_REQUEST"])
def test_fixed_wrong_length_rejected(name):
    payload = encode_payload(name, sample_fields(name))
    with pytest.raises(CodecError) as exc:
        decode_payload(defs.MESSAGES[name]["type"], payload + b"\x00")
    assert exc.value.reason == "length"


def test_out_of_range_and_bad_bytes_rejected():
    with pytest.raises(CodecError):
        encode_payload("HEARTBEAT", {"client_ms": 2**32})
    with pytest.raises(CodecError):
        encode_payload("ABORT", {"nonce": b"\x00" * 15})
    with pytest.raises(CodecError):
        encode_payload("HEARTBEAT", {})


def test_unknown_type():
    with pytest.raises(CodecError) as exc:
        decode_payload(0x7F, b"")
    assert exc.value.reason == "unknown_type"
    assert message_name(defs.MsgType.FIRE) == "FIRE"
