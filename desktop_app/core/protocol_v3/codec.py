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
