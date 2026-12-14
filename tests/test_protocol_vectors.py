"""Golden vectors: freshness, and that the Python implementation agrees with them."""
import json
from pathlib import Path

import pytest

from core.protocol_v3.codec import decode_payload
from core.protocol_v3.crypto import derive_key, verify_mac
from core.protocol_v3.frame import FrameError, decode_frame

VECTORS = Path(__file__).resolve().parent / "vectors" / "protocol_v3.json"


def _load():
    return json.loads(VECTORS.read_text(encoding="utf-8"))


def test_vectors_are_current():
    import sys
    sys.path.insert(0, str(VECTORS.parent))
    import gen_vectors
    assert gen_vectors.main(["--check"]) == 0, "run: python tests/vectors/gen_vectors.py"


def test_frame_vectors_decode_to_their_fields():
    from core.protocol_v3 import defs
    for v in _load()["frames"]:
        frame = decode_frame(bytes.fromhex(v["frame_hex"]))
        assert (frame.type, frame.seq) == (v["type"], v["seq"])
        name, fields = decode_payload(frame.type, frame.payload)
        assert name == v["name"]
        for fname, kind in defs.MESSAGES[name]["fields"]:
            want = v["fields"][fname]
            got = fields[fname]
            assert (got.hex() if isinstance(got, bytes) else got) == want, f"{name}.{fname}"


def test_coverage_includes_every_type_seq_wrap_and_max_payload():
    from core.protocol_v3 import defs
    frames = _load()["frames"]
    assert {v["name"] for v in frames} == set(defs.MESSAGES)
    assert any(v["seq"] == 0xFFFF for v in frames)
    assert any(len(bytes.fromhex(v["payload_hex"])) == defs.MAX_PAYLOAD for v in frames)
    assert any(v["seq"] == 0xFFFF for v in _load()["auth"])


def test_auth_vectors_verify():
    for v in _load()["auth"]:
        assert verify_mac(bytes.fromhex(v["key_hex"]), v["type"], v["seq"], bytes.fromhex(v["payload_hex"]))


def test_kdf_vectors():
    for v in _load()["arrow_kdf"]:
        assert derive_key(v["passphrase"]).hex() == v["key_hex"]


@pytest.mark.parametrize("v", _load()["rejects"], ids=lambda v: v["why"])
def test_reject_vectors(v):
    with pytest.raises(FrameError) as exc:
        decode_frame(bytes.fromhex(v["frame_hex"]))
    assert exc.value.reason == v["why"]
