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
