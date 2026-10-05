"""Protocol v3 authentication.

K   = PBKDF2-HMAC-SHA256(NFC(passphrase), "ARROW-psk-v3", 20000, 32)
mac = HMAC-SHA256(K, type || seq_le16 || payload_without_mac)[:16]
ABORT carries the session nonce and is checked by constant-time echo, not a MAC.
"""
from __future__ import annotations

import hashlib
import hmac
import unicodedata

from . import defs


def derive_key(passphrase: str) -> bytes:
    if not passphrase:
        raise ValueError("passphrase must not be empty")
    normalised = unicodedata.normalize("NFC", passphrase).encode("utf-8")
    return hashlib.pbkdf2_hmac("sha256", normalised, defs.KDF_SALT,
                               defs.KDF_ITERATIONS, defs.KDF_DKLEN)


def compute_mac(key: bytes, msg_type: int, seq: int, payload_without_mac: bytes) -> bytes:
    if len(key) != defs.KDF_DKLEN:
        raise ValueError(f"key must be {defs.KDF_DKLEN} bytes")
    msg = bytes([msg_type]) + seq.to_bytes(2, "little") + payload_without_mac
    return hmac.new(key, msg, hashlib.sha256).digest()[:defs.MAC_LEN]


def sign_payload(key: bytes, msg_type: int, seq: int, payload_without_mac: bytes) -> bytes:
    return payload_without_mac + compute_mac(key, msg_type, seq, payload_without_mac)


def verify_mac(key: bytes, msg_type: int, seq: int, payload: bytes) -> bool:
    if len(payload) < defs.MAC_LEN:
        return False
    body, mac = payload[:-defs.MAC_LEN], payload[-defs.MAC_LEN:]
    return hmac.compare_digest(mac, compute_mac(key, msg_type, seq, body))


def nonce_matches(expected: bytes | None, received: bytes) -> bool:
    if expected is None or len(expected) != defs.NONCE_LEN or len(received) != defs.NONCE_LEN:
        return False
    return hmac.compare_digest(expected, received)
