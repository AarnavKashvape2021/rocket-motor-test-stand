"""Deterministic sample field values and RFC/stdlib known answers for protocol v3 tests.

Float samples are multiples of 0.125, so they are exact in float32 and compare
equal in every language after a round trip.
"""
from core.protocol_v3 import defs

TAIL_SAMPLE = [-1_090_000, -1, 0, 1, 2_147_483_647, -2_147_483_647]
TAIL_SAMPLE_U8 = [0, 1, 127, 128, 254, 255]


def _sample(kind: str, seed: int):
    if kind == "u8":
        return (seed * 37 + 1) & 0xFF
    if kind == "u16":
        return (seed * 4099 + 3) & 0xFFFF
    if kind == "u32":
        return (seed * 2654435761 + 7) & 0xFFFFFFFF
    if kind == "i32":
        return -((seed * 1000003 + 11) % 2_000_000_000)
    if kind == "f32":
        return (seed % 64 + 1) * 0.125
    n = 6 if kind == "bytes6" else 16
    return bytes((seed * 7 + j * 13) & 0xFF for j in range(n))


def sample_fields(name: str) -> dict:
    m = defs.MESSAGES[name]
    out = {f: _sample(k, m["type"] * 31 + i) for i, (f, k) in enumerate(m["fields"])}
    if m["tail"]:
        items = TAIL_SAMPLE_U8 if m["tail"]["kind"] == "u8" else TAIL_SAMPLE
        out[m["tail"]["count_field"]] = len(items)
        out[m["tail"]["name"]] = list(items)
    return out


def file_chunk_max_fields() -> dict:
    # A FILE_CHUNK of exactly MAX_PAYLOAD bytes (n = FILE_CHUNK_MAX = 1015).
    data = [(j * 7 + 3) & 0xFF for j in range(1015)]
    return {"kind": 0, "number": 55, "offset": 1_000_000, "n": len(data), "data": data}


# Known answers (computed with Python's stdlib; Task 5 re-asserts them at generation time).
CRC32_CHECK = ("313233343536373839", 0xCBF43926)            # "123456789"
SHA256_KAT = [
    ("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
    ("616263", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
    ("6162636462636465636465666465666765666768666768696768696a68696a6b"
     "696a6b6c6a6b6c6d6b6c6d6e6c6d6e6f6d6e6f706e6f7071",
     "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"),
]
HMAC_RFC4231 = [   # (key_hex, data_hex, mac_hex): cases 1, 2 and 6
    ("0b" * 20, b"Hi There".hex(),
     "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"),
    (b"Jefe".hex(), b"what do ya want for nothing?".hex(),
     "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"),
    ("aa" * 131, b"Test Using Larger Than Block-Size Key - Hash Key First".hex(),
     "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"),
]
PBKDF2_KAT = [   # (password, salt, iterations, dklen, dk_hex)
    ("password", "salt", 1, 32, "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b"),
    ("password", "salt", 2, 32, "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43"),
    ("password", "salt", 4096, 32, "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a"),
]
ARROW_KDF_KAT = ("correct horse battery staple",
                 "f1d40ed87566d303e2aca8bebcf3bc4e8c13bfa5a422a793d812a49901d476a6")
NON_ASCII_PASSPHRASE_NFC = "pässwörd-ÄRROW-✓"
NON_ASCII_PASSPHRASE_NFD = "pässwörd-ÄRROW-✓"
