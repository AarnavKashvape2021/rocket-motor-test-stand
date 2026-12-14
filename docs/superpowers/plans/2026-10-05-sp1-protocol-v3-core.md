# SP1: Protocol v3 core implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task by task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the protocol v3 layer (framing, CRC-32, message codecs, HMAC/nonce authentication, key derivation) once as a single definition, with byte-identical Python, C++ and JS implementations proven against shared golden vectors.

**Architecture:**
- **One source of truth:** `protocol/protocol_v3.json` holds the constants, enums and message layouts. `tools/gen_protocol.py` generates the Python, C++ and JS definition files from it.
- **Hand-written logic per language:** framing, codec, crypto.
- **Golden vectors:** generated from the Python implementation plus RFC known-answer values. Every language is tested against them.
- **One test command:** `python -m pytest tests` also compiles and runs the C++ host tests (`g++`) and the JS tests (`node --test`).

**Tech stack:**
- Python 3.11+ standard library (`zlib`, `hmac`, `hashlib`, `struct`, `unicodedata`)
- C++17, portable, with no Arduino or ESP-IDF includes; built with MinGW `g++` on the host and by `arduino-cli` for the ESP32
- Vanilla ES modules (no npm, no framework, no `crypto.subtle`), tested with Node 24 `node:test`

**Spec:** `docs/superpowers/specs/2026-10-05-arrow-remote-link-design.md` (§6 Protocol v3, §12 Secrets, §13 Testing).

## Global constraints

- **Frame:** `[0xAA 0x55][ver=3][type][seq u16][len u16][payload ≤1024][CRC-32]`. All multi-byte fields are little-endian.
- **CRC-32** is IEEE (reflected poly 0xEDB88320, init/xorout 0xFFFFFFFF, identical to Python `zlib.crc32`), computed over bytes `[2, 8+len)`.
- **MAC:** `mac = HMAC-SHA256(K, type ‖ seq_le16 ‖ payload_without_mac)[0:16]`. In HMAC-authenticated messages the MAC is always the last 16 payload bytes.
- **Key:** `K = PBKDF2-HMAC-SHA256(passphrase, salt="ARROW-psk-v3", iter=20000, dkLen=32)`. *Plan clarification:* the passphrase is NFC-normalised, then UTF-8 encoded, in every implementation.
- Nonces are 16 bytes. MACs and nonces are always compared in constant time.
- **State enum:** `IDLE=0, ARMED=1, COUNTDOWN=2, FIRING=3, POSTBURN=4, FAULT=0xFF`.
- **Message types and payloads:** exactly spec §6.3. *Plan clarification:* STATUS `flags` bit 8 = `PYRO_LOW_WARN`, which carries the §4 low-battery warning (below 10.5 V).
- **Units:** telemetry carries raw ADC counts. Clients convert to newtons with `cal_offset` / `cal_scale` from HELLO.
- **C++** lives in `esp32_firmware/src/protocol/` under `namespace arrow::v3`. It must compile cleanly with `-std=c++17 -Wall -Wextra -Werror` and must not include Arduino or ESP-IDF headers.
- **JS** lives in `esp32_firmware/web/` as ES modules, with no dependencies and no `crypto.subtle`.
- **Generated files** (`defs.py`, `protocol_v3_defs.h`, `protocol_v3_defs.js`, the vectors files) are committed and never hand-edited. Stale-checks compare with CRLF normalised to LF.
- `python -m pytest tests -q`, run from the repo root, is the single test entry point.
- Every commit message ends with the session's attribution trailer.

## Review focus

These are the inputs most likely to bite real use. Each line names the test that pins it and the task that owns it.

1. **Windows CRLF checkouts** of generated files must not make the stale-check fail. Pinned in Task 1 (`test_stale_check_ignores_crlf`) and Task 5.
2. **Sequence numbers wrapping at 65535 → 0** must frame, decode and MAC correctly. Pinned by the `seq=65535` frame and auth vectors (Task 5), consumed by Tasks 2, 4, 7 and 9.
3. **A non-ASCII or differently-normalised passphrase** (phone keyboards: NFD vs NFC) must give the same key in Python and JS. Pinned by the NFC/NFD `arrow_kdf` vectors (Task 5), checked in Tasks 4 and 9.
4. **A payload shorter than a MAC** passed to MAC verification must return false, never throw or read out of bounds. Pinned in Tasks 4, 7 and 9.
5. **A maximum-size payload (exactly 1024 bytes)** must round-trip, and 1025 must be rejected. Pinned by the DATA `n=253` vector and the `length` reject vector (Task 5), plus `test_max_payload_boundary` (Task 2).

---

### Task 1: Protocol definition, Python defs generator, test path setup

**Files:**
- Create: `protocol/protocol_v3.json`
- Create: `tools/gen_protocol.py`
- Create: `desktop_app/core/protocol_v3/__init__.py`
- Create (generated): `desktop_app/core/protocol_v3/defs.py`
- Create: `tests/conftest.py`
- Test: `tests/test_protocol_gen.py`

**Interfaces:**
- Produces:
  - `tools/gen_protocol.py` exports `load_spec(path=SPEC_PATH) -> dict`, `validate(spec) -> None` (raises `ValueError`), `fixed_size(msg) -> int`, `all_enums(spec) -> dict[str, dict[str, int]]`, `same_text(a, b) -> bool`, `render_python(spec) -> str`, `OUTPUTS: dict[Path, Callable]` and `main(argv=None) -> int`. `--check` exits 1 when a file is stale.
  - `core.protocol_v3.defs` exports:
    - constants `VERSION`, `SYNC0`, `SYNC1`, `SYNC`, `HEADER_LEN`, `CRC_LEN`, `MAX_PAYLOAD`, `NONCE_LEN`, `MAC_LEN`, `KDF_ITERATIONS`, `KDF_DKLEN`, `KDF_SALT` (bytes), and the timing constants
    - `IntEnum` classes `State`, `StatusFlag`, `AckResult`, `Reason`, `Event`, `NoncePurpose`, `Role`, `MsgType`
    - `MESSAGES: dict[str, dict]` with keys `type`, `dir`, `fields` (a tuple of `(name, kind)`), `tail` (dict or `None`) and `auth` (`'hmac'`, `'echo'` or `None`)

- [ ] **Step 1: Create the working branch**

```bash
git checkout docs/remote-link-design
git checkout -b feat/protocol-v3
```

- [ ] **Step 2: Write the protocol definition** `protocol/protocol_v3.json`

```json
{
  "constants": {
    "VERSION": 3,
    "SYNC0": 170,
    "SYNC1": 85,
    "HEADER_LEN": 8,
    "CRC_LEN": 4,
    "MAX_PAYLOAD": 1024,
    "NONCE_LEN": 16,
    "MAC_LEN": 16,
    "KDF_ITERATIONS": 20000,
    "KDF_DKLEN": 32,
    "HEARTBEAT_MS": 200,
    "LINK_TIMEOUT_MS": 1500,
    "ACK_TIMEOUT_MS": 300,
    "ACK_RETRIES": 3,
    "STATUS_HZ": 10,
    "DATA_PACKETS_HZ": 20,
    "TELEMETRY_RATE_HZ": 1200,
    "DATA_SAMPLES_PER_PACKET": 60,
    "ARM_NONCE_TTL_MS": 10000,
    "MAX_CLIENTS": 3
  },
  "strings": {
    "KDF_SALT": "ARROW-psk-v3"
  },
  "enums": {
    "State": {"IDLE": 0, "ARMED": 1, "COUNTDOWN": 2, "FIRING": 3, "POSTBURN": 4, "FAULT": 255},
    "StatusFlag": {"KEY_ON": 0, "SD_OK": 1, "ADC_OK": 2, "BURST_WRITING": 3, "YOU_ARE_CONTROLLER": 4,
                   "CONTROLLER_PRESENT": 5, "DOWNLOAD_ACTIVE": 6, "FAULT": 7, "PYRO_LOW_WARN": 8},
    "AckResult": {"OK": 0, "REJECTED": 1, "BAD_AUTH": 2, "BAD_STATE": 3, "NOT_CONTROLLER": 4,
                  "BAD_NONCE": 5, "BAD_LENGTH": 6, "BUSY": 7, "FAULT": 8},
    "Reason": {"NONE": 0, "KEY_OFF": 1, "PYRO_LOW": 2, "LINK_LOST": 3, "WINDOW_EXPIRED": 4, "BUTTON": 5,
               "CLIENT_ABORT": 6, "ADC_FAULT": 7, "NONCE_EXPIRED": 8, "DOWNLOAD_ACTIVE": 9, "SELFTEST_FAIL": 10},
    "Event": {"ARMED": 1, "DISARMED": 2, "COUNTDOWN_START": 3, "WARNING": 4, "IGNITION": 5, "PULSE_END": 6,
              "BURST_CLOSED": 7, "POSTBURN_END": 8, "ABORT": 9, "FAULT": 10, "KEY_ON": 11, "KEY_OFF": 12,
              "CONTROLLER_CHANGED": 13},
    "NoncePurpose": {"CLAIM": 0, "ARM": 1},
    "Role": {"SPECTATOR": 0, "CONTROLLER": 1}
  },
  "messages": [
    {"name": "HELLO", "type": 1, "dir": "stand", "fields": [
      ["proto", "u8"], ["fw_build", "u32"], ["mac", "bytes6"], ["client_id", "u8"], ["role", "u8"],
      ["sample_rate", "u32"], ["telem_rate", "u16"], ["countdown_s", "u16"], ["warn_s", "u16"],
      ["arm_window_s", "u16"], ["pulse_ms", "u16"], ["postburn_s", "u16"], ["cal_offset", "i32"],
      ["cal_scale", "f32"], ["max_clients", "u8"]]},
    {"name": "STATUS", "type": 2, "dir": "stand", "fields": [
      ["uptime_ms", "u32"], ["state", "u8"], ["flags", "u16"], ["state_remaining_ms", "u32"],
      ["pyro_bus_mv", "u16"], ["adc_sps", "u32"], ["adc_chk_errs", "u32"], ["drdy_miss", "u32"],
      ["ring_drops", "u32"], ["pga_alm", "u32"], ["ref_alm", "u32"], ["rx_crc_errs", "u16"],
      ["rx_seq_gaps", "u16"], ["last_abort_reason", "u8"], ["echo_client_ms", "u32"]]},
    {"name": "DATA", "type": 3, "dir": "stand", "fields": [
      ["first_t_us", "u32"], ["sample_index", "u32"], ["decim", "u16"], ["n", "u16"]],
      "tail": {"name": "mean_raw", "kind": "i32", "count_field": "n", "max": 253}},
    {"name": "EVENT", "type": 4, "dir": "stand", "fields": [["t_us", "u32"], ["code", "u8"], ["arg", "i32"]]},
    {"name": "NONCE", "type": 5, "dir": "stand", "fields": [["purpose", "u8"], ["nonce", "bytes16"], ["expires_ms", "u16"]]},
    {"name": "ACK", "type": 6, "dir": "stand", "fields": [
      ["acked_seq", "u16"], ["acked_type", "u8"], ["result", "u8"], ["detail", "u8"]]},
    {"name": "HEARTBEAT", "type": 64, "dir": "client", "fields": [["client_ms", "u32"]]},
    {"name": "CLAIM_REQUEST", "type": 65, "dir": "client", "fields": []},
    {"name": "CLAIM", "type": 66, "dir": "client", "auth": "hmac", "fields": [["nonce", "bytes16"], ["mac", "bytes16"]]},
    {"name": "RELEASE", "type": 67, "dir": "client", "fields": []},
    {"name": "ARM_REQUEST", "type": 68, "dir": "client", "fields": []},
    {"name": "ARM", "type": 69, "dir": "client", "auth": "hmac", "fields": [
      ["nonce", "bytes16"], ["arm_window_s", "u16"], ["mac", "bytes16"]]},
    {"name": "FIRE", "type": 70, "dir": "client", "auth": "hmac", "fields": [["nonce", "bytes16"], ["mac", "bytes16"]]},
    {"name": "ABORT", "type": 71, "dir": "client", "auth": "echo", "fields": [["nonce", "bytes16"]]},
    {"name": "TARE", "type": 72, "dir": "client", "fields": []},
    {"name": "SET_CALIB", "type": 73, "dir": "client", "fields": [["offset", "i32"], ["scale", "f32"]]},
    {"name": "GET_STATUS", "type": 74, "dir": "client", "fields": []}
  ]
}
```

- [ ] **Step 3: Write `tests/conftest.py`** (path setup for every test)

```python
"""Make the desktop package, tools and test helpers importable from any test."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
for path in (ROOT / "desktop_app", ROOT / "tools", ROOT / "tests"):
    if str(path) not in sys.path:
        sys.path.insert(0, str(path))
```

- [ ] **Step 4: Write the failing tests** `tests/test_protocol_gen.py`

```python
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
```

- [ ] **Step 5: Run to verify it fails**

Run: `python -m pytest tests/test_protocol_gen.py -q`
Expected: collection error, `ModuleNotFoundError: No module named 'gen_protocol'`

- [ ] **Step 6: Write `tools/gen_protocol.py`**

