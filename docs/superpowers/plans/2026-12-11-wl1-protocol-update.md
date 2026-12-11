# WL1: Protocol update for the wireless link — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Change protocol v3 to the wireless-link design (1 Hz STATUS, boot/init states and steps, quiet events, file transfer, SET_TIME) in the JSON source, every generated definition, the golden vectors and the shared helpers, with all three languages tested.

**Architecture:** `protocol/protocol_v3.json` stays the single source. `tools/gen_protocol.py` regenerates `defs.py`, `protocol_v3_defs.h` and `protocol_v3_defs.js`; `tests/vectors/gen_vectors.py` regenerates the golden frames that the Python, C++ host and JS tests all check. Two small portable helper modules (Python and C++) add file naming and STATUS field packing, checked against shared vectors.

**Tech Stack:** Python 3.13 + pytest; MinGW `g++` host tests (`tests/test_firmware_host.py`); Node `node --test` (`tests/test_web_js.py`); arduino-cli with `esp32:esp32` 3.3.10.

**Spec:** `docs/superpowers/specs/2026-12-11-arrow-wireless-link-design.md` (sections 7, 10, 11). Background: `docs/superpowers/specs/2026-10-05-arrow-remote-link-design.md` section 6.

**Status:** done 2026-12-11. 161 tests pass (baseline 110; the 3 DATA tests were replaced), generated files fresh, `arduino-cli compile --warnings all` clean (388,061 B flash, 25,352 B globals).

**Phase map** (spec section 17): WL1 protocol (this plan) → WL2 stand simulator → WL3 desktop app → WL4 firmware → WL5 bench sign-off. Each later phase gets its own plan file when this one is merged into the branch.

## Global Constraints

- Protocol v3 is edited in place: `VERSION` stays 3, sync `AA 55`, CRC-32 framing, HMAC and nonce rules unchanged.
- Never hand-edit a generated file. Change `protocol/protocol_v3.json`, then run `python tools/gen_protocol.py` and `python tests/vectors/gen_vectors.py`.
- All multi-byte fields little-endian. `MAX_PAYLOAD` stays 1024.
- Units on the wire: raw ADC in counts, force scale in N/count, voltages in mV, times in ms or us as named.
- Protocol changes land in firmware and desktop in the same commit (`CLAUDE.md`): every commit in this plan regenerates all three outputs together.
- No new dependencies. Helper modules are portable: the C++ one uses only `<cstdint>`, `<cstddef>`, `<cstdio>`, `<cstring>` (no Arduino, no ESP-IDF), so the host tests exercise the device code.
- Baseline before starting: `python -m pytest -q` → `110 passed`.

## Review Focus

1. **A path-like or malformed file name** (`../BURST_0001.bin`, `BURST_0001.bin.bak`, `burst_0001.bin`, `BURST_001.bin`, `BURST_123456.bin`, `ARROW_0001.json`) must parse as "not a stand file" in both Python and C++, never as a valid (kind, number). Pinned in Task 3.
2. **Session numbers past 9999** (`BURST_10000.bin`) must round-trip, because `sd_logger.cpp` formats `%04lu` of a u32 counter; numbers above 65535 must be refused, not wrapped. Pinned in Task 3.
3. **A FILE_CHUNK whose `n` disagrees with its length, or exceeds 1015,** must be rejected by every decoder, never read past the buffer. Pinned in Task 2 (Python) and by the regenerated C++/JS reject vectors.
4. **The size check in `test_every_message_fits_max_payload` assumes 4-byte tail items.** With a u8 tail it must use the tail kind's real size, or the max-size message is mis-measured. Pinned in Task 1.
5. **Continuity packing of two 2-bit states into one byte:** channel order (J9 in bits 0-1, J10 in bits 2-3) must agree between Python and C++. Pinned in Task 3 by shared vectors.

---

### Task 1: Protocol JSON and generated definitions

**Files:**
- Modify: `protocol/protocol_v3.json`
- Regenerate: `desktop_app/core/protocol_v3/defs.py`, `esp32_firmware/src/protocol/protocol_v3_defs.h`, `esp32_firmware/web/protocol_v3_defs.js`
- Modify: `tools/gen_protocol.py` (only if `validate()` needs the tail-size fix below)
- Test: `tests/test_protocol_gen.py`

