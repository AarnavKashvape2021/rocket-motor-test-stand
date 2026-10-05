"""Protocol v3 authentication: PBKDF2 key, HMAC command MACs, ABORT nonce echo."""
import hashlib
import hmac

import pytest

from core.protocol_v3 import defs
from core.protocol_v3.crypto import compute_mac, derive_key, nonce_matches, sign_payload, verify_mac
from protocol_samples import (ARROW_KDF_KAT, NON_ASCII_PASSPHRASE_NFC, NON_ASCII_PASSPHRASE_NFD,
                              PBKDF2_KAT)

KEY = bytes.fromhex(ARROW_KDF_KAT[1])


def test_pbkdf2_known_answers_match_stdlib():
    for pw, salt, iters, dklen, dk in PBKDF2_KAT:
        assert hashlib.pbkdf2_hmac("sha256", pw.encode(), salt.encode(), iters, dklen).hex() == dk


def test_derive_key_known_answer():
    assert derive_key(ARROW_KDF_KAT[0]).hex() == ARROW_KDF_KAT[1]


def test_derive_key_normalises_unicode():
    assert derive_key(NON_ASCII_PASSPHRASE_NFD) == derive_key(NON_ASCII_PASSPHRASE_NFC)


def test_derive_key_rejects_empty():
    with pytest.raises(ValueError):
        derive_key("")


def test_mac_input_layout_is_type_seq_le16_payload():
    body = bytes(range(16))
    expect = hmac.new(KEY, b"\x46" + b"\x07\x00" + body, hashlib.sha256).digest()[:16]
    assert compute_mac(KEY, defs.MsgType.FIRE, 7, body) == expect


def test_sign_then_verify_and_every_tamper_fails():
    body = bytes(range(16)) + b"\x3c\x00"
    payload = sign_payload(KEY, defs.MsgType.ARM, 0xFFFF, body)
    assert len(payload) == len(body) + defs.MAC_LEN
    assert verify_mac(KEY, defs.MsgType.ARM, 0xFFFF, payload)
    assert not verify_mac(KEY, defs.MsgType.ARM, 0, payload)                 # seq
    assert not verify_mac(KEY, defs.MsgType.FIRE, 0xFFFF, payload)           # type
    assert not verify_mac(bytes(32), defs.MsgType.ARM, 0xFFFF, payload)      # key
    flipped = bytearray(payload)
    flipped[3] ^= 1
    assert not verify_mac(KEY, defs.MsgType.ARM, 0xFFFF, bytes(flipped))     # body
    flipped = bytearray(payload)
    flipped[-1] ^= 1
    assert not verify_mac(KEY, defs.MsgType.ARM, 0xFFFF, bytes(flipped))     # mac


def test_verify_mac_short_payload_is_false_not_error():
    assert verify_mac(KEY, defs.MsgType.FIRE, 1, b"") is False
    assert verify_mac(KEY, defs.MsgType.FIRE, 1, b"\x00" * 15) is False


def test_compute_mac_rejects_wrong_key_length():
    with pytest.raises(ValueError):
        compute_mac(b"\x00" * 31, 0x46, 0, b"")


def test_nonce_echo():
    n = bytes(range(16))
    assert nonce_matches(n, n)
    assert not nonce_matches(n, bytes(16))
    assert not nonce_matches(None, n)
    assert not nonce_matches(n, n[:15])