```python
#!/usr/bin/env python3
"""Generate protocol v3 definitions for every implementation from protocol/protocol_v3.json.

    python tools/gen_protocol.py          # rewrite the generated files
    python tools/gen_protocol.py --check  # exit 1 if any generated file is stale

Never edit a generated file by hand: change protocol/protocol_v3.json and re-run.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Callable

ROOT = Path(__file__).resolve().parent.parent
SPEC_PATH = ROOT / "protocol" / "protocol_v3.json"
HEADER = "GENERATED by tools/gen_protocol.py from protocol/protocol_v3.json. Do not edit."

FIELD_SIZES = {"u8": 1, "u16": 2, "u32": 4, "i32": 4, "f32": 4, "bytes6": 6, "bytes16": 16}


def load_spec(path: Path = SPEC_PATH) -> dict:
    with path.open(encoding="utf-8") as fh:
        spec = json.load(fh)
    validate(spec)
    return spec


def fixed_size(msg: dict) -> int:
    return sum(FIELD_SIZES[kind] for _, kind in msg["fields"])


def validate(spec: dict) -> None:
    msgs = spec["messages"]
    types = [m["type"] for m in msgs]
    names = [m["name"] for m in msgs]
    if len(set(types)) != len(types):
        raise ValueError("duplicate message type code")
    if len(set(names)) != len(names):
        raise ValueError("duplicate message name")
    for m in msgs:
        for fname, kind in m["fields"]:
            if kind not in FIELD_SIZES:
                raise ValueError(f"{m['name']}.{fname}: unknown kind {kind!r}")
        size = fixed_size(m)
        tail = m.get("tail")
        if tail:
            if tail["count_field"] not in [f for f, _ in m["fields"]]:
                raise ValueError(f"{m['name']}: tail count_field {tail['count_field']!r} missing")
            size += FIELD_SIZES[tail["kind"]] * tail["max"]
        if size > spec["constants"]["MAX_PAYLOAD"]:
            raise ValueError(f"{m['name']}: can exceed MAX_PAYLOAD ({size} bytes)")
        auth = m.get("auth")
        if auth in ("hmac", "echo") and (not m["fields"] or m["fields"][0] != ["nonce", "bytes16"]):
            raise ValueError(f"{m['name']}: authenticated messages must start with nonce:bytes16")
        if auth == "hmac" and m["fields"][-1] != ["mac", "bytes16"]:
            raise ValueError(f"{m['name']}: hmac messages must end with mac:bytes16")


def all_enums(spec: dict) -> dict[str, dict[str, int]]:
    enums = dict(spec["enums"])
    enums["MsgType"] = {m["name"]: m["type"] for m in spec["messages"]}
    return enums


def same_text(a: str, b: str) -> bool:
    """Compare generated text ignoring CRLF vs LF (Windows checkouts convert line endings)."""
    return a.replace("\r\n", "\n") == b.replace("\r\n", "\n")


def render_python(spec: dict) -> str:
    lines = [f'"""{HEADER}"""', "from enum import IntEnum", ""]
    lines += [f"{k} = {v}" for k, v in spec["constants"].items()]
    lines.append("SYNC = bytes((SYNC0, SYNC1))")
    lines += [f"{k} = {v.encode('utf-8')!r}" for k, v in spec["strings"].items()]
    for name, members in all_enums(spec).items():
        lines += ["", "", f"class {name}(IntEnum):"]
        lines += [f"    {m} = {v}" for m, v in members.items()]
    lines += ["", "", "MESSAGES = {"]
    for m in spec["messages"]:
        items = ", ".join(f"({f!r}, {k!r})" for f, k in m["fields"])
        fields = f"({items},)" if len(m["fields"]) == 1 else f"({items})"
        tail = m.get("tail")
        tail_s = "None" if tail is None else (
            "{" + f"'name': {tail['name']!r}, 'kind': {tail['kind']!r}, "
            f"'count_field': {tail['count_field']!r}, 'max': {tail['max']}" + "}")
        lines.append(f"    {m['name']!r}: {{'type': {m['type']}, 'dir': {m['dir']!r}, "
                     f"'fields': {fields}, 'tail': {tail_s}, 'auth': {m.get('auth')!r}}},")
    lines.append("}")
    return "\n".join(lines) + "\n"


OUTPUTS: dict[Path, Callable[[dict], str]] = {
    ROOT / "desktop_app" / "core" / "protocol_v3" / "defs.py": render_python,
}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="fail if a generated file is stale")
    args = ap.parse_args(argv)
    spec = load_spec()
    stale = []
    for path, render in OUTPUTS.items():
        text = render(spec)
        current = path.read_text(encoding="utf-8") if path.exists() else None
        if current is not None and same_text(current, text):
            continue
        if args.check:
            stale.append(path)
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")
        print(f"wrote {path.relative_to(ROOT)}")
    for path in stale:
        print(f"STALE: {path.relative_to(ROOT)} (run: python tools/gen_protocol.py)", file=sys.stderr)
    return 1 if stale else 0


if __name__ == "__main__":
    raise SystemExit(main())
```

- [ ] **Step 7: Create the package and generate the defs**

`desktop_app/core/protocol_v3/__init__.py`:

```python
"""Protocol v3: framing, message codecs and authentication shared by the desktop app,
the stand simulator and the tools. defs.py is generated; see protocol/README.md."""
from . import defs
```

Run: `python tools/gen_protocol.py`
Expected: `wrote desktop_app/core/protocol_v3/defs.py`

- [ ] **Step 8: Run the tests**

Run: `python -m pytest tests/test_protocol_gen.py -q`
Expected: `6 passed`

- [ ] **Step 9: Commit**

```bash
git add protocol/protocol_v3.json tools/gen_protocol.py desktop_app/core/protocol_v3 tests/conftest.py tests/test_protocol_gen.py
git commit -m "feat(protocol): v3 definition + generated Python defs"
```

---

### Task 2: Python frame layer

**Files:**
- Create: `desktop_app/core/protocol_v3/frame.py`
- Modify: `desktop_app/core/protocol_v3/__init__.py` (append one import line)
- Test: `tests/test_protocol_frame.py`

**Interfaces:**
- Consumes: `core.protocol_v3.defs` (Task 1).
- Produces:
  - `crc32(data: bytes) -> int`
  - `encode_frame(msg_type: int, seq: int, payload: bytes) -> bytes`. Raises `ValueError` on out-of-range input.
  - `decode_frame(buf: bytes) -> Frame`. Strict: exactly one frame. Raises `FrameError`, whose `.reason` is one of `"truncated"`, `"sync"`, `"version"`, `"length"`, `"trailing"`, `"crc"`, checked in that order.
  - `Frame(type: int, seq: int, payload: bytes)`, a frozen dataclass.
  - `FrameParser`, with `.feed(data: bytes) -> list[Frame]` and `.stats: ParserStats` (`frames`, `crc_errors`, `length_errors`, `version_errors`, `resync_bytes`).

- [ ] **Step 1: Write the failing tests** `tests/test_protocol_frame.py`

```python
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
```

- [ ] **Step 2: Run to verify it fails**

Run: `python -m pytest tests/test_protocol_frame.py -q`
Expected: collection error, `ModuleNotFoundError: No module named 'core.protocol_v3.frame'`

- [ ] **Step 3: Write `desktop_app/core/protocol_v3/frame.py`**

```python
"""Protocol v3 framing: [AA 55][ver][type][seq u16][len u16][payload][crc32].

CRC-32 (zlib) covers ver..end of payload. All integers little-endian.
decode_frame() is strict (one WebSocket message == one frame); FrameParser handles
byte streams (Bluetooth SPP) and resyncs on AA 55 after any error.
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass

from . import defs

_HDR = struct.Struct("<BBBBHH")   # sync0 sync1 ver type seq len
_CRC = struct.Struct("<I")


class FrameError(ValueError):
    """A frame failed validation. .reason: truncated|sync|version|length|trailing|crc."""

    def __init__(self, reason: str, detail: str = "") -> None:
        super().__init__(f"{reason}: {detail}" if detail else reason)
        self.reason = reason


@dataclass(frozen=True)
class Frame:
    type: int
    seq: int
    payload: bytes


@dataclass
class ParserStats:
    frames: int = 0
    crc_errors: int = 0
    length_errors: int = 0
    version_errors: int = 0
    resync_bytes: int = 0


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def encode_frame(msg_type: int, seq: int, payload: bytes) -> bytes:
    if len(payload) > defs.MAX_PAYLOAD:
        raise ValueError(f"payload {len(payload)} > {defs.MAX_PAYLOAD}")
    if not 0 <= msg_type <= 0xFF or not 0 <= seq <= 0xFFFF:
        raise ValueError("type or seq out of range")
    body = _HDR.pack(defs.SYNC0, defs.SYNC1, defs.VERSION, msg_type, seq, len(payload)) + payload
    return body + _CRC.pack(crc32(body[2:]))


def decode_frame(buf: bytes) -> Frame:
    if len(buf) < defs.HEADER_LEN + defs.CRC_LEN:
        raise FrameError("truncated")
    s0, s1, ver, msg_type, seq, n = _HDR.unpack_from(buf, 0)
    if (s0, s1) != (defs.SYNC0, defs.SYNC1):
        raise FrameError("sync")
    if ver != defs.VERSION:
        raise FrameError("version", str(ver))
    if n > defs.MAX_PAYLOAD:
        raise FrameError("length", str(n))
    end = defs.HEADER_LEN + n
    if len(buf) < end + defs.CRC_LEN:
        raise FrameError("truncated")
    if len(buf) > end + defs.CRC_LEN:
        raise FrameError("trailing")
    if _CRC.unpack_from(buf, end)[0] != crc32(bytes(buf[2:end])):
        raise FrameError("crc")
    return Frame(msg_type, seq, bytes(buf[defs.HEADER_LEN:end]))


class FrameParser:
    """Byte-stream parser. Never discards more than one byte on an error, so a valid frame
    that follows a corrupt one is always recovered."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self.stats = ParserStats()

    def feed(self, data: bytes) -> list[Frame]:
        self._buf += data
        out: list[Frame] = []
        while True:
            start = self._buf.find(defs.SYNC)
            if start < 0:
                keep = 1 if self._buf[-1:] == bytes([defs.SYNC0]) else 0
                self.stats.resync_bytes += len(self._buf) - keep
                del self._buf[:len(self._buf) - keep]
                return out
            if start:
                self.stats.resync_bytes += start
                del self._buf[:start]
            if len(self._buf) < defs.HEADER_LEN:
                return out
            _, _, ver, msg_type, seq, n = _HDR.unpack_from(self._buf, 0)
            if ver != defs.VERSION:
                self.stats.version_errors += 1
                self._drop_one()
                continue
            if n > defs.MAX_PAYLOAD:
                self.stats.length_errors += 1
                self._drop_one()
                continue
            end = defs.HEADER_LEN + n
            if len(self._buf) < end + defs.CRC_LEN:
                return out
            if _CRC.unpack_from(self._buf, end)[0] != crc32(bytes(self._buf[2:end])):
                self.stats.crc_errors += 1
                self._drop_one()
                continue
            out.append(Frame(msg_type, seq, bytes(self._buf[defs.HEADER_LEN:end])))
            self.stats.frames += 1
            del self._buf[:end + defs.CRC_LEN]

    def _drop_one(self) -> None:
        self.stats.resync_bytes += 1
        del self._buf[:1]
```

Append to `desktop_app/core/protocol_v3/__init__.py`:

```python
from .frame import Frame, FrameError, FrameParser, ParserStats, crc32, decode_frame, encode_frame
```

- [ ] **Step 4: Run the tests**

Run: `python -m pytest tests/test_protocol_frame.py -q`
Expected: `16 passed`

- [ ] **Step 5: Commit**

```bash
git add desktop_app/core/protocol_v3/frame.py desktop_app/core/protocol_v3/__init__.py tests/test_protocol_frame.py
git commit -m "feat(protocol): v3 framing (CRC-32, strict decode, resyncing stream parser)"
```

---

### Task 3: Python message codec

**Files:**
- Create: `desktop_app/core/protocol_v3/codec.py`
- Create: `tests/protocol_samples.py`
- Modify: `desktop_app/core/protocol_v3/__init__.py` (append one import line)
- Test: `tests/test_protocol_codec.py`

**Interfaces:**
- Consumes: `defs.MESSAGES` (Task 1).
- Produces:
  - `encode_payload(name: str, fields: dict) -> bytes`
  - `decode_payload(msg_type: int, payload: bytes) -> tuple[str, dict]`
  - `message_name(msg_type: int) -> str`
  - `CodecError` with `.reason` in `{"unknown_type", "length", "value"}`. Bytes kinds decode to `bytes`; the DATA tail decodes to `list[int]`.
  - `tests/protocol_samples.py` exports `sample_fields(name: str) -> dict`, `data_max_fields() -> dict` and the known-answer constants used in Task 5.

- [ ] **Step 1: Write `tests/protocol_samples.py`** (deterministic test data and known answers)

```python
"""Deterministic sample field values and RFC/stdlib known answers for protocol v3 tests.

Float samples are multiples of 0.125, so they are exact in float32 and compare
equal in every language after a round trip.
"""
from core.protocol_v3 import defs

TAIL_SAMPLE = [-1_090_000, -1, 0, 1, 2_147_483_647, -2_147_483_647]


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
        out[m["tail"]["count_field"]] = len(TAIL_SAMPLE)
        out[m["tail"]["name"]] = list(TAIL_SAMPLE)
    return out


def data_max_fields() -> dict:
    """A DATA payload of exactly MAX_PAYLOAD bytes (n = 253)."""
    items = [(-1) ** j * j * 65537 for j in range(253)]
    return {"first_t_us": 1_000_000, "sample_index": 4_294_967_295, "decim": 32,
            "n": len(items), "mean_raw": items}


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
```

- [ ] **Step 2: Write the failing tests** `tests/test_protocol_codec.py`

```python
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
```

- [ ] **Step 3: Run to verify it fails**

Run: `python -m pytest tests/test_protocol_codec.py -q`
Expected: collection error, `ModuleNotFoundError: No module named 'core.protocol_v3.codec'`

- [ ] **Step 4: Write `desktop_app/core/protocol_v3/codec.py`**

```python
"""Encode/decode protocol v3 payloads from the generated layouts in defs.MESSAGES."""
from __future__ import annotations

import struct

from . import defs

_FMT = {"u8": "B", "u16": "H", "u32": "I", "i32": "i", "f32": "f", "bytes6": "6s", "bytes16": "16s"}
_BYTES = {"bytes6": 6, "bytes16": 16}
_BY_TYPE = {m["type"]: name for name, m in defs.MESSAGES.items()}
_STRUCTS = {name: struct.Struct("<" + "".join(_FMT[k] for _, k in m["fields"]))
            for name, m in defs.MESSAGES.items()}


class CodecError(ValueError):
    """Payload does not match its layout. .reason: unknown_type|length|value."""

    def __init__(self, reason: str, detail: str = "") -> None:
        super().__init__(f"{reason}: {detail}" if detail else reason)
        self.reason = reason


def message_name(msg_type: int) -> str:
    try:
        return _BY_TYPE[msg_type]
    except KeyError:
        raise CodecError("unknown_type", f"0x{msg_type:02X}") from None


def encode_payload(name: str, fields: dict) -> bytes:
    m = defs.MESSAGES[name]
    values = []
    for fname, kind in m["fields"]:
        if fname not in fields:
            raise CodecError("value", f"{name}: missing field {fname!r}")
        v = fields[fname]
        if kind in _BYTES and (not isinstance(v, (bytes, bytearray)) or len(v) != _BYTES[kind]):
            raise CodecError("value", f"{name}.{fname}: needs exactly {_BYTES[kind]} bytes")
        values.append(v)
    try:
        head = _STRUCTS[name].pack(*values)
    except struct.error as exc:
        raise CodecError("value", f"{name}: {exc}") from None
    tail = m["tail"]
    if tail is None:
        return head
    items = list(fields.get(tail["name"], ()))
    if len(items) != fields[tail["count_field"]] or len(items) > tail["max"]:
        raise CodecError("value", f"{name}: {len(items)} tail items, count field says "
                                  f"{fields[tail['count_field']]} (max {tail['max']})")
    try:
        return head + struct.pack(f"<{len(items)}{_FMT[tail['kind']]}", *items)
    except struct.error as exc:
        raise CodecError("value", f"{name}.{tail['name']}: {exc}") from None


def decode_payload(msg_type: int, payload: bytes) -> tuple[str, dict]:
    name = message_name(msg_type)
    m = defs.MESSAGES[name]
    st = _STRUCTS[name]
    tail = m["tail"]
    if tail is None:
        if len(payload) != st.size:
            raise CodecError("length", f"{name}: {len(payload)} bytes, expected {st.size}")
        return name, dict(zip((f for f, _ in m["fields"]), st.unpack(payload)))
    if len(payload) < st.size:
        raise CodecError("length", f"{name}: {len(payload)} bytes, header needs {st.size}")
    out = dict(zip((f for f, _ in m["fields"]), st.unpack_from(payload, 0)))
    count = out[tail["count_field"]]
    item = struct.calcsize("<" + _FMT[tail["kind"]])
    if count > tail["max"] or len(payload) != st.size + count * item:
        raise CodecError("length", f"{name}: {len(payload)} bytes for {count} tail items")
    out[tail["name"]] = list(struct.unpack_from(f"<{count}{_FMT[tail['kind']]}", payload, st.size))
    return name, out
```