**Interfaces:**
- Produces: `defs.State.{WAIT_LINK=5, INIT=6, WARNING=7}`, `defs.InitStep`, `defs.InitResult`, `defs.FileKind`, `defs.FilePurpose`, `defs.ContState`, `defs.MsgType.{INIT_STEP, FILE_INFO, FILE_CHUNK, RETRY_INIT, REBOOT, FILE_LIST, FILE_READ, SET_TIME}`, constants `STATUS_HZ=1`, `QUIET_MAX_MS`, `QUIET_RESUME_GRACE_MS`, `FILE_CHUNK_MAX`, `FILE_WINDOW`, `PRETRIGGER_MS`. The same names appear in the C++ `arrow::v3` namespace and the JS module.

- [x] **Step 1: Write the failing tests** in `tests/test_protocol_gen.py`

Replace `assert defs.MESSAGES["DATA"]["tail"]["max"] == 253` in `test_defs_module_matches_spec` with the FILE_CHUNK line below, and fix the size sum in `test_every_message_fits_max_payload` to `size += gen_protocol.FIELD_SIZES[msg["tail"]["kind"]] * msg["tail"]["max"]`. Add:

```python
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
    assert chunk["tail"] == {"name": "data", "kind": "u8", "count_field": "n", "max": 1015}
    hello = [f for f, _ in defs.MESSAGES["HELLO"]["fields"]]
    assert "telem_rate" not in hello
    assert {"state", "capture_s", "pretrigger_ms", "quiet_max_ms"} <= set(hello)
```

- [x] **Step 2: Run to verify they fail**

Run: `python -m pytest tests/test_protocol_gen.py -q`
Expected: FAIL (`STATUS_HZ == 10`, `DATA` still present).

- [x] **Step 3: Edit `protocol/protocol_v3.json`**

Constants: `STATUS_HZ` → 1; delete `DATA_PACKETS_HZ`, `TELEMETRY_RATE_HZ`, `DATA_SAMPLES_PER_PACKET`; add `"QUIET_MAX_MS": 20000, "QUIET_RESUME_GRACE_MS": 5000, "FILE_CHUNK_MAX": 1015, "FILE_WINDOW": 8, "PRETRIGGER_MS": 2000`.

Enums (append to existing; existing numbers do not move):

```json
"State": {"IDLE": 0, "ARMED": 1, "COUNTDOWN": 2, "FIRING": 3, "POSTBURN": 4,
          "WAIT_LINK": 5, "INIT": 6, "WARNING": 7, "FAULT": 255},
"StatusFlag": {"KEY_ON": 0, "SD_OK": 1, "ADC_OK": 2, "BURST_WRITING": 3, "YOU_ARE_CONTROLLER": 4,
               "CONTROLLER_PRESENT": 5, "TRANSFER_ACTIVE": 6, "FAULT": 7, "PYRO_LOW_WARN": 8,
               "QUIET": 9, "BATTERY_LOW": 10, "READY_TO_ARM": 11},
"Reason": {... "TRANSFER_ACTIVE": 9, "SELFTEST_FAIL": 10, "SD_FAIL": 11, "NO_CONTINUITY": 12,
           "CONTINUITY_LOST": 13, "INIT_FAIL": 14, "CUTOFF_TIMER": 15, "NOT_READY": 16,
           "SERIAL_INPUT": 17},
"Event": {... "CONTROLLER_CHANGED": 13, "QUIET_START": 14, "QUIET_END": 15, "INIT_DONE": 16,
          "CONTINUITY_CHANGED": 17, "TRANSFER_DONE": 18},
"InitStep": {"SD": 1, "ADC_ID": 2, "SYOCAL": 3, "TARE": 4, "REGISTERS": 5, "ADC_RATE": 6, "SENSE": 7},
"InitResult": {"RUNNING": 0, "PASS": 1, "FAIL": 2, "INFO": 3},
"FileKind": {"BURST_BIN": 0, "BURST_JSON": 1, "SESSION_CSV": 2},
"FilePurpose": {"LISTING": 0, "READY": 1},
"ContState": {"UNKNOWN": 0, "GOOD": 1, "OPEN": 2, "SHORT": 3}
```

