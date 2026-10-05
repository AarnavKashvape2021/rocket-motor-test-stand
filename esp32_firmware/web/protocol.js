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