Append to `desktop_app/core/protocol_v3/__init__.py`:

```python
from .codec import CodecError, decode_payload, encode_payload, message_name
```

- [ ] **Step 5: Run the tests**

Run: `python -m pytest tests/test_protocol_codec.py -q`
Expected: `26 passed` (17 messages + 9 other cases)

- [ ] **Step 6: Commit**

```bash
git add desktop_app/core/protocol_v3/codec.py desktop_app/core/protocol_v3/__init__.py tests/protocol_samples.py tests/test_protocol_codec.py
git commit -m "feat(protocol): v3 payload codec generated from the layout definitions"
```

---

### Task 4: Python authentication (KDF, MAC, nonce echo)

**Files:**
- Create: `desktop_app/core/protocol_v3/crypto.py`
- Modify: `desktop_app/core/protocol_v3/__init__.py` (append one import line)
- Test: `tests/test_protocol_crypto.py`

**Interfaces:**
- Consumes: `defs` (Task 1); `tests/protocol_samples.py` (Task 3).
- Produces:
  - `derive_key(passphrase: str) -> bytes`: NFC-normalised, 32 bytes. Raises `ValueError` on an empty passphrase.
  - `compute_mac(key: bytes, msg_type: int, seq: int, payload_without_mac: bytes) -> bytes`: 16 bytes.
  - `sign_payload(key, msg_type, seq, payload_without_mac) -> bytes`: the payload with the MAC appended.
  - `verify_mac(key, msg_type, seq, payload) -> bool`
  - `nonce_matches(expected: bytes | None, received: bytes) -> bool`

- [ ] **Step 1: Write the failing tests** `tests/test_protocol_crypto.py`

```python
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
```

- [ ] **Step 2: Run to verify it fails**

Run: `python -m pytest tests/test_protocol_crypto.py -q`
Expected: collection error, `ModuleNotFoundError: No module named 'core.protocol_v3.crypto'`

- [ ] **Step 3: Write `desktop_app/core/protocol_v3/crypto.py`**

```python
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
```

Append to `desktop_app/core/protocol_v3/__init__.py`:

```python
from .crypto import compute_mac, derive_key, nonce_matches, sign_payload, verify_mac
```

- [ ] **Step 4: Run the tests**

Run: `python -m pytest tests/test_protocol_crypto.py -q`
Expected: `9 passed`

- [ ] **Step 5: Commit**

```bash
git add desktop_app/core/protocol_v3/crypto.py desktop_app/core/protocol_v3/__init__.py tests/test_protocol_crypto.py
git commit -m "feat(protocol): v3 authentication (PBKDF2 key, HMAC MAC, nonce echo)"
```

---

### Task 5: Golden vectors

**Files:**
- Create: `tests/vectors/gen_vectors.py`
- Create (generated): `tests/vectors/protocol_v3.json`
- Test: `tests/test_protocol_vectors.py`

**Interfaces:**
- Consumes: Python `frame`, `codec` and `crypto` (Tasks 2–4); `protocol_samples` (Task 3).
- Produces:
  - `tests/vectors/protocol_v3.json` with top-level keys `crc32`, `sha256`, `hmac_sha256`, `pbkdf2_sha256`, `arrow_kdf`, `frames`, `auth` and `rejects`.
  - **Frame entries:** `{name, type, seq, fields, payload_hex, frame_hex}`. Bytes fields are hex strings, and the DATA tail is a list.
  - **Auth entries:** `{name, type, seq, key_hex, fields, mac_hex, payload_hex, frame_hex}`. `fields` excludes `mac`.
  - **Reject entries:** `{why, frame_hex}`, where `why` is one of `crc`, `version`, `length`, `sync`, `truncated`, `trailing`.
  - `gen_vectors.py` exports `build_vectors() -> dict`, an `OUTPUTS` dict and `main(argv=None) -> int`, which supports `--check`. Tasks 6, 7 and 9 extend `OUTPUTS`.

- [ ] **Step 1: Write the failing tests** `tests/test_protocol_vectors.py`

```python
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
```

- [ ] **Step 2: Run to verify it fails**

Run: `python -m pytest tests/test_protocol_vectors.py -q`
Expected: collection error (`FileNotFoundError` on `protocol_v3.json` from the parametrize loader)

- [ ] **Step 3: Write `tests/vectors/gen_vectors.py`**

```python
#!/usr/bin/env python3
"""Generate protocol v3 golden vectors shared by the Python, C++ and JS tests.

    python tests/vectors/gen_vectors.py          # rewrite
    python tests/vectors/gen_vectors.py --check  # exit 1 if stale

Known answers (CRC-32, SHA-256, RFC 4231 HMAC, PBKDF2) are re-checked against Python's
stdlib here, so a typo in tests/protocol_samples.py fails loudly at generation time.
"""
from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import struct
import sys
import zlib
from pathlib import Path
from typing import Callable

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
for p in (ROOT / "desktop_app", ROOT / "tests", ROOT / "tools"):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))

from core.protocol_v3 import defs                                        # noqa: E402
from core.protocol_v3.codec import encode_payload                        # noqa: E402
from core.protocol_v3.crypto import derive_key, sign_payload             # noqa: E402
from core.protocol_v3.frame import crc32, encode_frame                   # noqa: E402
from gen_protocol import same_text                                       # noqa: E402
import protocol_samples as S                                             # noqa: E402

GEN_HEADER = "GENERATED by tests/vectors/gen_vectors.py. Do not edit."


def _jsonable(fields: dict) -> dict:
    return {k: (v.hex() if isinstance(v, (bytes, bytearray)) else v) for k, v in fields.items()}


def _frame_vector(name: str, seq: int, fields: dict) -> dict:
    payload = encode_payload(name, fields)
    t = defs.MESSAGES[name]["type"]
    return {"name": name, "type": t, "seq": seq, "fields": _jsonable(fields),
            "payload_hex": payload.hex(), "frame_hex": encode_frame(t, seq, payload).hex()}


def _auth_vector(name: str, seq: int, key: bytes, fields: dict) -> dict:
    t = defs.MESSAGES[name]["type"]
    layout = [(f, k) for f, k in defs.MESSAGES[name]["fields"] if f != "mac"]
    body = b"".join(fields[f] if k.startswith("bytes") else struct.pack(
        {"u16": "<H", "u32": "<I"}[k], fields[f]) for f, k in layout)
    payload = sign_payload(key, t, seq, body)
    return {"name": name, "type": t, "seq": seq, "key_hex": key.hex(), "fields": _jsonable(fields),
            "mac_hex": payload[-defs.MAC_LEN:].hex(), "payload_hex": payload.hex(),
            "frame_hex": encode_frame(t, seq, payload).hex()}


def _rejects() -> list[dict]:
    good = encode_frame(defs.MsgType.STATUS, 7, encode_payload("STATUS", S.sample_fields("STATUS")))
    bad_crc = good[:-1] + bytes([good[-1] ^ 0x01])
    ver = bytearray(good)
    ver[2] = 2
    ver[-4:] = struct.pack("<I", crc32(bytes(ver[2:-4])))
    big = b"\xaa\x55\x03\x03\x00\x00" + struct.pack("<H", 1025) + bytes(1025)
    big += struct.pack("<I", crc32(big[2:]))
    return [
        {"why": "crc", "frame_hex": bad_crc.hex()},
        {"why": "version", "frame_hex": bytes(ver).hex()},
        {"why": "length", "frame_hex": big.hex()},
        {"why": "sync", "frame_hex": (b"\xab" + good[1:]).hex()},
        {"why": "truncated", "frame_hex": good[:-1].hex()},
        {"why": "trailing", "frame_hex": (good + b"\x00").hex()},
    ]


def build_vectors() -> dict:
    data_hex, crc = S.CRC32_CHECK
    assert zlib.crc32(bytes.fromhex(data_hex)) == crc
    for d, h in S.SHA256_KAT:
        assert hashlib.sha256(bytes.fromhex(d)).hexdigest() == h
    for k, d, m in S.HMAC_RFC4231:
        assert hmac.new(bytes.fromhex(k), bytes.fromhex(d), hashlib.sha256).hexdigest() == m
    for pw, salt, it, dk, h in S.PBKDF2_KAT:
        assert hashlib.pbkdf2_hmac("sha256", pw.encode(), salt.encode(), it, dk).hex() == h

    long_msg = bytes(i % 251 for i in range(1000))   # multi-block with a partial final block
    key = bytes.fromhex(S.ARROW_KDF_KAT[1])
    assert derive_key(S.ARROW_KDF_KAT[0]) == key

    frames = [_frame_vector(name, (i * 1000) % 65536, S.sample_fields(name))
              for i, name in enumerate(defs.MESSAGES)]
    frames.append(_frame_vector("DATA", 4242, S.data_max_fields()))
    frames.append(_frame_vector("HEARTBEAT", 0xFFFF, {"client_ms": 123456}))

    return {
        "generated_by": "tests/vectors/gen_vectors.py",
        "crc32": [{"data_hex": data_hex, "crc": crc}, {"data_hex": "", "crc": 0},
                  {"data_hex": long_msg.hex(), "crc": zlib.crc32(long_msg)}],
        "sha256": [{"data_hex": d, "digest_hex": h} for d, h in S.SHA256_KAT]
                  + [{"data_hex": long_msg.hex(), "digest_hex": hashlib.sha256(long_msg).hexdigest()}],
        "hmac_sha256": [{"key_hex": k, "data_hex": d, "mac_hex": m} for k, d, m in S.HMAC_RFC4231],
        "pbkdf2_sha256": [{"password": pw, "salt": salt, "iterations": it, "dklen": dk, "dk_hex": h}
                          for pw, salt, it, dk, h in S.PBKDF2_KAT],
        "arrow_kdf": [
            {"passphrase": S.ARROW_KDF_KAT[0], "key_hex": S.ARROW_KDF_KAT[1]},
            {"passphrase": S.NON_ASCII_PASSPHRASE_NFC, "key_hex": derive_key(S.NON_ASCII_PASSPHRASE_NFC).hex()},
            {"passphrase": S.NON_ASCII_PASSPHRASE_NFD, "key_hex": derive_key(S.NON_ASCII_PASSPHRASE_NFC).hex()},
        ],
        "frames": frames,
        "auth": [
            _auth_vector("CLAIM", 3, key, {"nonce": bytes(range(16))}),
            _auth_vector("ARM", 4, key, {"nonce": bytes(range(16, 32)), "arm_window_s": 60}),
            _auth_vector("FIRE", 5, key, {"nonce": bytes(range(16, 32))}),
            _auth_vector("FIRE", 0xFFFF, key, {"nonce": bytes(range(32, 48))}),
        ],
        "rejects": _rejects(),
    }


def render_json(v: dict) -> str:
    return json.dumps(v, indent=1) + "\n"


OUTPUTS: dict[Path, Callable[[dict], str]] = {
    HERE / "protocol_v3.json": render_json,
}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args(argv)
    vectors = build_vectors()
    stale = []
    for path, render in OUTPUTS.items():
        text = render(vectors)
        if path.exists() and same_text(path.read_text(encoding="utf-8"), text):
            continue
        if args.check:
            stale.append(path)
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")
        print(f"wrote {path.relative_to(ROOT)}")
    for path in stale:
        print(f"STALE: {path.relative_to(ROOT)} (run: python tests/vectors/gen_vectors.py)", file=sys.stderr)
    return 1 if stale else 0


if __name__ == "__main__":
    raise SystemExit(main())
```

- [ ] **Step 4: Generate the vectors**

Run: `python tests/vectors/gen_vectors.py`
Expected: `wrote tests/vectors/protocol_v3.json`

- [ ] **Step 5: Run the tests**

Run: `python -m pytest tests/test_protocol_vectors.py -q`
Expected: `11 passed` (5 tests + 6 reject cases)

- [ ] **Step 6: Commit**

```bash
git add tests/vectors tests/test_protocol_vectors.py
git commit -m "test(protocol): golden vectors shared by Python, C++ and JS"
```

---

### Task 6: C++ CRC-32, SHA-256, HMAC and the host test harness

**Files:**
- Create: `esp32_firmware/src/protocol/crc32.h`, `esp32_firmware/src/protocol/crc32.cpp`
- Create: `esp32_firmware/src/protocol/sha256.h`, `esp32_firmware/src/protocol/sha256.cpp`
- Create: `tests/firmware_host/test_util.h`, `tests/firmware_host/test_main.cpp`, `tests/firmware_host/test_crypto.cpp`
- Create (generated): `tests/firmware_host/vectors_crypto.h`
- Modify: `tests/vectors/gen_vectors.py` (add `render_cpp_crypto` and its `OUTPUTS` entry)
- Test: `tests/test_firmware_host.py`

**Interfaces:**
- Consumes: the `crc32`, `sha256` and `hmac_sha256` sections of `protocol_v3.json` (Task 5).
- Produces, in namespace `arrow::v3`:
  - `uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0)`: zlib-compatible; chain by passing the previous result.
  - `constexpr size_t SHA256_LEN = 32`
  - `class Sha256 { reset(); update(const uint8_t*, size_t); finish(uint8_t[32]); }`
  - `void sha256(const uint8_t*, size_t, uint8_t[32])`
  - `class HmacSha256 { HmacSha256(const uint8_t* key, size_t keyLen); update(...); finish(uint8_t[32]); }`
  - `void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen, uint8_t out[32])`
  - `bool constantTimeEqual(const uint8_t*, const uint8_t*, size_t)`
- Test harness: `tests/firmware_host/test_util.h` provides `CHECK(cond)` and `std::vector<uint8_t> unhex(const char*)`. `test_main.cpp` calls `runCryptoTests()`.

- [ ] **Step 1: Write the pytest wrapper** `tests/test_firmware_host.py`

```python
"""Compile and run the C++ protocol host tests with the system g++ (MinGW on Windows)."""
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
GXX = shutil.which("g++")
pytestmark = pytest.mark.skipif(GXX is None, reason="g++ not installed")


def test_firmware_protocol_host(tmp_path):
    exe = tmp_path / ("protocol_tests.exe" if sys.platform == "win32" else "protocol_tests")
    sources = sorted((ROOT / "esp32_firmware" / "src" / "protocol").glob("*.cpp"))
    sources += sorted((ROOT / "tests" / "firmware_host").glob("*.cpp"))
    cmd = [GXX, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
           "-I", str(ROOT / "esp32_firmware" / "src" / "protocol"),
           "-I", str(ROOT / "tests" / "firmware_host"),
           *map(str, sources), "-o", str(exe)]
    build = subprocess.run(cmd, capture_output=True, text=True)
    assert build.returncode == 0, build.stderr
    run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
    assert run.returncode == 0, run.stdout + run.stderr
```