(`...` = the existing members, unchanged; `DOWNLOAD_ACTIVE` is renamed in both `StatusFlag` and `Reason`.) `ContState` matches `CONT_*` in `esp32_firmware/config.h`; the init-mask bit for a step is `1 << (step - 1)`.

Messages: delete `DATA`. Replace `HELLO` and `STATUS` fields, and add the new messages, exactly as below (field order is the wire order):

```json
{"name": "HELLO", "type": 1, "dir": "stand", "fields": [
  ["proto", "u8"], ["fw_build", "u32"], ["mac", "bytes6"], ["client_id", "u8"], ["role", "u8"],
  ["state", "u8"], ["sample_rate", "u32"], ["countdown_s", "u16"], ["warn_s", "u16"],
  ["arm_window_s", "u16"], ["pulse_ms", "u16"], ["capture_s", "u16"], ["pretrigger_ms", "u16"],
  ["postburn_s", "u16"], ["quiet_max_ms", "u16"], ["cal_offset", "i32"], ["cal_scale", "f32"],
  ["max_clients", "u8"]]},
{"name": "STATUS", "type": 2, "dir": "stand", "fields": [
  ["uptime_ms", "u32"], ["state", "u8"], ["flags", "u16"], ["state_remaining_ms", "u32"],
  ["fault_reason", "u8"], ["last_abort_reason", "u8"], ["init_pass_mask", "u8"], ["init_fail_mask", "u8"],
  ["lc_n", "u16"], ["lc_mean", "i32"], ["lc_min", "i32"], ["lc_max", "i32"],
  ["tare_offset", "i32"], ["cal_scale", "f32"],
  ["adc_sps", "u16"], ["drdy_miss", "u32"], ["pga_alm", "u32"], ["ref_alm", "u32"], ["adc_resets", "u16"],
  ["sd_free_mb", "u32"], ["sd_write_errs", "u16"], ["ring_drops", "u32"], ["ring_depth", "u8"],
  ["sd_max_stall_ms", "u16"], ["burst_number", "u16"],
  ["pyro_bus_mv", "u16"], ["battery_mv", "u16"], ["cont_state", "u8"], ["cont1_mv", "u16"], ["cont2_mv", "u16"],
  ["rssi_neg_dbm", "u8"], ["clients", "u8"], ["rx_crc_errs", "u16"], ["rx_seq_gaps", "u16"],
  ["echo_client_ms", "u32"], ["heap_free", "u32"], ["heap_min", "u32"]]},
{"name": "INIT_STEP", "type": 7, "dir": "stand", "fields": [
  ["step", "u8"], ["result", "u8"], ["value", "i32"], ["value2", "i32"]]},
{"name": "FILE_INFO", "type": 8, "dir": "stand", "fields": [
  ["kind", "u8"], ["number", "u16"], ["size", "u32"], ["crc32", "u32"], ["purpose", "u8"],
  ["index", "u16"], ["total", "u16"]]},
{"name": "FILE_CHUNK", "type": 9, "dir": "stand", "fields": [
  ["kind", "u8"], ["number", "u16"], ["offset", "u32"], ["n", "u16"]],
  "tail": {"name": "data", "kind": "u8", "count_field": "n", "max": 1015}},
{"name": "RETRY_INIT", "type": 75, "dir": "client", "fields": []},
{"name": "REBOOT", "type": 76, "dir": "client", "fields": []},
{"name": "FILE_LIST", "type": 77, "dir": "client", "fields": []},
{"name": "FILE_READ", "type": 78, "dir": "client", "fields": [
  ["kind", "u8"], ["number", "u16"], ["offset", "u32"], ["len", "u16"]]},
{"name": "SET_TIME", "type": 79, "dir": "client", "fields": [["unix_s", "u32"], ["ms", "u16"]]}
```

