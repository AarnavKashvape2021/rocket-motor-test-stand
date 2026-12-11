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
            size += gen_protocol.FIELD_SIZES[msg["tail"]["kind"]] * msg["tail"]["max"]
        assert size <= spec["constants"]["MAX_PAYLOAD"], msg["name"]


def test_defs_module_matches_spec():
    from core.protocol_v3 import defs
    assert defs.SYNC == b"\xaa\x55"
    assert defs.KDF_SALT == b"ARROW-psk-v3"
    assert defs.State.FAULT == 0xFF
    assert defs.MsgType.FIRE == 70
    assert defs.MESSAGES["FIRE"]["auth"] == "hmac"
    assert defs.MESSAGES["FIRE"]["fields"][-1] == ("mac", "bytes16")
    assert defs.MESSAGES["FILE_CHUNK"]["tail"]["max"] == 1015
    assert defs.MESSAGES["CLAIM_REQUEST"]["fields"] == ()


def test_wireless_link_constants_and_states():
    from core.protocol_v3 import defs
    assert defs.STATUS_HZ == 1
    for gone in ("TELEMETRY_RATE_HZ", "DATA_PACKETS_HZ", "DATA_SAMPLES_PER_PACKET"):
        assert not hasattr(defs, gone)
    assert (defs.QUIET_MAX_MS, defs.QUIET_RESUME_GRACE_MS) == (20000, 5000)
    assert (defs.FILE_CHUNK_MAX, defs.FILE_WINDOW, defs.PRETRIGGER_MS) == (1015, 8, 2000)
    assert (defs.State.WAIT_LINK, defs.State.INIT, defs.State.WARNING) == (5, 6, 7)
    assert defs.Reason.TRANSFER_ACTIVE == 9 and not hasattr(defs.Reason, "DOWNLOAD_ACTIVE")
    assert defs.StatusFlag.TRANSFER_ACTIVE == 6 and defs.StatusFlag.READY_TO_ARM == 11


def test_wireless_link_messages():
    from core.protocol_v3 import defs
    assert "DATA" not in defs.MESSAGES
    codes = {n: defs.MESSAGES[n]["type"] for n in defs.MESSAGES}
    assert codes["INIT_STEP"] == 0x07 and codes["FILE_INFO"] == 0x08 and codes["FILE_CHUNK"] == 0x09
    assert [codes[n] for n in ("RETRY_INIT", "REBOOT", "FILE_LIST", "FILE_READ", "SET_TIME")] == \
        [0x4B, 0x4C, 0x4D, 0x4E, 0x4F]
    chunk = defs.MESSAGES["FILE_CHUNK"]
    assert dict(chunk["tail"]) == {"name": "data", "kind": "u8", "count_field": "n", "max": 1015}
    hello = [f for f, _ in defs.MESSAGES["HELLO"]["fields"]]
    assert "telem_rate" not in hello
    assert {"state", "capture_s", "pretrigger_ms", "quiet_max_ms"} <= set(hello)


def test_file_chunk_at_max_fills_max_payload_exactly():
    from core.protocol_v3 import defs
    m = defs.MESSAGES["FILE_CHUNK"]
    fixed = sum(gen_protocol.FIELD_SIZES[k] for _, k in m["fields"])
    assert fixed + m["tail"]["max"] == defs.MAX_PAYLOAD