- [ ] **Step 2: Write the harness and the crypto tests**

`tests/firmware_host/test_util.h`:

```cpp
#pragma once
#include <cstdint>
#include <cstdio>
#include <vector>

extern int g_checks;
extern int g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                        \
    } while (0)

std::vector<uint8_t> unhex(const char* hex);
```

`tests/firmware_host/test_main.cpp`:

```cpp
#include "test_util.h"

int g_checks = 0;
int g_failures = 0;

std::vector<uint8_t> unhex(const char* hex) {
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return 0;
    };
    std::vector<uint8_t> out;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) out.push_back((uint8_t)(nib(hex[i]) * 16 + nib(hex[i + 1])));
    return out;
}

void runCryptoTests();

int main() {
    runCryptoTests();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
```

`tests/firmware_host/test_crypto.cpp`:

```cpp
#include <cstring>

#include "crc32.h"
#include "sha256.h"
#include "test_util.h"
#include "vectors_crypto.h"

using namespace arrow::v3;

void runCryptoTests() {
    for (const auto& v : kCrcVectors) {
        const auto data = unhex(v.data_hex);
        CHECK(crc32(data.data(), data.size()) == v.crc);
        if (data.size() > 3) {   // chained over a split must equal one-shot
            const uint32_t part = crc32(data.data(), 3);
            CHECK(crc32(data.data() + 3, data.size() - 3, part) == v.crc);
        }
    }
    for (const auto& v : kShaVectors) {
        const auto data = unhex(v.data_hex);
        const auto want = unhex(v.digest_hex);
        uint8_t got[SHA256_LEN];
        sha256(data.data(), data.size(), got);
        CHECK(std::memcmp(got, want.data(), SHA256_LEN) == 0);
        Sha256 s;   // byte-at-a-time must match one-shot
        for (uint8_t b : data) s.update(&b, 1);
        s.finish(got);
        CHECK(std::memcmp(got, want.data(), SHA256_LEN) == 0);
    }
    for (const auto& v : kHmacVectors) {
        const auto key = unhex(v.key_hex);
        const auto data = unhex(v.data_hex);
        const auto want = unhex(v.mac_hex);
        uint8_t got[SHA256_LEN];
        hmacSha256(key.data(), key.size(), data.data(), data.size(), got);
        CHECK(std::memcmp(got, want.data(), SHA256_LEN) == 0);
    }
    const uint8_t a[4] = {1, 2, 3, 4};
    const uint8_t b[4] = {1, 2, 3, 5};
    CHECK(constantTimeEqual(a, a, 4));
    CHECK(!constantTimeEqual(a, b, 4));
}
```

- [ ] **Step 3: Add the C++ crypto-vector renderer** to `tests/vectors/gen_vectors.py`

Insert above `OUTPUTS`:

```python
def render_cpp_crypto(v: dict) -> str:
    lines = [f"// {GEN_HEADER}", "#pragma once", "#include <cstdint>", "",
             "struct CrcVector { const char* data_hex; uint32_t crc; };",
             "static const CrcVector kCrcVectors[] = {"]
    lines += [f'    {{"{c["data_hex"]}", 0x{c["crc"]:08X}u}},' for c in v["crc32"]]
    lines += ["};", "", "struct ShaVector { const char* data_hex; const char* digest_hex; };",
              "static const ShaVector kShaVectors[] = {"]
    lines += [f'    {{"{s["data_hex"]}", "{s["digest_hex"]}"}},' for s in v["sha256"]]
    lines += ["};", "", "struct HmacVector { const char* key_hex; const char* data_hex; const char* mac_hex; };",
              "static const HmacVector kHmacVectors[] = {"]
    lines += [f'    {{"{h["key_hex"]}", "{h["data_hex"]}", "{h["mac_hex"]}"}},' for h in v["hmac_sha256"]]
    lines += ["};", ""]
    return "\n".join(lines)
```

Add to `OUTPUTS`:

```python
    ROOT / "tests" / "firmware_host" / "vectors_crypto.h": render_cpp_crypto,
```

Run: `python tests/vectors/gen_vectors.py`
Expected: `wrote tests/firmware_host/vectors_crypto.h`

- [ ] **Step 4: Run to verify it fails**

Run: `python -m pytest tests/test_firmware_host.py -q`
Expected: FAIL; the assertion shows a g++ error `crc32.h: No such file or directory`

- [ ] **Step 5: Write the CRC-32 implementation**

`esp32_firmware/src/protocol/crc32.h`:

```cpp
#pragma once
// CRC-32/ISO-HDLC, identical to Python zlib.crc32: reflected poly 0xEDB88320,
// init and xorout 0xFFFFFFFF. Pass a previous return value as `crc` to continue.
// Portable C++17: no Arduino or ESP-IDF dependencies (host-tested).
#include <cstddef>
#include <cstdint>

namespace arrow {
namespace v3 {

uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0);

}  // namespace v3
}  // namespace arrow
```

`esp32_firmware/src/protocol/crc32.cpp`:

```cpp
#include "crc32.h"

namespace arrow {
namespace v3 {

namespace {
struct CrcTable {
    uint32_t v[256];
    constexpr CrcTable() : v() {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            v[i] = c;
        }
    }
};
constexpr CrcTable kTable{};
}  // namespace

uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc) {
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) crc = kTable.v[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

}  // namespace v3
}  // namespace arrow
```

- [ ] **Step 6: Write the SHA-256 / HMAC implementation**

`esp32_firmware/src/protocol/sha256.h`:

```cpp
#pragma once
// SHA-256 (FIPS 180-4) and HMAC-SHA256 (RFC 2104). Portable C++17, host-tested.
// Used for protocol v3 command MACs; at a few commands per second the software
// implementation costs nothing measurable on the ESP32.
#include <cstddef>
#include <cstdint>

namespace arrow {
namespace v3 {

constexpr size_t SHA256_LEN = 32;

class Sha256 {
public:
    Sha256() { reset(); }
    void reset();
    void update(const uint8_t* data, size_t len);
    void finish(uint8_t out[SHA256_LEN]);   // call reset() before reusing the object

private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t bufLen_;
    uint64_t total_;
};

void sha256(const uint8_t* data, size_t len, uint8_t out[SHA256_LEN]);

class HmacSha256 {
public:
    HmacSha256(const uint8_t* key, size_t keyLen);
    void update(const uint8_t* data, size_t len) { inner_.update(data, len); }
    void finish(uint8_t out[SHA256_LEN]);

private:
    Sha256 inner_;
    Sha256 outer_;
};

void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen,
                uint8_t out[SHA256_LEN]);

// Compares all `len` bytes regardless of where they differ.
bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len);

}  // namespace v3
}  // namespace arrow
```

`esp32_firmware/src/protocol/sha256.cpp`:

```cpp
#include "sha256.h"

#include <cstring>

namespace arrow {
namespace v3 {

namespace {
constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
}  // namespace

void Sha256::reset() {
    static const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::memcpy(h_, H0, sizeof h_);
    bufLen_ = 0;
    total_ = 0;
}

void Sha256::block(const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
               (uint32_t)p[4 * i + 2] << 8 | (uint32_t)p[4 * i + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ (~e & g);
        const uint32_t t1 = h + S1 + ch + K[i] + w[i];
        const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
}

void Sha256::update(const uint8_t* data, size_t len) {
    total_ += len;
    while (len > 0) {
        size_t take = 64 - bufLen_;
        if (take > len) take = len;
        std::memcpy(buf_ + bufLen_, data, take);
        bufLen_ += take;
        data += take;
        len -= take;
        if (bufLen_ == 64) {
            block(buf_);
            bufLen_ = 0;
        }
    }
}

void Sha256::finish(uint8_t out[SHA256_LEN]) {
    const uint64_t bits = total_ * 8;
    const uint8_t one = 0x80;
    const uint8_t zero = 0x00;
    update(&one, 1);
    while (bufLen_ != 56) update(&zero, 1);
    uint8_t len8[8];
    for (int i = 0; i < 8; ++i) len8[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(len8, 8);
    for (int i = 0; i < 8; ++i) {
        out[4 * i] = (uint8_t)(h_[i] >> 24);
        out[4 * i + 1] = (uint8_t)(h_[i] >> 16);
        out[4 * i + 2] = (uint8_t)(h_[i] >> 8);
        out[4 * i + 3] = (uint8_t)h_[i];
    }
}

void sha256(const uint8_t* data, size_t len, uint8_t out[SHA256_LEN]) {
    Sha256 s;
    s.update(data, len);
    s.finish(out);
}

HmacSha256::HmacSha256(const uint8_t* key, size_t keyLen) {
    uint8_t k[64] = {0};
    if (keyLen > 64) {
        sha256(key, keyLen, k);
    } else if (keyLen > 0) {
        std::memcpy(k, key, keyLen);
    }
    uint8_t pad[64];
    for (int i = 0; i < 64; ++i) pad[i] = (uint8_t)(k[i] ^ 0x36);
    inner_.update(pad, 64);
    for (int i = 0; i < 64; ++i) pad[i] = (uint8_t)(k[i] ^ 0x5c);
    outer_.update(pad, 64);
}

void HmacSha256::finish(uint8_t out[SHA256_LEN]) {
    uint8_t innerHash[SHA256_LEN];
    inner_.finish(innerHash);
    outer_.update(innerHash, SHA256_LEN);
    outer_.finish(out);
}

void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen,
                uint8_t out[SHA256_LEN]) {
    HmacSha256 h(key, keyLen);
    h.update(msg, msgLen);
    h.finish(out);
}

bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

}  // namespace v3
}  // namespace arrow
```

- [ ] **Step 7: Run the tests**

Run: `python -m pytest tests/test_firmware_host.py tests/test_protocol_vectors.py -q`
Expected: all passed (the host binary prints `N checks, 0 failures`)

- [ ] **Step 8: Commit**

```bash
git add esp32_firmware/src/protocol tests/firmware_host tests/test_firmware_host.py tests/vectors/gen_vectors.py
git commit -m "feat(firmware): portable CRC-32/SHA-256/HMAC with g++ host tests"
```

---

### Task 7: C++ generated codec, frame layer, auth, and an ESP32 compile check

**Files:**
- Modify: `tools/gen_protocol.py` (add `render_cpp` and its `OUTPUTS` entry)
- Create (generated): `esp32_firmware/src/protocol/protocol_v3_defs.h`
- Create: `esp32_firmware/src/protocol/frame.h`, `esp32_firmware/src/protocol/frame.cpp`
- Create: `esp32_firmware/src/protocol/auth.h`, `esp32_firmware/src/protocol/auth.cpp`
- Modify: `tests/vectors/gen_vectors.py` (add `render_cpp_frames` and its `OUTPUTS` entry)
- Create (generated): `tests/firmware_host/vectors_frames.h`
- Create: `tests/firmware_host/test_frames.cpp`
- Modify: `tests/firmware_host/test_main.cpp` (declare and call `runFrameTests()`)
- Test: the existing `tests/test_firmware_host.py` and `tests/test_protocol_gen.py`

**Interfaces:**
- Consumes: Task 6 primitives; vectors from Task 5.
- Produces, in `arrow::v3`:
  - Generated constants; enum namespaces `State::Value`, `StatusFlag::Value`, `AckResult::Value`, `Reason::Value`, `Event::Value`, `NoncePurpose::Value`, `Role::Value`, `MsgType::Value` (all `uint8_t`).
  - Wire helpers `put8/put16/put32/putI32/putF32` and `get8/get16/get32/getI32/getF32`.
  - Per message: `struct <Camel>Msg` (e.g. `StatusMsg`, `ClaimRequestMsg`), `<NAME>_FIXED_LEN`, `size_t encode(const XMsg&, uint8_t* out, size_t cap)` (0 on overflow) and `bool decode(const uint8_t* p, size_t len, XMsg&)`. The DATA tail is `int32_t mean_raw[253]` counted by `n`.
  - `frame.h`:
    - `MAX_FRAME_LEN`
    - `size_t encodeFrame(uint8_t type, uint16_t seq, const uint8_t* payload, size_t len, uint8_t* out, size_t cap)`
    - `enum class FrameStatus { OK, TRUNCATED, SYNC, VERSION, LENGTH, TRAILING, CRC }`
    - `struct FrameView { uint8_t type; uint16_t seq; const uint8_t* payload; uint16_t len; }`
    - `FrameStatus decodeFrame(const uint8_t*, size_t, FrameView&)`
    - `class FrameParser { bool feed(uint8_t byte, FrameView& out); const ParserStats& stats() const; }`
    - `struct ParserStats { uint32_t frames, crcErrors, lengthErrors, versionErrors, resyncBytes; }`
  - `auth.h`:
    - `KEY_LEN`
    - `void computeMac(const uint8_t key[32], uint8_t type, uint16_t seq, const uint8_t* payloadNoMac, size_t len, uint8_t mac[16])`
    - `bool verifyMac(const uint8_t key[32], uint8_t type, uint16_t seq, const uint8_t* payload, size_t len)`
    - `bool nonceMatches(const uint8_t* expected, const uint8_t* received)`

- [ ] **Step 1: Add the C++ renderer** to `tools/gen_protocol.py` (insert above `OUTPUTS`)