Field meanings: `lc_*` are untared raw counts over the last second, `lc_n` the samples behind them; `rssi_neg_dbm` is the controller's RSSI as a positive number (62 means -62 dBm, 0 means unknown); `cont_state` packs J9 in bits 0-1 and J10 in bits 2-3 (`ContState` values); `crc32` 0 means "not known". Resulting sizes: HELLO 43, STATUS 95, FILE_CHUNK fixed 9 (+1015 = 1024 at max).

- [x] **Step 4: Regenerate and run**

Run: `python tools/gen_protocol.py` then `python -m pytest tests/test_protocol_gen.py -q`
Expected: PASS. If `validate()` rejects the u8 tail, fix it to size tails with `FIELD_SIZES[tail["kind"]]` (it already does; the 4-byte assumption is only in the test).

Other suites fail until Task 2 regenerates the vectors (`gen_vectors.py` still builds a DATA frame). That is expected here.

- [x] **Step 5: Do not commit yet.** Task 1 and Task 2 land as one commit at the end of Task 2, so no commit on the branch has a red suite. A reviewer can still check Task 1 on its own: the diff of `protocol_v3.json` and the generated files, plus `tests/test_protocol_gen.py` passing.

### Task 2: Samples, codec tests and golden vectors

**Files:**
- Modify: `tests/protocol_samples.py`, `tests/test_protocol_codec.py`, `tests/test_protocol_vectors.py`, `tests/vectors/gen_vectors.py`
- Regenerate: `tests/vectors/protocol_v3.json`, `tests/firmware_host/vectors_frames.h` (and any JS vector file `gen_vectors.py` writes)

**Interfaces:**
- Consumes: Task 1's `defs.MESSAGES["FILE_CHUNK"]`.
- Produces: `protocol_samples.file_chunk_max_fields() -> dict` (a FILE_CHUNK with `n = 1015`, payload exactly `MAX_PAYLOAD`), replacing `data_max_fields()`.

- [x] **Step 1: Write the failing tests** in `tests/test_protocol_codec.py`

Delete the three `test_data_*` tests and the `data_max_fields` import. In `test_fixed_sizes_match_spec` change the sizes to `STATUS == 95` and `HELLO == 43`. Add:

```python
def test_file_chunk_max_is_exactly_max_payload():
    payload = encode_payload("FILE_CHUNK", file_chunk_max_fields())
    assert len(payload) == defs.MAX_PAYLOAD
    assert decode_payload(defs.MsgType.FILE_CHUNK, payload)[1] == file_chunk_max_fields()


def test_file_chunk_count_mismatch_and_overflow_rejected():
    f = file_chunk_max_fields()
    f["n"] = 3
    with pytest.raises(CodecError) as exc:
        encode_payload("FILE_CHUNK", f)
    assert exc.value.reason == "value"
    big = dict(file_chunk_max_fields(), n=1016, data=[0] * 1016)
    with pytest.raises(CodecError):
        encode_payload("FILE_CHUNK", big)


def test_file_chunk_wrong_length_rejected():
    payload = encode_payload("FILE_CHUNK", sample_fields("FILE_CHUNK"))
    for bad in (payload[:-1], payload + b"\x00"):
        with pytest.raises(CodecError) as exc:
            decode_payload(defs.MsgType.FILE_CHUNK, bad)
        assert exc.value.reason == "length"
```

- [x] **Step 2: Run to verify they fail**

Run: `python -m pytest tests/test_protocol_codec.py -q`
Expected: FAIL with `ImportError: cannot import name 'file_chunk_max_fields'`.

- [x] **Step 3: Implement `file_chunk_max_fields() -> dict` in `tests/protocol_samples.py`**

Values: `kind=0, number=55, offset=1_000_000, n=1015, data=[(j * 7 + 3) & 0xFF for j in range(1015)]`. Note `TAIL_SAMPLE` holds signed 32-bit values; `sample_fields()` must give a u8 tail values that fit, so make it pick `[0, 1, 127, 128, 254, 255]` when the tail kind is `u8` and keep `TAIL_SAMPLE` for `i32`.

- [x] **Step 4: Point the vectors at FILE_CHUNK**

In `tests/vectors/gen_vectors.py` replace `frames.append(_frame_vector("DATA", 4242, S.data_max_fields()))` with `frames.append(_frame_vector("FILE_CHUNK", 4242, S.file_chunk_max_fields()))`. If any reject vector is built from DATA, rebuild it from FILE_CHUNK with the same intent (count field one larger than the bytes present). Then run `python tests/vectors/gen_vectors.py`.

