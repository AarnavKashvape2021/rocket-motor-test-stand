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