```python
CPP_TYPES = {"u8": "uint8_t", "u16": "uint16_t", "u32": "uint32_t", "i32": "int32_t", "f32": "float"}
CPP_PUT = {"u8": "put8", "u16": "put16", "u32": "put32", "i32": "putI32", "f32": "putF32"}
CPP_GET = {"u8": "get8", "u16": "get16", "u32": "get32", "i32": "getI32", "f32": "getF32"}
CPP_ARRAY = {"bytes6": 6, "bytes16": 16}

CPP_WIRE = """\
// Little-endian wire helpers, independent of host byte order.
inline void put8(uint8_t* p, uint8_t v) { p[0] = v; }
inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
inline void putI32(uint8_t* p, int32_t v) { put32(p, (uint32_t)v); }
inline void putF32(uint8_t* p, float v) { uint32_t u; std::memcpy(&u, &v, 4); put32(p, u); }
inline uint8_t get8(const uint8_t* p) { return p[0]; }
inline uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline int32_t getI32(const uint8_t* p) { return (int32_t)get32(p); }
inline float getF32(const uint8_t* p) { uint32_t u = get32(p); float f; std::memcpy(&f, &u, 4); return f; }
static_assert(sizeof(float) == 4, "f32 must be IEEE-754 single precision");
"""


def cpp_struct_name(name: str) -> str:
    return "".join(part.capitalize() for part in name.lower().split("_")) + "Msg"


def _render_cpp_message(m: dict) -> list[str]:
    cname, fixed, tail = cpp_struct_name(m["name"]), fixed_size(m), m.get("tail")
    L = [f"// {m['name']} = 0x{m['type']:02X} ({m['dir']} -> {'client' if m['dir'] == 'stand' else 'stand'})",
         f"constexpr size_t {m['name']}_FIXED_LEN = {fixed};"]
    if tail:
        L.append(f"constexpr size_t {m['name']}_MAX_{tail['name'].upper()} = {tail['max']};")
    L.append(f"struct {cname} {{")
    for f, k in m["fields"]:
        L.append(f"    uint8_t {f}[{CPP_ARRAY[k]}];" if k in CPP_ARRAY else f"    {CPP_TYPES[k]} {f};")
    if tail:
        L.append(f"    {CPP_TYPES[tail['kind']]} {tail['name']}[{tail['max']}];")
    L.append("};")
    # encode
    L.append(f"inline size_t encode(const {cname}& m, uint8_t* out, size_t cap) {{")
    if fixed == 0 and not tail:
        L += ["    (void)m; (void)out; (void)cap;", "    return 0;", "}"]
    else:
        if tail:
            item = FIELD_SIZES[tail["kind"]]
            L.append(f"    if (m.{tail['count_field']} > {tail['max']}) return 0;")
            L.append(f"    const size_t need = {fixed} + (size_t)m.{tail['count_field']} * {item};")
        else:
            L.append(f"    const size_t need = {fixed};")
        L.append("    if (cap < need) return 0;")
        off = 0
        for f, k in m["fields"]:
            L.append(f"    std::memcpy(out + {off}, m.{f}, {CPP_ARRAY[k]});" if k in CPP_ARRAY
                     else f"    {CPP_PUT[k]}(out + {off}, m.{f});")
            off += FIELD_SIZES[k]
        if tail:
            L.append(f"    for (size_t i = 0; i < m.{tail['count_field']}; ++i) "
                     f"{CPP_PUT[tail['kind']]}(out + {fixed} + i * {item}, m.{tail['name']}[i]);")
        L += ["    return need;", "}"]
    # decode
    L.append(f"inline bool decode(const uint8_t* p, size_t len, {cname}& m) {{")
    if fixed == 0 and not tail:
        L += ["    (void)p; (void)m;", "    return len == 0;", "}"]
    else:
        L.append(f"    if (len {'<' if tail else '!='} {fixed}) return false;")
        off = 0
        for f, k in m["fields"]:
            L.append(f"    std::memcpy(m.{f}, p + {off}, {CPP_ARRAY[k]});" if k in CPP_ARRAY
                     else f"    m.{f} = {CPP_GET[k]}(p + {off});")
            off += FIELD_SIZES[k]
        if tail:
            item = FIELD_SIZES[tail["kind"]]
            L.append(f"    if (m.{tail['count_field']} > {tail['max']} || "
                     f"len != {fixed} + (size_t)m.{tail['count_field']} * {item}) return false;")
            L.append(f"    for (size_t i = 0; i < m.{tail['count_field']}; ++i) "
                     f"m.{tail['name']}[i] = {CPP_GET[tail['kind']]}(p + {fixed} + i * {item});")
        L += ["    return true;", "}"]
    return L + [""]


def render_cpp(spec: dict) -> str:
    L = [f"// {HEADER}", "#pragma once", "#include <cstddef>", "#include <cstdint>", "#include <cstring>", "",
         "namespace arrow {", "namespace v3 {", ""]
    L += [f"constexpr uint32_t {k} = {v};" for k, v in spec["constants"].items()]
    L += [f'constexpr char {k}[] = "{v}";' for k, v in spec["strings"].items()]
    L.append("")
    for name, members in all_enums(spec).items():
        L += [f"namespace {name} {{", "enum Value : uint8_t {"]
        L += [f"    {m} = {v}," for m, v in members.items()]
        L += ["};", f"}}  // namespace {name}", ""]
    L += CPP_WIRE.splitlines() + [""]
    for m in spec["messages"]:
        L += _render_cpp_message(m)
    L += ["}  // namespace v3", "}  // namespace arrow", ""]
    return "\n".join(L)
```

Add to `OUTPUTS`:

```python
    ROOT / "esp32_firmware" / "src" / "protocol" / "protocol_v3_defs.h": render_cpp,
```

Run: `python tools/gen_protocol.py`
Expected: `wrote esp32_firmware/src/protocol/protocol_v3_defs.h`

- [ ] **Step 2: Add the C++ frame-vector renderer** to `tests/vectors/gen_vectors.py` (insert above `OUTPUTS`)

```python
def _cpp_literal(kind: str, value) -> str:
    if kind == "f32":
        return f"{float(value)!r}f"
    if kind == "i32":
        return f"(int32_t)({value})"
    return f"{value}u"


def _cpp_check_fn(index: int, v: dict) -> list[str]:
    from gen_protocol import CPP_ARRAY, cpp_struct_name
    m = defs.MESSAGES[v["name"]]
    L = [f"static bool check{index}(const uint8_t* p, size_t len) {{",
         f"    arrow::v3::{cpp_struct_name(v['name'])} m;",
         "    if (!arrow::v3::decode(p, len, m)) return false;",
         "    bool ok = true;"]
    for f, k in m["fields"]:
        if k in CPP_ARRAY:
            raw = bytes.fromhex(v["fields"][f])
            L.append(f"    static const uint8_t e_{f}[] = {{{', '.join(f'0x{b:02X}' for b in raw)}}};")
            L.append(f"    ok = ok && std::memcmp(m.{f}, e_{f}, sizeof e_{f}) == 0;")
        else:
            L.append(f"    ok = ok && m.{f} == {_cpp_literal(k, v['fields'][f])};")
    if m["tail"]:
        t = m["tail"]
        items = v["fields"][t["name"]]
        L.append(f"    static const int32_t e_tail[] = {{{', '.join(_cpp_literal('i32', x) for x in items)}}};")
        L.append(f"    for (size_t i = 0; i < m.{t['count_field']}; ++i) ok = ok && m.{t['name']}[i] == e_tail[i];")
    L += ["    static uint8_t buf[1024];",
          "    const size_t n = arrow::v3::encode(m, buf, sizeof buf);",
          "    ok = ok && n == len && (len == 0 || std::memcmp(buf, p, len) == 0);",
          "    return ok;", "}"]
    return L


def render_cpp_frames(v: dict) -> str:
    status = {"crc": "CRC", "version": "VERSION", "length": "LENGTH", "sync": "SYNC",
              "truncated": "TRUNCATED", "trailing": "TRAILING"}
    L = [f"// {GEN_HEADER}", "#pragma once", "#include <cstddef>", "#include <cstdint>", "#include <cstring>",
         '#include "frame.h"', '#include "protocol_v3_defs.h"', "", "namespace fv {"]
    for i, fv in enumerate(v["frames"]):
        L += _cpp_check_fn(i, fv)
    L += ["}  // namespace fv", "",
          "struct FrameVector { const char* name; uint8_t type; uint16_t seq; const char* frame_hex;",
          "                     const char* payload_hex; bool (*check)(const uint8_t*, size_t); };",
          "static const FrameVector kFrameVectors[] = {"]
    L += [f'    {{"{fv["name"]}", {fv["type"]}, {fv["seq"]}, "{fv["frame_hex"]}", "{fv["payload_hex"]}", fv::check{i}}},'
          for i, fv in enumerate(v["frames"])]
    L += ["};", "",
          "struct AuthVector { const char* name; uint8_t type; uint16_t seq; const char* key_hex; const char* payload_hex; };",
          "static const AuthVector kAuthVectors[] = {"]
    L += [f'    {{"{a["name"]}", {a["type"]}, {a["seq"]}, "{a["key_hex"]}", "{a["payload_hex"]}"}},' for a in v["auth"]]
    L += ["};", "",
          "struct RejectVector { const char* why; const char* frame_hex; arrow::v3::FrameStatus status; };",
          "static const RejectVector kRejectVectors[] = {"]
    L += [f'    {{"{r["why"]}", "{r["frame_hex"]}", arrow::v3::FrameStatus::{status[r["why"]]}}},' for r in v["rejects"]]
    L += ["};", ""]
    return "\n".join(L)
```

Add to `OUTPUTS`:

```python
    ROOT / "tests" / "firmware_host" / "vectors_frames.h": render_cpp_frames,
```

- [ ] **Step 3: Write the failing frame tests** `tests/firmware_host/test_frames.cpp`

```cpp
#include <cstring>
#include <vector>

#include "auth.h"
#include "frame.h"
#include "test_util.h"
#include "vectors_frames.h"

using namespace arrow::v3;

static const size_t kFrameCount = sizeof kFrameVectors / sizeof kFrameVectors[0];

void runFrameTests() {
    for (const auto& v : kFrameVectors) {
        const auto frame = unhex(v.frame_hex);
        const auto payload = unhex(v.payload_hex);
        FrameView view{};
        CHECK(decodeFrame(frame.data(), frame.size(), view) == FrameStatus::OK);
        CHECK(view.type == v.type && view.seq == v.seq && view.len == payload.size());
        CHECK(view.len == 0 || std::memcmp(view.payload, payload.data(), view.len) == 0);
        CHECK(v.check(payload.data(), payload.size()));
        if (!payload.empty()) CHECK(!v.check(payload.data(), payload.size() - 1));
        uint8_t out[MAX_FRAME_LEN];
        const size_t n = encodeFrame(v.type, v.seq, payload.data(), payload.size(), out, sizeof out);
        CHECK(n == frame.size() && std::memcmp(out, frame.data(), n) == 0);
        CHECK(encodeFrame(v.type, v.seq, payload.data(), payload.size(), out, frame.size() - 1) == 0);
    }
    for (const auto& v : kRejectVectors) {
        const auto frame = unhex(v.frame_hex);
        FrameView view{};
        CHECK(decodeFrame(frame.data(), frame.size(), view) == v.status);
    }
    for (const auto& v : kAuthVectors) {
        const auto key = unhex(v.key_hex);
        auto payload = unhex(v.payload_hex);
        CHECK(verifyMac(key.data(), v.type, v.seq, payload.data(), payload.size()));
        CHECK(!verifyMac(key.data(), v.type, (uint16_t)(v.seq + 1), payload.data(), payload.size()));
        CHECK(!verifyMac(key.data(), (uint8_t)(v.type ^ 1), v.seq, payload.data(), payload.size()));
        payload[0] ^= 0x01;
        CHECK(!verifyMac(key.data(), v.type, v.seq, payload.data(), payload.size()));
        payload[0] ^= 0x01;
        CHECK(!verifyMac(key.data(), v.type, v.seq, payload.data(), MAC_LEN - 1));
        CHECK(!verifyMac(key.data(), v.type, v.seq, payload.data(), 0));
    }
    const uint8_t n1[16] = {1};
    const uint8_t n2[16] = {2};
    CHECK(nonceMatches(n1, n1));
    CHECK(!nonceMatches(n1, n2));
    CHECK(!nonceMatches(nullptr, n1));

    // Stream: garbage, stream-meaningful rejects, then every valid frame, byte by byte.
    std::vector<uint8_t> stream = {0x00, 0xAA, 0x13, 0x55, 0xAA};
    for (const auto& v : kRejectVectors) {
        if (v.status == FrameStatus::TRUNCATED || v.status == FrameStatus::TRAILING) continue;
        const auto f = unhex(v.frame_hex);
        stream.insert(stream.end(), f.begin(), f.end());
    }
    for (const auto& v : kFrameVectors) {
        const auto f = unhex(v.frame_hex);
        stream.insert(stream.end(), f.begin(), f.end());
    }
    stream.insert(stream.end(), 16, 0x00);   // flush: feed() also drains leftover buffered bytes
    FrameParser parser;
    FrameView view{};
    size_t got = 0;
    for (uint8_t b : stream) {
        if (parser.feed(b, view)) {
            CHECK(got < kFrameCount);
            if (got < kFrameCount) CHECK(view.type == kFrameVectors[got].type && view.seq == kFrameVectors[got].seq);
            ++got;
        }
    }
    CHECK(got == kFrameCount);
    CHECK(parser.stats().crcErrors >= 1);
    CHECK(parser.stats().versionErrors >= 1);
    CHECK(parser.stats().lengthErrors >= 1);
}
```

Replace `tests/firmware_host/test_main.cpp`'s declaration and `main` with:

```cpp
void runCryptoTests();
void runFrameTests();

int main() {
    runCryptoTests();
    runFrameTests();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
```

Run: `python tests/vectors/gen_vectors.py && python -m pytest tests/test_firmware_host.py -q`
Expected: FAIL; g++ reports `frame.h: No such file or directory`

- [ ] **Step 4: Write `frame.h` / `frame.cpp`**

`esp32_firmware/src/protocol/frame.h`:

```cpp
#pragma once
// Protocol v3 framing: [AA 55][ver][type][seq u16][len u16][payload][crc32 LE],
// CRC-32 over ver..end of payload. Portable C++17 (host-tested).
#include <cstddef>
#include <cstdint>

#include "protocol_v3_defs.h"

namespace arrow {
namespace v3 {

constexpr size_t MAX_FRAME_LEN = HEADER_LEN + MAX_PAYLOAD + CRC_LEN;

// Writes one frame. Returns its length, or 0 if len > MAX_PAYLOAD or cap is too small.
size_t encodeFrame(uint8_t type, uint16_t seq, const uint8_t* payload, size_t len, uint8_t* out, size_t cap);

enum class FrameStatus : uint8_t { OK, TRUNCATED, SYNC, VERSION, LENGTH, TRAILING, CRC };

struct FrameView {
    uint8_t type;
    uint16_t seq;
    const uint8_t* payload;
    uint16_t len;
};

// Strict: buf must hold exactly one frame (one WebSocket message). Checks run in the
// order TRUNCATED, SYNC, VERSION, LENGTH, TRUNCATED, TRAILING, CRC (same as Python/JS).
FrameStatus decodeFrame(const uint8_t* buf, size_t len, FrameView& out);

struct ParserStats {
    uint32_t frames;
    uint32_t crcErrors;
    uint32_t lengthErrors;
    uint32_t versionErrors;
    uint32_t resyncBytes;
};

// Byte-stream parser (Bluetooth SPP). Never discards more than one byte on an error, so
// a valid frame following a corrupt one is always recovered. A returned FrameView points
// into the parser and is valid until the next feed().
class FrameParser {
public:
    bool feed(uint8_t byte, FrameView& out);
    const ParserStats& stats() const { return stats_; }

private:
    void dropOne();
    uint8_t buf_[MAX_FRAME_LEN] = {};
    size_t len_ = 0;
    size_t consume_ = 0;
    ParserStats stats_ = {};
};

}  // namespace v3
}  // namespace arrow
```

`esp32_firmware/src/protocol/frame.cpp`:

```cpp
#include "frame.h"

#include <cstring>

#include "crc32.h"

namespace arrow {
namespace v3 {

size_t encodeFrame(uint8_t type, uint16_t seq, const uint8_t* payload, size_t len, uint8_t* out, size_t cap) {
    if (len > MAX_PAYLOAD) return 0;
    const size_t total = HEADER_LEN + len + CRC_LEN;
    if (cap < total) return 0;
    out[0] = SYNC0;
    out[1] = SYNC1;
    out[2] = VERSION;
    out[3] = type;
    put16(out + 4, seq);
    put16(out + 6, (uint16_t)len);
    if (len) std::memcpy(out + HEADER_LEN, payload, len);
    put32(out + HEADER_LEN + len, crc32(out + 2, HEADER_LEN - 2 + len));
    return total;
}

FrameStatus decodeFrame(const uint8_t* buf, size_t len, FrameView& out) {
    if (len < HEADER_LEN + CRC_LEN) return FrameStatus::TRUNCATED;
    if (buf[0] != SYNC0 || buf[1] != SYNC1) return FrameStatus::SYNC;
    if (buf[2] != VERSION) return FrameStatus::VERSION;
    const uint16_t plen = get16(buf + 6);
    if (plen > MAX_PAYLOAD) return FrameStatus::LENGTH;
    const size_t total = HEADER_LEN + plen + CRC_LEN;
    if (len < total) return FrameStatus::TRUNCATED;
    if (len > total) return FrameStatus::TRAILING;
    if (get32(buf + HEADER_LEN + plen) != crc32(buf + 2, HEADER_LEN - 2 + plen)) return FrameStatus::CRC;
    out.type = buf[3];
    out.seq = get16(buf + 4);
    out.payload = buf + HEADER_LEN;
    out.len = plen;
    return FrameStatus::OK;
}

void FrameParser::dropOne() {
    std::memmove(buf_, buf_ + 1, len_ - 1);
    --len_;
    ++stats_.resyncBytes;
}

bool FrameParser::feed(uint8_t byte, FrameView& out) {
    if (consume_) {   // release the frame returned by the previous call
        std::memmove(buf_, buf_ + consume_, len_ - consume_);
        len_ -= consume_;
        consume_ = 0;
    }
    if (len_ == sizeof buf_) dropOne();   // unreachable with valid lengths; defensive
    buf_[len_++] = byte;
    for (;;) {
        size_t s = 0;
        while (s + 1 < len_ && !(buf_[s] == SYNC0 && buf_[s + 1] == SYNC1)) ++s;
        if (s + 1 >= len_) {   // no complete sync pair: keep a trailing 0xAA only
            const size_t keep = (len_ > 0 && buf_[len_ - 1] == SYNC0) ? 1 : 0;
            stats_.resyncBytes += (uint32_t)(len_ - keep);
            if (keep) buf_[0] = SYNC0;
            len_ = keep;
            return false;
        }
        if (s) {
            stats_.resyncBytes += (uint32_t)s;
            std::memmove(buf_, buf_ + s, len_ - s);
            len_ -= s;
        }
        if (len_ < HEADER_LEN) return false;
        if (buf_[2] != VERSION) {
            ++stats_.versionErrors;
            dropOne();
            continue;
        }
        const uint16_t plen = get16(buf_ + 6);
        if (plen > MAX_PAYLOAD) {
            ++stats_.lengthErrors;
            dropOne();
            continue;
        }
        const size_t total = HEADER_LEN + plen + CRC_LEN;
        if (len_ < total) return false;
        if (get32(buf_ + HEADER_LEN + plen) != crc32(buf_ + 2, HEADER_LEN - 2 + plen)) {
            ++stats_.crcErrors;
            dropOne();
            continue;
        }
        out.type = buf_[3];
        out.seq = get16(buf_ + 4);
        out.payload = buf_ + HEADER_LEN;
        out.len = plen;
        ++stats_.frames;
        consume_ = total;
        return true;
    }
}

}  // namespace v3
}  // namespace arrow
```

- [ ] **Step 5: Write `auth.h` / `auth.cpp`**

`esp32_firmware/src/protocol/auth.h`:

```cpp
#pragma once
// Protocol v3 command authentication.
//   mac = HMAC-SHA256(K, type || seq_le16 || payload_without_mac)[0:16]
// ABORT is checked by constant-time nonce echo, not a MAC.
#include <cstddef>
#include <cstdint>

#include "protocol_v3_defs.h"

namespace arrow {
namespace v3 {

constexpr size_t KEY_LEN = KDF_DKLEN;

void computeMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payloadNoMac,
                size_t len, uint8_t mac[MAC_LEN]);

// `payload` includes the trailing MAC. False (never a read past the buffer) if len < MAC_LEN.
bool verifyMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payload, size_t len);

// False if no session nonce is held (expected == nullptr).
bool nonceMatches(const uint8_t* expected, const uint8_t* received);

}  // namespace v3
}  // namespace arrow
```

`esp32_firmware/src/protocol/auth.cpp`:

```cpp
#include "auth.h"

#include <cstring>

#include "sha256.h"

namespace arrow {
namespace v3 {

void computeMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payloadNoMac,
                size_t len, uint8_t mac[MAC_LEN]) {
    HmacSha256 h(key, KEY_LEN);
    const uint8_t head[3] = {type, (uint8_t)seq, (uint8_t)(seq >> 8)};
    h.update(head, sizeof head);
    h.update(payloadNoMac, len);
    uint8_t full[SHA256_LEN];
    h.finish(full);
    std::memcpy(mac, full, MAC_LEN);
}

bool verifyMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payload, size_t len) {
    if (len < MAC_LEN) return false;
    uint8_t expect[MAC_LEN];
    computeMac(key, type, seq, payload, len - MAC_LEN, expect);
    return constantTimeEqual(expect, payload + len - MAC_LEN, MAC_LEN);
}

bool nonceMatches(const uint8_t* expected, const uint8_t* received) {
    if (expected == nullptr || received == nullptr) return false;
    return constantTimeEqual(expected, received, NONCE_LEN);
}

}  // namespace v3
}  // namespace arrow
```

- [ ] **Step 6: Run the tests**

Run: `python -m pytest tests/test_firmware_host.py tests/test_protocol_gen.py tests/test_protocol_vectors.py -q`
Expected: all passed

- [ ] **Step 7: Prove the library builds for the ESP32 target**

Run: `arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 --warnings default esp32_firmware`
Expected: `Sketch uses …` and exit 0. Arduino compiles `src/` recursively, so this catches name clashes with core macros.
If a generated enum member collides with a core macro, the compiler error names it. Fix it by renaming that member in `protocol/protocol_v3.json`, then regenerate everything and re-run all tests.

- [ ] **Step 8: Commit**

```bash
git add tools/gen_protocol.py esp32_firmware/src/protocol tests/vectors/gen_vectors.py tests/firmware_host
git commit -m "feat(firmware): generated v3 codec, frame layer, MAC/nonce auth (host + ESP32 build)"
```

---

### Task 8: JS crypto

**Files:**
- Create: `esp32_firmware/web/package.json`
- Create: `esp32_firmware/web/crypto.js`
- Create: `tests/web/crypto.test.mjs`
- Test: `tests/test_web_js.py`

**Interfaces:**
- Consumes: the `crc32`, `sha256`, `hmac_sha256` and `pbkdf2_sha256` vectors (Task 5).
- Produces: ES module `esp32_firmware/web/crypto.js` exporting:
  - `crc32(bytes, crc = 0) -> number` (unsigned)
  - `sha256(bytes) -> Uint8Array(32)`
  - `hmacSha256(key, msg) -> Uint8Array(32)`
  - `pbkdf2Sha256(password, salt, iterations, dkLen) -> Uint8Array`
  - `constantTimeEqual(a, b) -> boolean`
  - `utf8(str) -> Uint8Array`
  - `toHex(bytes) -> string`
  - `fromHex(hex) -> Uint8Array`

  All byte arguments are `Uint8Array`.

- [ ] **Step 1: Write the pytest wrapper** `tests/test_web_js.py`

```python
"""Run the browser-side JS tests with Node's built-in test runner."""
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
NODE = shutil.which("node")
pytestmark = pytest.mark.skipif(NODE is None, reason="node not installed")


def test_web_js():
    files = sorted(str(p) for p in (ROOT / "tests" / "web").glob("*.test.mjs"))
    assert files, "no JS tests found"
    run = subprocess.run([NODE, "--test", *files], cwd=ROOT, capture_output=True, text=True, timeout=300)
    assert run.returncode == 0, run.stdout + run.stderr
```

- [ ] **Step 2: Write the failing JS tests** `tests/web/crypto.test.mjs`

```js
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import {
  crc32, sha256, hmacSha256, pbkdf2Sha256, constantTimeEqual, utf8, toHex, fromHex,
} from "../../esp32_firmware/web/crypto.js";

const V = JSON.parse(readFileSync(new URL("../vectors/protocol_v3.json", import.meta.url), "utf8"));

test("crc32 matches zlib vectors", () => {
  for (const v of V.crc32) assert.equal(crc32(fromHex(v.data_hex)), v.crc);
});

test("crc32 chains over a split", () => {
  const data = fromHex(V.crc32[0].data_hex);
  assert.equal(crc32(data.subarray(3), crc32(data.subarray(0, 3))), V.crc32[0].crc);
});

test("sha256 vectors (incl. multi-block)", () => {
  for (const v of V.sha256) assert.equal(toHex(sha256(fromHex(v.data_hex))), v.digest_hex);
});

test("hmac-sha256 RFC 4231 vectors (incl. key longer than a block)", () => {
  for (const v of V.hmac_sha256) assert.equal(toHex(hmacSha256(fromHex(v.key_hex), fromHex(v.data_hex))), v.mac_hex);
});

test("pbkdf2-hmac-sha256 vectors", () => {
  for (const v of V.pbkdf2_sha256) {
    assert.equal(toHex(pbkdf2Sha256(utf8(v.password), utf8(v.salt), v.iterations, v.dklen)), v.dk_hex);
  }
});

test("constantTimeEqual", () => {
  assert.ok(constantTimeEqual(fromHex("01020304"), fromHex("01020304")));
  assert.ok(!constantTimeEqual(fromHex("01020304"), fromHex("01020305")));
  assert.ok(!constantTimeEqual(fromHex("0102"), fromHex("010203")));
});
```

Run: `python -m pytest tests/test_web_js.py -q`
Expected: FAIL with `Cannot find module …/esp32_firmware/web/crypto.js`

- [ ] **Step 3: Write `esp32_firmware/web/package.json`**

```json
{
  "private": true,
  "type": "module",
  "description": "ARROW browser dashboard, served by the stand. Plain ES modules; no dependencies, no build step."
}
```

- [ ] **Step 4: Write `esp32_firmware/web/crypto.js`**

```js
// crypto.js: CRC-32, SHA-256, HMAC-SHA256 and PBKDF2-HMAC-SHA256 in plain JS.
// The dashboard is served by the stand over http://, which is not a secure context,
// so phone browsers disable crypto.subtle. Nothing here may depend on it.

const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
    t[i] = c >>> 0;
  }
  return t;
})();

/** zlib-compatible CRC-32; pass a previous result as `crc` to continue. */
export function crc32(bytes, crc = 0) {
  crc = (~crc) >>> 0;
  for (let i = 0; i < bytes.length; i++) crc = CRC_TABLE[(crc ^ bytes[i]) & 0xFF] ^ (crc >>> 8);
  return (~crc) >>> 0;
}

const K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
]);

const rotr = (x, n) => (x >>> n) | (x << (32 - n));

function compress(h, w, block, off) {
  for (let i = 0; i < 16; i++) {
    const j = off + 4 * i;
    w[i] = (block[j] << 24) | (block[j + 1] << 16) | (block[j + 2] << 8) | block[j + 3];
  }
  for (let i = 16; i < 64; i++) {
    const s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >>> 3);
    const s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >>> 10);
    w[i] = (w[i - 16] + s0 + w[i - 7] + s1) | 0;
  }
  let a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
  for (let i = 0; i < 64; i++) {
    const S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    const ch = (e & f) ^ (~e & g);
    const t1 = (hh + S1 + ch + K[i] + w[i]) | 0;
    const S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    const maj = (a & b) ^ (a & c) ^ (b & c);
    const t2 = (S0 + maj) | 0;
    hh = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
  }
  h[0] = (h[0] + a) | 0; h[1] = (h[1] + b) | 0; h[2] = (h[2] + c) | 0; h[3] = (h[3] + d) | 0;
  h[4] = (h[4] + e) | 0; h[5] = (h[5] + f) | 0; h[6] = (h[6] + g) | 0; h[7] = (h[7] + hh) | 0;
}

export function sha256(bytes) {
  const h = new Int32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                            0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
  const w = new Int32Array(64);
  const n = bytes.length;
  const padded = new Uint8Array(((n + 9 + 63) >> 6) << 6);
  padded.set(bytes);
  padded[n] = 0x80;
  const dv = new DataView(padded.buffer);
  dv.setUint32(padded.length - 8, Math.floor(n / 0x20000000));   // high bits of bit length
  dv.setUint32(padded.length - 4, (n << 3) >>> 0);               // low 32 bits of bit length
  for (let off = 0; off < padded.length; off += 64) compress(h, w, padded, off);
  const out = new Uint8Array(32);
  const odv = new DataView(out.buffer);
  for (let i = 0; i < 8; i++) odv.setUint32(4 * i, h[i] >>> 0);
  return out;
}

export function hmacSha256(key, msg) {
  if (key.length > 64) key = sha256(key);
  const k = new Uint8Array(64);
  k.set(key);
  const inner = new Uint8Array(64 + msg.length);
  const outer = new Uint8Array(64 + 32);
  for (let i = 0; i < 64; i++) {
    inner[i] = k[i] ^ 0x36;
    outer[i] = k[i] ^ 0x5c;
  }
  inner.set(msg, 64);
  outer.set(sha256(inner), 64);
  return sha256(outer);
}

export function pbkdf2Sha256(password, salt, iterations, dkLen) {
  const blocks = Math.ceil(dkLen / 32);
  const out = new Uint8Array(blocks * 32);
  const saltBlock = new Uint8Array(salt.length + 4);
  saltBlock.set(salt);
  const sdv = new DataView(saltBlock.buffer);
  for (let b = 1; b <= blocks; b++) {
    sdv.setUint32(salt.length, b);
    let u = hmacSha256(password, saltBlock);
    const t = u.slice();
    for (let i = 1; i < iterations; i++) {
      u = hmacSha256(password, u);
      for (let j = 0; j < 32; j++) t[j] ^= u[j];
    }
    out.set(t, (b - 1) * 32);
  }
  return out.slice(0, dkLen);
}

export function constantTimeEqual(a, b) {
  if (a.length !== b.length) return false;
  let d = 0;
  for (let i = 0; i < a.length; i++) d |= a[i] ^ b[i];
  return d === 0;
}

export const utf8 = (s) => new TextEncoder().encode(s);

export const toHex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");

export function fromHex(hex) {
  const out = new Uint8Array(hex.length >> 1);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(hex.substr(2 * i, 2), 16);
  return out;
}
```

- [ ] **Step 5: Run the tests**

Run: `python -m pytest tests/test_web_js.py -q`
Expected: `1 passed` (Node reports 6 subtests passing)

- [ ] **Step 6: Commit**

```bash
git add esp32_firmware/web tests/web tests/test_web_js.py
git commit -m "feat(web): pure-JS CRC-32/SHA-256/HMAC/PBKDF2 for the http:// dashboard"
```

---

### Task 9: JS generated defs and the protocol module