- [x] **Step 5: Run the whole suite**

Run: `python -m pytest -q`
Expected: all pass, including `test_firmware_protocol_host` (g++) and `test_web_js` (node). `test_coverage_includes_every_type_seq_wrap_and_max_payload` passes unchanged because FILE_CHUNK at n = 1015 is exactly 1024 bytes. If the C++ host test fails to compile, the generated `check` function for a u8 tail is the likely cause: fix it in `tools/gen_protocol.py` / `gen_vectors.py`, not in the generated header.

- [x] **Step 6: Commit**

Tasks 1 and 2 together:

```bash
git add protocol/protocol_v3.json desktop_app/core/protocol_v3/defs.py esp32_firmware/src/protocol/protocol_v3_defs.h esp32_firmware/web/protocol_v3_defs.js tests/ tools/
git commit -m "feat(protocol): 1 Hz STATUS, init/quiet/file messages for the wireless link"
```

### Task 3: Shared helpers for file names, continuity packing and force

**Files:**
- Create: `desktop_app/core/protocol_v3/fields.py`
- Create: `esp32_firmware/src/protocol/fields.h`, `esp32_firmware/src/protocol/fields.cpp`
- Create: `tests/test_protocol_fields.py`, `tests/firmware_host/test_fields.cpp`
- Modify: `tests/vectors/gen_vectors.py` (new `fields` section + new output `tests/firmware_host/vectors_fields.h`), `tests/firmware_host/test_main.cpp` (call `runFieldTests()`)

**Interfaces:**
- Consumes: Task 1's `FileKind`, `ContState`, `InitStep`.
- Produces (Python, `core.protocol_v3.fields`):
  - `file_name(kind: int, number: int) -> str`: `BURST_0055.bin`, `BURST_0055.json`, `ARROW_0055.csv`; `%04d`, so 10000 gives `BURST_10000.bin`. Raises `ValueError` for an unknown kind or a number outside 0..65535.
  - `parse_file_name(name: str) -> tuple[int, int] | None`: `(kind, number)` only for a full match of `BURST_\d{4,5}\.(bin|json)` or `ARROW_\d{4,5}\.csv` with number at most 65535; `None` otherwise. Case-sensitive, no leading slash.
  - `pack_cont_state(j9: int, j10: int) -> int` and `unpack_cont_state(v: int) -> tuple[int, int]`: J9 in bits 0-1, J10 in bits 2-3.
  - `init_bit(step: int) -> int`: `1 << (step - 1)`.
  - `force_n(raw: int, tare_offset: int, scale: float) -> float`: `(raw - tare_offset) * scale`.
- Produces (C++, `arrow::v3` in `fields.h`, same semantics):
  - `size_t fileName(uint8_t kind, uint32_t number, char* out, size_t cap)`: writes the NUL-terminated name, returns its length; returns 0 (and writes nothing useful) on bad kind, number > 65535 or too small a buffer.
  - `bool parseFileName(const char* name, uint8_t& kind, uint16_t& number)`.
  - `uint8_t packContState(uint8_t j9, uint8_t j10)`; `void unpackContState(uint8_t v, uint8_t& j9, uint8_t& j10)`.
  - `constexpr uint8_t initBit(uint8_t step)`.
  - No `<regex>`, no `std::string`: a hand-written prefix/digits/suffix check (the firmware build uses it too).

- [x] **Step 1: Add the shared cases to `gen_vectors.py`**

A `fields` section in the JSON with:
- `file_names`: `[name, ok, kind, number]` rows. Valid: `BURST_0055.bin` (0, 55), `BURST_0055.json` (1, 55), `ARROW_0001.csv` (2, 1), `BURST_10000.bin` (0, 10000), `ARROW_65535.csv` (2, 65535). Invalid: `ARROW_65536.csv`, `BURST_123456.bin`, `BURST_001.bin`, `burst_0055.bin`, `BURST_0055.BIN`, `../BURST_0055.bin`, `/BURST_0055.bin`, `BURST_0055.bin.bak`, `BURST_0055.csv`, `ARROW_0055.json`, `BURST_00a5.bin`, `""`.
- `cont_state`: `[j9, j10, packed]` for every pair in 0..3 x 0..3.

