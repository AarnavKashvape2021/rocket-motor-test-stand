"""Protocol v3 payload codec, driven by the generated layouts."""
import pytest

from core.protocol_v3 import defs
from core.protocol_v3.codec import CodecError, decode_payload, encode_payload, message_name
from protocol_samples import data_max_fields, sample_fields


@pytest.mark.parametrize("name", list(defs.MESSAGES))
def test_round_trip_every_message(name):
    fields = sample_fields(name)
    payload = encode_payload(name, fields)
    got_name, got = decode_payload(defs.MESSAGES[name]["type"], payload)
    assert got_name == name
    assert got == fields


def test_fixed_sizes_match_spec():
    assert len(encode_payload("STATUS", sample_fields("STATUS"))) == 46
    assert len(encode_payload("HELLO", sample_fields("HELLO"))) == 38
    assert encode_payload("CLAIM_REQUEST", {}) == b""


def test_data_max_is_exactly_max_payload():
    payload = encode_payload("DATA", data_max_fields())
    assert len(payload) == defs.MAX_PAYLOAD
    assert decode_payload(defs.MsgType.DATA, payload)[1] == data_max_fields()


def test_data_tail_count_mismatch_rejected():
    f = sample_fields("DATA")
    f["n"] = 3
    with pytest.raises(CodecError) as exc:
        encode_payload("DATA", f)
    assert exc.value.reason == "value"


def test_data_wrong_length_rejected():
    payload = encode_payload("DATA", sample_fields("DATA"))
    with pytest.raises(CodecError) as exc:
        decode_payload(defs.MsgType.DATA, payload[:-1])
    assert exc.value.reason == "length"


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