**Files:**
- Modify: `tools/gen_protocol.py` (add `render_js` and its `OUTPUTS` entry)
- Create (generated): `esp32_firmware/web/protocol_v3_defs.js`
- Create: `esp32_firmware/web/protocol.js`
- Create: `tests/web/protocol.test.mjs`

**Interfaces:**
- Consumes: `crypto.js` (Task 8); vectors (Task 5).
- Produces: `esp32_firmware/web/protocol.js` exporting:
  - `encodeFrame(type, seq, payload) -> Uint8Array`
  - `decodeFrame(buf) -> {type, seq, payload}`. Throws `FrameError` (`.reason` uses the same strings as Python).
  - `encodePayload(name, fields) -> Uint8Array`
  - `decodePayload(type, payload) -> {name, fields}`. Throws `CodecError`.
  - `computeMac(key, type, seq, payloadNoMac) -> Uint8Array(16)`
  - `signPayload(key, type, seq, payloadNoMac) -> Uint8Array`
  - `verifyMac(key, type, seq, payload) -> boolean`
  - `nonceMatches(expected, received) -> boolean`
  - `deriveKey(passphrase) -> Uint8Array(32)`: NFC-normalised.

  Bytes fields are `Uint8Array`; the DATA tail is an `Array<number>`. `protocol_v3_defs.js` exports the constants, the frozen enum objects and `MESSAGES`.

- [ ] **Step 1: Add the JS renderer** to `tools/gen_protocol.py` (insert above `OUTPUTS`)

```python
def render_js(spec: dict) -> str:
    lines = [f"// {HEADER}", ""]
    lines += [f"export const {k} = {v};" for k, v in spec["constants"].items()]
    lines += [f"export const {k} = {json.dumps(v)};" for k, v in spec["strings"].items()]
    lines.append("")
    for name, members in all_enums(spec).items():
        lines.append(f"export const {name} = Object.freeze({json.dumps(members)});")
    msgs = {m["name"]: {"type": m["type"], "dir": m["dir"], "fields": m["fields"],
                        "tail": m.get("tail"), "auth": m.get("auth")} for m in spec["messages"]}
    lines += ["", f"export const MESSAGES = Object.freeze({json.dumps(msgs, indent=2)});", ""]
    return "\n".join(lines)
```

Add to `OUTPUTS`:

```python
    ROOT / "esp32_firmware" / "web" / "protocol_v3_defs.js": render_js,
```

Run: `python tools/gen_protocol.py`
Expected: `wrote esp32_firmware/web/protocol_v3_defs.js`

- [ ] **Step 2: Write the failing JS tests** `tests/web/protocol.test.mjs`

```js
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import * as D from "../../esp32_firmware/web/protocol_v3_defs.js";
import {
  encodeFrame, decodeFrame, encodePayload, decodePayload, computeMac, signPayload, verifyMac,
  nonceMatches, deriveKey, FrameError, CodecError,
} from "../../esp32_firmware/web/protocol.js";
import { fromHex, toHex } from "../../esp32_firmware/web/crypto.js";

const V = JSON.parse(readFileSync(new URL("../vectors/protocol_v3.json", import.meta.url), "utf8"));
const isBytes = (kind) => kind === "bytes6" || kind === "bytes16";

function fieldsFromJson(name, json) {
  const m = D.MESSAGES[name];
  const out = {};
  for (const [f, kind] of m.fields) out[f] = isBytes(kind) ? fromHex(json[f]) : json[f];
  if (m.tail) out[m.tail.name] = json[m.tail.name].slice();
  return out;
}

function fieldsToJson(name, fields) {
  const m = D.MESSAGES[name];
  const out = {};
  for (const [f, kind] of m.fields) out[f] = isBytes(kind) ? toHex(fields[f]) : fields[f];
  if (m.tail) out[m.tail.name] = fields[m.tail.name];
  return out;
}

test("every frame vector decodes to its fields and re-encodes byte-identically", () => {
  for (const v of V.frames) {
    const frame = decodeFrame(fromHex(v.frame_hex));
    assert.equal(frame.type, v.type);
    assert.equal(frame.seq, v.seq);
    const { name, fields } = decodePayload(frame.type, frame.payload);
    assert.equal(name, v.name);
    assert.deepEqual(fieldsToJson(name, fields), v.fields);
    const payload = encodePayload(name, fieldsFromJson(name, v.fields));
    assert.equal(toHex(payload), v.payload_hex);
    assert.equal(toHex(encodeFrame(v.type, v.seq, payload)), v.frame_hex);
  }
});

test("reject vectors throw FrameError with the shared reason", () => {
  for (const v of V.rejects) {
    assert.throws(() => decodeFrame(fromHex(v.frame_hex)), (e) => e instanceof FrameError && e.reason === v.why);
  }
});

test("payload length errors throw CodecError", () => {
  const v = V.frames.find((f) => f.name === "STATUS");
  const p = fromHex(v.payload_hex);
  assert.throws(() => decodePayload(v.type, p.subarray(0, p.length - 1)), (e) => e instanceof CodecError && e.reason === "length");
  assert.throws(() => decodePayload(0x7f, new Uint8Array(0)), (e) => e instanceof CodecError && e.reason === "unknown_type");
});

test("out-of-range values and wrong-size bytes are rejected, not wrapped", () => {
  assert.throws(() => encodePayload("HEARTBEAT", { client_ms: 2 ** 32 }), CodecError);
  assert.throws(() => encodePayload("HEARTBEAT", { client_ms: -1 }), CodecError);
  assert.throws(() => encodePayload("ABORT", { nonce: new Uint8Array(15) }), CodecError);
  assert.throws(() => encodeFrame(0x40, 0x10000, new Uint8Array(0)), RangeError);
});

test("auth vectors verify, and every tamper fails", () => {
  for (const v of V.auth) {
    const key = fromHex(v.key_hex);
    const payload = fromHex(v.payload_hex);
    assert.ok(verifyMac(key, v.type, v.seq, payload));
    assert.equal(toHex(computeMac(key, v.type, v.seq, payload.subarray(0, payload.length - D.MAC_LEN))), v.mac_hex);
    assert.equal(toHex(signPayload(key, v.type, v.seq, payload.subarray(0, payload.length - D.MAC_LEN))), v.payload_hex);
    assert.ok(!verifyMac(key, v.type, (v.seq + 1) & 0xffff, payload));
    assert.ok(!verifyMac(key, v.type ^ 1, v.seq, payload));
    const bad = payload.slice();
    bad[0] ^= 1;
    assert.ok(!verifyMac(key, v.type, v.seq, bad));
    assert.equal(verifyMac(key, v.type, v.seq, payload.subarray(0, D.MAC_LEN - 1)), false);
    assert.equal(verifyMac(key, v.type, v.seq, new Uint8Array(0)), false);
  }
});

test("deriveKey matches Python, including NFC/NFD passphrases", () => {
  for (const v of V.arrow_kdf) assert.equal(toHex(deriveKey(v.passphrase)), v.key_hex);
  assert.throws(() => deriveKey(""));
});

test("nonce echo", () => {
  const n = fromHex("000102030405060708090a0b0c0d0e0f");
  assert.ok(nonceMatches(n, n));
  assert.ok(!nonceMatches(n, new Uint8Array(16)));
  assert.ok(!nonceMatches(null, n));
});
```

Run: `python -m pytest tests/test_web_js.py -q`
Expected: FAIL with `Cannot find module …/esp32_firmware/web/protocol.js`

- [ ] **Step 3: Write `esp32_firmware/web/protocol.js`**

```js
// protocol.js: protocol v3 frames, payload codec and command authentication.
// Mirrors desktop_app/core/protocol_v3 exactly; both are tested against
// tests/vectors/protocol_v3.json. One WebSocket message == one frame (strict decode).
import * as D from "./protocol_v3_defs.js";
import { crc32, hmacSha256, pbkdf2Sha256, constantTimeEqual, utf8 } from "./crypto.js";

const SIZE = { u8: 1, u16: 2, u32: 4, i32: 4, f32: 4, bytes6: 6, bytes16: 16 };
const RANGE = { u8: [0, 0xff], u16: [0, 0xffff], u32: [0, 0xffffffff], i32: [-0x80000000, 0x7fffffff] };
const BY_TYPE = new Map(Object.entries(D.MESSAGES).map(([name, m]) => [m.type, name]));

export class FrameError extends Error {
  constructor(reason, detail = "") {
    super(detail ? `${reason}: ${detail}` : reason);
    this.name = "FrameError";
    this.reason = reason;
  }
}

export class CodecError extends Error {
  constructor(reason, detail = "") {
    super(detail ? `${reason}: ${detail}` : reason);
    this.name = "CodecError";
    this.reason = reason;
  }
}

export function encodeFrame(type, seq, payload) {
  if (payload.length > D.MAX_PAYLOAD) throw new RangeError(`payload ${payload.length} > ${D.MAX_PAYLOAD}`);
  if (!Number.isInteger(type) || type < 0 || type > 0xff || !Number.isInteger(seq) || seq < 0 || seq > 0xffff) {
    throw new RangeError("type or seq out of range");
  }
  const out = new Uint8Array(D.HEADER_LEN + payload.length + D.CRC_LEN);
  const dv = new DataView(out.buffer);
  out[0] = D.SYNC0;
  out[1] = D.SYNC1;
  out[2] = D.VERSION;
  out[3] = type;
  dv.setUint16(4, seq, true);
  dv.setUint16(6, payload.length, true);
  out.set(payload, D.HEADER_LEN);
  const end = D.HEADER_LEN + payload.length;
  dv.setUint32(end, crc32(out.subarray(2, end)), true);
  return out;
}

export function decodeFrame(buf) {
  if (buf.length < D.HEADER_LEN + D.CRC_LEN) throw new FrameError("truncated");
  if (buf[0] !== D.SYNC0 || buf[1] !== D.SYNC1) throw new FrameError("sync");
  if (buf[2] !== D.VERSION) throw new FrameError("version", String(buf[2]));
  const dv = new DataView(buf.buffer, buf.byteOffset, buf.byteLength);
  const len = dv.getUint16(6, true);
  if (len > D.MAX_PAYLOAD) throw new FrameError("length", String(len));
  const end = D.HEADER_LEN + len;
  if (buf.length < end + D.CRC_LEN) throw new FrameError("truncated");
  if (buf.length > end + D.CRC_LEN) throw new FrameError("trailing");
  if (dv.getUint32(end, true) !== crc32(buf.subarray(2, end))) throw new FrameError("crc");
  return { type: buf[3], seq: dv.getUint16(4, true), payload: buf.slice(D.HEADER_LEN, end) };
}

const fixedSize = (m) => m.fields.reduce((n, [, kind]) => n + SIZE[kind], 0);

function put(dv, bytes, off, kind, value, where) {
  if (kind === "bytes6" || kind === "bytes16") {
    if (!(value instanceof Uint8Array) || value.length !== SIZE[kind]) {
      throw new CodecError("value", `${where}: needs exactly ${SIZE[kind]} bytes`);
    }
    bytes.set(value, off);
    return;
  }
  if (kind === "f32") {
    if (typeof value !== "number") throw new CodecError("value", `${where}: not a number`);
    dv.setFloat32(off, value, true);
    return;
  }
  const [lo, hi] = RANGE[kind];
  if (!Number.isInteger(value) || value < lo || value > hi) throw new CodecError("value", `${where}: ${value} out of ${kind} range`);
  if (kind === "u8") dv.setUint8(off, value);
  else if (kind === "u16") dv.setUint16(off, value, true);
  else if (kind === "u32") dv.setUint32(off, value, true);
  else dv.setInt32(off, value, true);
}

function get(dv, bytes, off, kind) {
  switch (kind) {
    case "u8": return dv.getUint8(off);
    case "u16": return dv.getUint16(off, true);
    case "u32": return dv.getUint32(off, true);
    case "i32": return dv.getInt32(off, true);
    case "f32": return dv.getFloat32(off, true);
    default: return bytes.slice(off, off + SIZE[kind]);
  }
}

export function encodePayload(name, fields) {
  const m = D.MESSAGES[name];
  if (!m) throw new CodecError("unknown_type", name);
  const fixed = fixedSize(m);
  let items = [];
  if (m.tail) {
    items = fields[m.tail.name] ?? [];
    if (items.length !== fields[m.tail.count_field] || items.length > m.tail.max) {
      throw new CodecError("value", `${name}: ${items.length} tail items, count field says ${fields[m.tail.count_field]}`);
    }
  }
  const out = new Uint8Array(fixed + items.length * (m.tail ? SIZE[m.tail.kind] : 0));
  const dv = new DataView(out.buffer);
  let off = 0;
  for (const [f, kind] of m.fields) {
    if (!(f in fields)) throw new CodecError("value", `${name}: missing field ${f}`);
    put(dv, out, off, kind, fields[f], `${name}.${f}`);
    off += SIZE[kind];
  }
  items.forEach((v, i) => put(dv, out, fixed + i * SIZE[m.tail.kind], m.tail.kind, v, `${name}.${m.tail.name}[${i}]`));
  return out;
}

export function decodePayload(type, payload) {
  const name = BY_TYPE.get(type);
  if (name === undefined) throw new CodecError("unknown_type", `0x${type.toString(16)}`);
  const m = D.MESSAGES[name];
  const fixed = fixedSize(m);
  if (m.tail ? payload.length < fixed : payload.length !== fixed) {
    throw new CodecError("length", `${name}: ${payload.length} bytes, expected ${fixed}`);
  }
  const dv = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
  const fields = {};
  let off = 0;
  for (const [f, kind] of m.fields) {
    fields[f] = get(dv, payload, off, kind);
    off += SIZE[kind];
  }
  if (m.tail) {
    const count = fields[m.tail.count_field];
    const item = SIZE[m.tail.kind];
    if (count > m.tail.max || payload.length !== fixed + count * item) {
      throw new CodecError("length", `${name}: ${payload.length} bytes for ${count} tail items`);
    }
    fields[m.tail.name] = Array.from({ length: count }, (_, i) => get(dv, payload, fixed + i * item, m.tail.kind));
  }
  return { name, fields };
}

export function deriveKey(passphrase) {
  if (!passphrase) throw new Error("passphrase must not be empty");
  return pbkdf2Sha256(utf8(passphrase.normalize("NFC")), utf8(D.KDF_SALT), D.KDF_ITERATIONS, D.KDF_DKLEN);
}

export function computeMac(key, type, seq, payloadNoMac) {
  if (key.length !== D.KDF_DKLEN) throw new RangeError(`key must be ${D.KDF_DKLEN} bytes`);
  const msg = new Uint8Array(3 + payloadNoMac.length);
  msg[0] = type;
  msg[1] = seq & 0xff;
  msg[2] = (seq >>> 8) & 0xff;
  msg.set(payloadNoMac, 3);
  return hmacSha256(key, msg).slice(0, D.MAC_LEN);
}

export function signPayload(key, type, seq, payloadNoMac) {
  const out = new Uint8Array(payloadNoMac.length + D.MAC_LEN);
  out.set(payloadNoMac);
  out.set(computeMac(key, type, seq, payloadNoMac), payloadNoMac.length);
  return out;
}

export function verifyMac(key, type, seq, payload) {
  if (payload.length < D.MAC_LEN) return false;
  const body = payload.subarray(0, payload.length - D.MAC_LEN);
  return constantTimeEqual(computeMac(key, type, seq, body), payload.subarray(payload.length - D.MAC_LEN));
}

export function nonceMatches(expected, received) {
  if (!expected || !received || expected.length !== D.NONCE_LEN || received.length !== D.NONCE_LEN) return false;
  return constantTimeEqual(expected, received);
}
```