Render them into `tests/firmware_host/vectors_fields.h` as two arrays in namespace `fv`, following `render_cpp_frames`. Run `python tests/vectors/gen_vectors.py`.

- [x] **Step 2: Write the failing tests**

`tests/test_protocol_fields.py`:

```python
import json
from pathlib import Path

import pytest

from core.protocol_v3 import defs
from core.protocol_v3.fields import (file_name, force_n, init_bit, pack_cont_state,
                                     parse_file_name, unpack_cont_state)

VEC = json.loads((Path(__file__).parent / "vectors" / "protocol_v3.json").read_text())["fields"]


@pytest.mark.parametrize("name,ok,kind,number", VEC["file_names"])
def test_parse_file_name(name, ok, kind, number):
    assert parse_file_name(name) == ((kind, number) if ok else None)
    if ok:
        assert file_name(kind, number) == name


def test_file_name_rejects_out_of_range():
    with pytest.raises(ValueError):
        file_name(defs.FileKind.BURST_BIN, 65536)
    with pytest.raises(ValueError):
        file_name(7, 1)


@pytest.mark.parametrize("j9,j10,packed", VEC["cont_state"])
def test_cont_state_packing(j9, j10, packed):
    assert pack_cont_state(j9, j10) == packed
    assert unpack_cont_state(packed) == (j9, j10)


def test_init_bit_and_force():
    assert init_bit(defs.InitStep.SD) == 0x01 and init_bit(defs.InitStep.SENSE) == 0x40
    assert force_n(1_000_100, 1_000_000, 0.125) == 12.5
```

`tests/firmware_host/test_fields.cpp`: `void runFieldTests()` loops over both `fv` arrays and checks `parseFileName`, `fileName` (round trip on valid rows, return 0 for number 65536 and for `cap` one byte short), `packContState`/`unpackContState`, and `initBit`, using the `CHECK` macro from `test_util.h`.

- [x] **Step 3: Run to verify they fail**

Run: `python -m pytest tests/test_protocol_fields.py tests/test_firmware_host.py -q`
Expected: FAIL (`ModuleNotFoundError: core.protocol_v3.fields`; g++ cannot find `fields.h`).

- [x] **Step 4: Implement `fields.py`, `fields.h` and `fields.cpp`** with the signatures above.

- [x] **Step 5: Run the whole suite**

Run: `python -m pytest -q`
Expected: all pass.

- [x] **Step 6: Commit**

```bash
git add desktop_app/core/protocol_v3/fields.py esp32_firmware/src/protocol/fields.h esp32_firmware/src/protocol/fields.cpp tests/
git commit -m "feat(protocol): shared file-name, continuity and init-mask helpers"
```

### Task 4: Firmware build check and branch hygiene

**Files:**
- Modify: none expected. This task proves the firmware sketch still builds with the regenerated header and the new `fields.cpp` in `src/protocol/`.

- [x] **Step 1: Freshness checks**

Run: `python tools/gen_protocol.py --check` and `python tests/vectors/gen_vectors.py --check`
Expected: both exit 0.

- [x] **Step 2: Build the firmware**

Run: `arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware`
Expected: success, no new warnings from `src/protocol/`. The sketch does not call the protocol code yet, so the binary size should not change by more than a few hundred bytes.

- [x] **Step 3: Full suite and record**

Run: `python -m pytest -q`
Expected: `110 passed` minus the 3 deleted DATA tests plus the new ones, all passing. Put the before/after counts in the commit message of the last commit or the PR comment.

- [x] **Step 4: Push**

```bash
git push origin feat/wireless-link
```

## Out of scope for WL1

- Any firmware behaviour (WAIT_LINK, quiet window, file server): WL4.
- The desktop `LinkWorker` and UI: WL3. `core/comms.py` and `config_shared.py` (old Pico protocol) stay untouched until WL3 replaces them.
- The browser dashboard's use of the new messages: later.
