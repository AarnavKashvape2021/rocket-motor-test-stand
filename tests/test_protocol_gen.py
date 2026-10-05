"""tools/gen_protocol.py: spec validation and generated-file freshness."""
import copy

import pytest

import gen_protocol


def test_generated_files_are_current():
    assert gen_protocol.main(["--check"]) == 0, "run: python tools/gen_protocol.py"


def test_stale_check_ignores_crlf():
    text = gen_protocol.render_python(gen_protocol.load_spec())
    assert gen_protocol.same_text(text.replace("\n", "\r\n"), text)
    assert not gen_protocol.same_text(text + "x", text)


def test_duplicate_type_rejected():
    spec = copy.deepcopy(gen_protocol.load_spec())
    spec["messages"][1]["type"] = spec["messages"][0]["type"]
    with pytest.raises(ValueError, match="duplicate message type"):
        gen_protocol.validate(spec)


def test_hmac_message_must_end_with_mac():
    spec = copy.deepcopy(gen_protocol.load_spec())
    fire = next(m for m in spec["messages"] if m["name"] == "FIRE")
    fire["fields"].reverse()
    with pytest.raises(ValueError, match="nonce"):
        gen_protocol.validate(spec)


def test_every_message_fits_max_payload():
    spec = gen_protocol.load_spec()
    for msg in spec["messages"]:
        size = gen_protocol.fixed_size(msg)
        if msg.get("tail"):
            size += 4 * msg["tail"]["max"]
        assert size <= spec["constants"]["MAX_PAYLOAD"], msg["name"]


def test_defs_module_matches_spec():
    from core.protocol_v3 import defs
    assert defs.SYNC == b"\xaa\x55"
    assert defs.KDF_SALT == b"ARROW-psk-v3"
    assert defs.State.FAULT == 0xFF
    assert defs.MsgType.FIRE == 70
    assert defs.MESSAGES["FIRE"]["auth"] == "hmac"
    assert defs.MESSAGES["FIRE"]["fields"][-1] == ("mac", "bytes16")
    assert defs.MESSAGES["DATA"]["tail"]["max"] == 253
    assert defs.MESSAGES["CLAIM_REQUEST"]["fields"] == ()