- [ ] **Step 4: Run the tests**

Run: `python -m pytest tests/test_web_js.py tests/test_protocol_gen.py -q`
Expected: all passed

- [ ] **Step 5: Commit**

```bash
git add tools/gen_protocol.py esp32_firmware/web tests/web
git commit -m "feat(web): v3 frames, codec and MAC/nonce auth in plain JS"
```

---

### Task 10: Stand secrets tooling

**Files:**
- Create: `tools/make_secrets.py`
- Create: `esp32_firmware/secrets.example.h`
- Modify: `.gitignore` (append the two lines shown in Step 4; this ignores the real `secrets.h`)
- Test: `tests/test_make_secrets.py`

**Interfaces:**
- Consumes: `core.protocol_v3.crypto.derive_key` (Task 4).
- Produces:
  - `tools/make_secrets.py` exports `validate(wifi: str, control: str) -> list[str]`, `render_header(wifi: str, key: bytes) -> str`, `key_fingerprint(key: bytes) -> str` (8 hex chars) and `main(argv=None) -> int`.
  - CLI: `--out PATH` (default `esp32_firmware/secrets.h`), `--force`, and `--from-env`, which reads `ARROW_WIFI_PASSPHRASE` / `ARROW_CONTROL_PASSPHRASE`. Without `--from-env` it prompts twice via `getpass`.
  - The header defines `ARROW_SECRETS_PRESENT`, `ARROW_WIFI_PASSPHRASE[]` and `ARROW_CONTROL_KEY[32]`. The example additionally defines `ARROW_SECRETS_EXAMPLE` (used by the SP3 boot self-test).

- [ ] **Step 1: Write the failing tests** `tests/test_make_secrets.py`

```python
"""tools/make_secrets.py: validation, header rendering, file safety."""
import subprocess
from pathlib import Path

import pytest

import make_secrets
from core.protocol_v3.crypto import derive_key
from protocol_samples import ARROW_KDF_KAT

ROOT = Path(__file__).resolve().parent.parent


def test_validate_rules():
    assert make_secrets.validate("wifi-pass-123", "control-pass-123") == []
    assert make_secrets.validate("short", "control-pass-123")              # WPA2 needs 8..63
    assert make_secrets.validate("x" * 64, "control-pass-123")
    assert make_secrets.validate("wifi-pass-123", "too-short")              # control >= 12
    assert make_secrets.validate("same-pass-1234", "same-pass-1234")         # must differ
    assert make_secrets.validate("wifi-päss-123", "control-pass-123")   # WPA2 printable ASCII


def test_header_contains_derived_key_and_escaped_wifi():
    key = derive_key(ARROW_KDF_KAT[0])
    text = make_secrets.render_header('we"ird\\pass', key)
    assert 'ARROW_WIFI_PASSPHRASE[] = "we\\"ird\\\\pass";' in text
    assert ", ".join(f"0x{b:02X}" for b in key) in text
    assert "ARROW_SECRETS_PRESENT" in text
    assert "ARROW_SECRETS_EXAMPLE" not in text
    assert ARROW_KDF_KAT[0] not in text                                      # passphrase never written


def test_main_from_env_writes_and_refuses_overwrite(tmp_path, monkeypatch, capsys):
    out = tmp_path / "secrets.h"
    monkeypatch.setenv("ARROW_WIFI_PASSPHRASE", "wifi-pass-123")
    monkeypatch.setenv("ARROW_CONTROL_PASSPHRASE", ARROW_KDF_KAT[0])
    assert make_secrets.main(["--from-env", "--out", str(out)]) == 0
    assert out.exists()
    assert make_secrets.key_fingerprint(bytes.fromhex(ARROW_KDF_KAT[1])) in capsys.readouterr().out
    assert make_secrets.main(["--from-env", "--out", str(out)]) == 1         # exists, no --force
    assert make_secrets.main(["--from-env", "--out", str(out), "--force"]) == 0


def test_main_rejects_invalid(tmp_path, monkeypatch):
    monkeypatch.setenv("ARROW_WIFI_PASSPHRASE", "short")
    monkeypatch.setenv("ARROW_CONTROL_PASSPHRASE", "control-pass-123")
    assert make_secrets.main(["--from-env", "--out", str(tmp_path / "s.h")]) == 2


def test_real_secrets_file_is_gitignored():
    r = subprocess.run(["git", "check-ignore", "-q", "esp32_firmware/secrets.h"], cwd=ROOT)
    assert r.returncode == 0, "esp32_firmware/secrets.h must be in .gitignore"


def test_example_header_is_marked():
    text = (ROOT / "esp32_firmware" / "secrets.example.h").read_text(encoding="utf-8")
    assert "#define ARROW_SECRETS_EXAMPLE 1" in text
```

Run: `python -m pytest tests/test_make_secrets.py -q`
Expected: collection error, `ModuleNotFoundError: No module named 'make_secrets'`

- [ ] **Step 2: Write `tools/make_secrets.py`**

```python
#!/usr/bin/env python3
"""Write esp32_firmware/secrets.h for the stand.

    python tools/make_secrets.py                 # prompts, no echo
    python tools/make_secrets.py --force         # overwrite an existing file

The control passphrase never leaves this machine: only the derived 32-byte key K
(PBKDF2-HMAC-SHA256, see protocol/protocol_v3.json) is written. The phone and the desktop
app derive the same K from the same passphrase; compare the fingerprint printed here with
the one they show. secrets.h is gitignored; never commit it.
"""
from __future__ import annotations

import argparse
import getpass
import hashlib
import os
import sys
import unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "desktop_app"))
from core.protocol_v3.crypto import derive_key  # noqa: E402

DEFAULT_OUT = ROOT / "esp32_firmware" / "secrets.h"
MIN_CONTROL_LEN = 12


def validate(wifi: str, control: str) -> list[str]:
    errors = []
    if not 8 <= len(wifi) <= 63:
        errors.append("WiFi passphrase must be 8-63 characters (WPA2)")
    if any(not 0x20 <= ord(c) <= 0x7E for c in wifi):
        errors.append("WiFi passphrase must be printable ASCII (WPA2)")
    if len(unicodedata.normalize("NFC", control)) < MIN_CONTROL_LEN:
        errors.append(f"control passphrase must be at least {MIN_CONTROL_LEN} characters")
    if wifi == control:
        errors.append("control passphrase must differ from the WiFi passphrase")
    return errors


def key_fingerprint(key: bytes) -> str:
    return hashlib.sha256(key).hexdigest()[:8]


def render_header(wifi: str, key: bytes) -> str:
    escaped = wifi.replace("\\", "\\\\").replace('"', '\\"')
    key_bytes = ", ".join(f"0x{b:02X}" for b in key)
    return (
        "// GENERATED by tools/make_secrets.py. DO NOT COMMIT (gitignored).\n"
        f"// Control key fingerprint: {key_fingerprint(key)}\n"
        "#pragma once\n"
        "#include <cstdint>\n\n"
        "#define ARROW_SECRETS_PRESENT 1\n"
        f'static const char ARROW_WIFI_PASSPHRASE[] = "{escaped}";\n'
        f"static const uint8_t ARROW_CONTROL_KEY[32] = {{{key_bytes}}};\n"
    )


def _prompt(label: str) -> str:
    first = getpass.getpass(f"{label}: ")
    if getpass.getpass(f"{label} (again): ") != first:
        raise SystemExit("passphrases did not match")
    return first


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--force", action="store_true", help="overwrite an existing file")
    ap.add_argument("--from-env", action="store_true",
                    help="read ARROW_WIFI_PASSPHRASE / ARROW_CONTROL_PASSPHRASE instead of prompting")
    args = ap.parse_args(argv)

    if args.out.exists() and not args.force:
        print(f"{args.out} exists; pass --force to overwrite", file=sys.stderr)
        return 1
    if args.from_env:
        wifi = os.environ.get("ARROW_WIFI_PASSPHRASE", "")
        control = os.environ.get("ARROW_CONTROL_PASSPHRASE", "")
    else:
        wifi = _prompt("WiFi passphrase (WPA2, 8-63 ASCII chars)")
        control = _prompt(f"Control passphrase (>= {MIN_CONTROL_LEN} chars, used to ARM/FIRE)")
    errors = validate(wifi, control)
    if errors:
        for e in errors:
            print(f"error: {e}", file=sys.stderr)
        return 2
    key = derive_key(control)
    args.out.write_text(render_header(wifi, key), encoding="utf-8", newline="\n")
    print(f"wrote {args.out}  (control key fingerprint {key_fingerprint(key)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
```

- [ ] **Step 3: Write `esp32_firmware/secrets.example.h`**

```cpp
// EXAMPLE ONLY. Generate the real esp32_firmware/secrets.h with:
//     python tools/make_secrets.py
// The boot self-test (SP3) treats ARROW_SECRETS_EXAMPLE as a fault: ARM is refused.
#pragma once
#include <cstdint>

#define ARROW_SECRETS_PRESENT 1
#define ARROW_SECRETS_EXAMPLE 1
static const char ARROW_WIFI_PASSPHRASE[] = "change-me-wifi";
static const uint8_t ARROW_CONTROL_KEY[32] = {0};
```

- [ ] **Step 4: Ignore the real secrets file**

Append to `.gitignore`:

```
# Stand credentials, generated by tools/make_secrets.py. Never commit.
esp32_firmware/secrets.h
```

- [ ] **Step 5: Run the tests**

Run: `python -m pytest tests/test_make_secrets.py -q`
Expected: `6 passed`

- [ ] **Step 6: Commit**

```bash
git add tools/make_secrets.py esp32_firmware/secrets.example.h .gitignore tests/test_make_secrets.py
git commit -m "feat(tools): make_secrets.py writes the derived control key; secrets.h gitignored"
```

---

### Task 11: Docs, full verification, PR

**Files:**
- Create: `protocol/README.md`
- Modify: `README.md` (add rows to the "Repository layout" table)

**Interfaces:**
- Consumes: everything above. Produces nothing new in code.

- [ ] **Step 1: Write `protocol/README.md`**

````markdown
# Protocol v3

The wire protocol between the stand (ESP32) and its clients (browser dashboard, desktop app).
Design: `docs/superpowers/specs/2026-10-05-arrow-remote-link-design.md` §6.

## Single source of truth

`protocol_v3.json` defines every constant, enum and message layout. Never hand-edit the generated files:

| Generated file | Language |
|---|---|
| `desktop_app/core/protocol_v3/defs.py` | Python (desktop app, simulator, tools) |
| `esp32_firmware/src/protocol/protocol_v3_defs.h` | C++ (firmware; structs + encode/decode) |
| `esp32_firmware/web/protocol_v3_defs.js` | JS (browser dashboard) |

After changing `protocol_v3.json`:

```
python tools/gen_protocol.py
python tests/vectors/gen_vectors.py
python -m pytest tests -q
```

## Hand-written implementations

| Concern | Python | C++ | JS |
|---|---|---|---|
| Framing + CRC-32 | `core/protocol_v3/frame.py` | `src/protocol/frame.*`, `crc32.*` | `web/protocol.js` |
| Payload codec | `core/protocol_v3/codec.py` | generated in `protocol_v3_defs.h` | `web/protocol.js` |
| MAC / nonce echo / KDF | `core/protocol_v3/crypto.py` | `src/protocol/auth.*`, `sha256.*` | `web/protocol.js`, `web/crypto.js` |

All three are checked against `tests/vectors/protocol_v3.json`. The C++ tests (`tests/firmware_host/`, built with `g++`) and the JS tests (`tests/web/`, run with `node --test`) run as part of `python -m pytest tests`.

## Keys

`python tools/make_secrets.py` writes the gitignored `esp32_firmware/secrets.h`, containing the WiFi passphrase and the derived control key K (never the control passphrase). Clients derive the same K from the same passphrase. Compare the fingerprint the tool prints with the one each client shows.
````

- [ ] **Step 2: Add the new paths to the root `README.md`**

In the "Repository layout (this branch)" table, add these rows below the `tests/` row:

```markdown
| `protocol/` | Protocol v3 definition (`protocol_v3.json`), the single source for the Python/C++/JS generated files; see [protocol/README.md](protocol/README.md) |
| `tools/` | `gen_protocol.py` (code generator), `make_secrets.py` (stand credentials) |
| `docs/superpowers/` | Design specs and implementation plans |
```

- [ ] **Step 3: Run everything**

Run: `python -m pytest tests -q`
Expected: every test passes (Python, C++ host via `g++`, JS via `node`). No skips on this machine.

Run: `python tools/gen_protocol.py --check && python tests/vectors/gen_vectors.py --check`
Expected: exit 0, no `STALE:` lines

Run: `arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 --warnings default esp32_firmware`
Expected: exit 0

- [ ] **Step 4: Commit and open the PR**

```bash
git add protocol/README.md README.md
git commit -m "docs(protocol): v3 README; repository layout"
git push -u origin feat/protocol-v3
gh pr create --base main --title "feat: protocol v3 core (SP1): Python/C++/JS from one definition" --body "Implements SP1 of docs/superpowers/specs/2026-10-05-arrow-remote-link-design.md (spec + plan included). One JSON definition generates Python/C++/JS; framing, CRC-32, codecs, HMAC/nonce auth and PBKDF2 key derivation are proven byte-identical across all three by shared golden vectors (RFC 4231 / PBKDF2 known answers, seq wrap, 1024-byte max payload, NFC/NFD passphrases). Test: python -m pytest tests (includes g++ host tests and node tests); arduino-cli compile OK. No firmware behaviour change: the library is compiled but not yet used."
```
````

**Self-review note:** spec coverage for SP1 is §6.1 framing → Tasks 2, 7, 9; §6.2 integrity (CRC, seq, MAC, nonce, constant-time) → Tasks 2, 4, 6, 7, 8, 9; §6.3 messages → Tasks 1, 3, 7, 9; §12 secrets → Task 10; §13 golden vectors and per-language tests → Tasks 5–9. ACK retry/dedup, heartbeat timing, lease and nonce lifecycle are session behaviour; they belong to SP2 (simulator), SP3 (firmware) and SP5 (desktop). This plan only provides their constants.

**Dry-run verification (2026-10-05, before review):** every code block in this plan was applied to a `git archive` copy of the branch and the plan's commands were run:
- `gen_protocol --check` and `gen_vectors --check`: clean
- `python -m pytest tests`: 77 passed (Python, the C++ host binary with 221 checks / 0 failures, and Node)
- `arduino-cli compile esp32doit-devkit-v1`: OK, 28% flash, so no generated name collides with core macros

The per-task expected counts above are the measured ones.
