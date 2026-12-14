# ARROW remote link, protocol v3, and dashboards: design

- **Status:** draft for review
- **Date:** 2026-10-05
- **Branch target:** `main` (ESP32 DevKit)
- **Depends on:** PR #5 (ADS1262 INTERFACE framing fix) merged first

---

## 1. Context and goals

The ESP32 test stand is standalone today. A button starts a 30 s countdown and fires both pyro channels. The burn is captured to SD at 38,400 SPS. Nothing can watch or control the stand remotely, and the desktop app still speaks the retired Pico ARM/FIRE protocol.

**Goals**
1. Arm and fire the stand **remotely**: from a phone browser over WiFi, or from the desktop app over WiFi or Bluetooth.
2. Show live thrust, stand state, the countdown and link health on both clients.
3. Protect every transmission against corruption, loss, duplication, spoofing and replay. Also protect the ADC→MCU SPI link.
4. Keep the 38,400 SPS full-rate capture. The burn is only about 1.4 s.
5. Download SD captures over WiFi, so launch day doesn't need a laptop or a card reader.

**Non-goals:** internet connectivity; more than one stand; telemetry encryption (telemetry is integrity-protected, not secret); remote firmware update.

## 2. Decisions

All of these were made with the user on 2026-10-05.

| Topic | Decision |
|---|---|
| Ignition authority | **Remote arm + fire.** The laptop/phone is the only ignition path |
| Stand interlock | **Physical arm key** in series with the pyro supply, plus a firmware sense input |
| Fire sequence | Remote FIRE starts a **stand-side 20 s countdown**: red LED, buzzer in the last 5 s. Abortable until T-0 |
| Stand button | **Abort only.** The local-fire mode is removed |
| Radio placement | **Swap cores.** ADC busy-poll alone on core 1; radio, comms, state machine and SD on core 0 |
| Transports | WiFi softAP serving a **browser dashboard** (phone and desktop) and the desktop app. **BT only for the desktop app** (build flag) |
| Desktop on WiFi | Uses the same WebSocket as the browser. There is no separate raw TCP server |
| Integrity | CRC-32 on every frame; seq/ACK/NAK with retry; **HMAC-SHA256** on CLAIM/ARM/FIRE with stand-issued single-use nonces |
| ABORT | Authenticated by **plain nonce echo** (no HMAC). The button, the key and link loss abort locally with no authentication |
| Clients | **One controller** (lease) plus read-only spectators, 3 clients max, no takeover while armed |
| ADC SPI | **Enable the ADS1262 checksum byte** (INTERFACE 0x05), gated on a bench throughput run |
| Sample rate | **38,400 SPS** stays |
| SD download | Over HTTP while IDLE, from the browser and the desktop app |

## 3. Sub-projects and order

Each sub-project gets its own implementation plan, PR and verification.

| # | Sub-project | Depends on | Hardware needed |
|---|---|---|---|
| SP1 | **Protocol v3 core**: constants, golden vectors, Python/C++/JS libraries and tests | — | No |
| SP2 | **Stand simulator** `tools/stand_sim.py`: WebSocket + HTTP, full state machine | SP1 | No |
| SP3 | **Firmware**: core swap, ADC checksum, arm key, GPTimer cutoff, remote state machine, comms, WiFi/HTTP/WS, SD download, embedded web UI | SP1 | Yes (bench) |
| SP4 | **Browser dashboard**, phone-first, embedded in firmware | SP1, SP2 | No (sim) |
| SP5 | **Desktop app rebuild**: transport layer, Operate/Captures/Calibration/Settings | SP1, SP2 | No (sim) |
| SP6 | **Bluetooth build flag**: firmware SPP + desktop serial transport | SP3, SP5 | Yes |

The order is SP1 → SP2 → (SP3 ∥ SP4 ∥ SP5) → SP6. SP3 must pass the bench checklist (§13) before any live fire.

## 4. Hardware changes

1. **Arm key.** A keyed (or guarded toggle) switch in series with the pyro supply, upstream of both MOSFETs. OFF physically removes ignition energy, whatever the software does.
2. **Arm sense: GPIO34** (input-only, ADC1_CH6; ADC1 stays usable with WiFi on). It reads the **switched** pyro supply through a resistor divider and a 100 nF filter, scaled so the maximum supply gives at most 3.0 V at the pin.
   - Because it measures voltage rather than switch contacts, the firmware also reports the pyro bus voltage.
   - `ARM_SENSE_PIN`, the divider ratio and the ON/OFF thresholds (with hysteresis) live in `config.h`.
   - **Pyro supply: 3S LiPo** (9.0–12.6 V, 11.1 V nominal).
     - Divider: R1 = 33 kΩ (supply side), R2 = 10 kΩ (to GND), so 12.6 V reads as 2.93 V. Read with `analogReadMilliVolts()` at 11 dB attenuation.
     - Key **ON** when the bus is above 6.0 V; key **OFF** below 4.0 V (hysteresis).
     - **Low-battery warning** (STATUS + UI) below 10.5 V (3.5 V/cell).
     - ARM is refused below 9.0 V (detail `PYRO_LOW`).
   - The firmware treats the key as ON only above the ON threshold for 50 ms (debounced).
3. **Existing items still to be confirmed:**
   - gate pull-downs (GPIO12 is a strapping pin)
   - the LED/buzzer pins (`TODO: confirm` in `config.h`)

## 5. Firmware architecture (SP3)

### 5.1 Tasks and cores

| Task | Core | Prio | Role | WDT |
|---|---|---|---|---|
| `adcTask` | **1** | 21 | Busy-poll DRDY, 7-byte read, checksum, frame ring, telemetry ring | yes |
| IDF WiFi | 0 | 23 | — | — |
| IDF esp_timer | 0 | 22 | (no longer used for the pyro cutoff, §5.3) | — |
| IDF lwIP tcpip | 0 | 18 | — | — |
| `stateTask` | 0 | 10 | 2 ms tick: state machine, button, arm sense, LEDs, buzzer, `Ignition::update()` backup | yes |
| `commsTask` | 0 | 8 | Parse/auth commands, ACK, STATUS 10 Hz, DATA 20 pkt/s, EVENT | yes |
| IDF httpd | 0 | 6 | HTTP, WebSocket RX, file download | — |
| `sdTask` | 0 | 3 | Frame ring → SD (CSV + burst). Owns the SD mutex while writing | no (by design) |
| `diagTask` | 0 | 1 | 5 s serial heartbeat (moved off core 1) | no |

- `loop()` runs on core 1, and `adcTask` starves it, so `loop()` deletes its own task after `setup()`.
- Task-WDT idle monitoring stays off. `stateTask` sits above comms and SD, so neither network traffic nor a card stall can delay an abort.

### 5.2 Data paths

```
adcTask ──► frame ring (128 KB, SPSC) ──► sdTask ──► SD (ARROW_nnnn.csv decimated; BURST_nnnn.bin full rate)
       └──► telemetry ring (SPSC, 1200 Hz means) ──► commsTask ──► DATA packets (WS / SPP)
```

- **Telemetry decimation happens in `adcTask`:** a boxcar mean of 32 samples gives 1200 Hz, at the cost of one add per sample and one push per 32. Live telemetry therefore never stalls behind an SD write.

### 5.3 Ignition hardening

- The gates are driven LOW before `pinMode` (unchanged).
- **The pyro cutoff moves to a GPTimer alarm ISR** (`driver/gptimer.h`, IRAM, direct GPIO W1TC register writes).
  - `esp_timer` dispatches through a task (ISR dispatch is not enabled in core 3.3.10), and the WiFi task (prio 23) can preempt that task.
  - The GPTimer is armed before the gates energise. If arming fails, the stand refuses to fire (same contract as today).
- `Ignition::update()` stays as a millis()-based backup in `stateTask`.
- `forceSafe()` lowers the gates first, then stops the timer.

### 5.4 ADC SPI checksum

- Set `INTERFACE = 0x05` (STATUS + checksum, which is also the reset default). Each RDATA1 read becomes 7 bytes: `[op][STATUS][D1..D4][CHK]`.
- Valid when `(D1+D2+D3+D4+0x9B) & 0xFF == CHK` (datasheet §9.4.7.3.3).
- **Time budget:**
  - SPI runs at 4 MHz, so each byte costs 2 µs.
  - The read grows from 12 µs to 14 µs, against a 26 µs sample period.
  - The ADC's conversion rate is unaffected.
- **On a mismatch:**
  - no re-read, because a re-read would eat the next sample's time
  - substitute the previous good sample
  - set a new frame flag `BURST_FLAG_CHK_ERR = 0x0010`
  - increment `g_adcChkErrors`, which is reported in STATUS
  - `decode_burst.py` learns the flag
- The `static_assert` from PR #5 is updated to the 7-byte frame.
- A compile-time switch `ADS_USE_CHECKSUM` (default 1) falls back to `0x04` with 6 bytes.
- **Gate:** `throughput_test` with the checksum enabled must show ≥ 37,600 SPS achieved, 0 drops and 0 timeouts over 60 s. If it fails, ship with `ADS_USE_CHECKSUM 0` and record why.

### 5.5 Boot self-test

The stand runs these at boot. Any failure puts it in **FAULT**, where ARM is refused and the reason is shown in STATUS.
- CRC-32 of `"123456789"` == `0xCBF43926`
- an RFC 4231 HMAC-SHA256 vector
- INTERFACE/MODE1/MODE2 read-back matches the expected values
- ADC ID OK
- `secrets.h` present and not the example key

## 6. Protocol v3 (SP1)

### 6.1 Frame

All multi-byte fields are little-endian.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | sync `0xAA 0x55` |
| 2 | 1 | `ver` = 3 |
| 3 | 1 | `type` |
| 4 | 2 | `seq`: per direction, per connection, starts at 0, wraps |
| 6 | 2 | `len`: payload length, ≤ 1024 |
| 8 | len | payload |
| 8+len | 4 | **CRC-32** (IEEE: reflected poly 0xEDB88320, init/xorout 0xFFFFFFFF, i.e. Python `zlib.crc32`) over bytes `[2, 8+len)` |

- **Transport framing:**
  - WebSocket: one frame per binary message.
  - Bluetooth SPP: a byte stream. The receiver resyncs on `AA 55` after any CRC or length failure.
  - Every rejected frame increments `rx_crc_errs` or `rx_len_errs`.
- **Implementations:**
  - C++: a portable table-driven CRC-32 and a portable SHA-256/HMAC, with **no Arduino or ESP-IDF dependency**, so host tests exercise exactly the device code.
  - Python: `zlib` / `hmac` / `hashlib`.
  - JS: hand-written CRC-32, SHA-256, HMAC and PBKDF2.

### 6.2 Integrity layers

| Layer | Mechanism |
|---|---|
| Corruption | CRC-32 per frame; drop and count bad frames |
| Loss / duplication | `seq` gaps counted per direction. The stand de-duplicates commands by `seq`: a repeated seq gets the cached ACK resent and is not re-executed. DATA carries a running sample index, so the client detects lost telemetry exactly |
| Lost commands | Every command is ACK/NAK'd. Clients retry ×3 at 300 ms **with the same seq and bytes**, except **FIRE, which is never auto-retried** |
| Spoofing / replay | HMAC-SHA256 (truncated to 16 bytes) on CLAIM, ARM and FIRE, bound to a stand-issued single-use nonce. Constant-time compare |
| ABORT | The 16-byte session nonce is echoed (constant-time compare, no HMAC) |
| Liveness | Client heartbeat at 5 Hz. The stand declares the link lost after **1.5 s** of silence from the controller |

**MAC:** `mac = HMAC-SHA256(K, type ‖ seq_le16 ‖ payload_without_mac)[0:16]`.

**Key:**
- `K = PBKDF2-HMAC-SHA256(passphrase, salt="ARROW-psk-v3", iter=20000, dkLen=32)`.
- The stand stores K only, generated into `secrets.h` by `tools/make_secrets.py`.
- Clients derive K once from the passphrase and keep K, never the passphrase.

**Nonces:** 16 bytes from `esp_fill_random`. The hardware RNG is fully seeded while the radio is on.
- A **claim nonce** is consumed by CLAIM.
- An **arm nonce** expires 10 s after issue if no ARM uses it. On a valid ARM it becomes the **session nonce**.
- FIRE must carry the session nonce, and ABORT must echo it.
- The session nonce is destroyed when the stand returns to IDLE, on reboot, and on lease loss.

### 6.3 Messages

**Stand → client**

| Type | Name | Payload |
|---|---|---|
| 0x01 | HELLO | `proto u8, fw_build u32, mac[6], client_id u8, role u8 (0 spectator / 1 controller), sample_rate u32, telem_rate u16, countdown_s u16, warn_s u16, arm_window_s u16, pulse_ms u16, postburn_s u16, cal_offset i32, cal_scale f32 (N/count), max_clients u8` |
| 0x02 | STATUS (10 Hz) | `uptime_ms u32, state u8, flags u16, state_remaining_ms u32, pyro_bus_mv u16, adc_sps u32, adc_chk_errs u32, drdy_miss u32, ring_drops u32, pga_alm u32, ref_alm u32, rx_crc_errs u16, rx_seq_gaps u16, last_abort_reason u8, echo_client_ms u32` |
| 0x03 | DATA (20/s) | `first_t_us u32, sample_index u32, decim u16, n u16, mean_raw i32[n]` (n = 60 at 1200 Hz) |
| 0x04 | EVENT | `t_us u32, code u8, arg i32` |
| 0x05 | NONCE | `purpose u8 (0 claim / 1 arm), nonce[16], expires_ms u16` |
| 0x06 | ACK | `acked_seq u16, acked_type u8, result u8, detail u8` |

**STATUS `flags` bits:**

| Bit | Meaning |
|---|---|
| 0 | key_on |
| 1 | sd_ok |
| 2 | adc_ok |
| 3 | burst_writing |
| 4 | you_are_controller |
| 5 | controller_present |
| 6 | download_active |
| 7 | fault |

`echo_client_ms` echoes the last heartbeat timestamp, so clients can compute round-trip time.

**Client → stand**

| Type | Name | Payload | Auth | Who / when |
|---|---|---|---|---|
| 0x40 | HEARTBEAT | `client_ms u32` | — | any; not ACK'd |
| 0x41 | CLAIM_REQUEST | — | — | any, while no lease is held → NONCE(claim) |
| 0x42 | CLAIM | `nonce[16], mac[16]` | HMAC | → lease granted |
| 0x43 | RELEASE | — | lease | controller, IDLE only |
| 0x44 | ARM_REQUEST | — | lease | controller, IDLE → NONCE(arm) |
| 0x45 | ARM | `nonce[16], arm_window_s u16, mac[16]` | HMAC | controller |
| 0x46 | FIRE | `nonce[16], mac[16]` | HMAC | controller, ARMED |
| 0x47 | ABORT | `nonce[16]` | echo | controller, any state (no-op in IDLE) |
| 0x48 | TARE | — | lease | controller, IDLE |
| 0x49 | SET_CALIB | `offset i32, scale f32` | lease | controller, IDLE; persisted to NVS |
| 0x4A | GET_STATUS | — | — | any |

**ACK `result` codes:** 0 OK, 1 REJECTED, 2 BAD_AUTH, 3 BAD_STATE, 4 NOT_CONTROLLER, 5 BAD_NONCE, 6 BAD_LENGTH, 7 BUSY, 8 FAULT.

**`detail` / abort reason codes:** KEY_OFF, PYRO_LOW, LINK_LOST, WINDOW_EXPIRED, BUTTON, CLIENT_ABORT, ADC_FAULT, NONCE_EXPIRED, DOWNLOAD_ACTIVE, SELFTEST_FAIL.

## 7. Safety state machine (SP3)

The state enum is shared by all three implementations (C++, Python, JS):
`IDLE=0, ARMED=1, COUNTDOWN=2, FIRING=3, POSTBURN=4, FAULT=0xFF`.

| From | Event | Guards | To | Actions |
|---|---|---|---|---|
| IDLE | ARM (valid HMAC, arm nonce) | controller, key ON, link OK, ADC OK, no download, not FAULT | ARMED | start window (default 60 s); nonce becomes session nonce; EVENT ARMED |
| ARMED | FIRE (valid HMAC, session nonce) | key ON, link OK, window not expired | COUNTDOWN | 20 s countdown; red LED; EVENT COUNTDOWN_START |
| COUNTDOWN | T-5 s | — | COUNTDOWN | buzzer on; EVENT WARNING |
| COUNTDOWN | T-0 | key ON, link OK | FIRING | arm GPTimer cutoff, then gates HIGH (2 s pulse); open burst window; EVENT IGNITION |
| FIRING | capture window ends (7 s) | — | POSTBURN | EVENT BURST_CLOSED |
| POSTBURN | 20 s elapsed | — | IDLE | destroy session nonce |
| ARMED, COUNTDOWN | ABORT (echo) / button / key OFF / link lost / window expiry / fault | — | IDLE | **`forceSafe()`**; EVENT ABORT(reason) |
| FIRING | ABORT (echo) / button / key OFF | — | POSTBURN | **`forceSafe()`**, cutting the pulse; the burst capture continues |
| any | self-test or ADC failure | — | FAULT | **`forceSafe()`**; reboot to clear |

- **ABORT in IDLE or POSTBURN** is ACK'd OK as a no-op, because the gates are already off. In POSTBURN it does not shorten the post-burn logging.
- **Link loss during FIRING does not cut the pulse.** It is already committed and hardware-timed.
- **Lease:**
  - It is held until the controller disconnects, RELEASEs in IDLE, or misses heartbeats for 1.5 s. A missed-heartbeat loss in ARMED or COUNTDOWN aborts with LINK_LOST.
  - Nobody can CLAIM while a lease is held.
  - Spectators receive HELLO, STATUS, DATA and EVENT, and any command from them is NAK'd NOT_CONTROLLER.
- **Host-testable:** the state machine is a pure C++ class with an injected clock and an IO interface. Gates, LEDs, buzzer, key sense and button are behind that interface, and the host tests cover every row of the table above.

## 8. WiFi, HTTP and WebSocket (SP3)

- **softAP:**
  - SSID `ARROW-Stand`, WPA2-PSK (passphrase in `secrets.h`), channel configurable, max 3 stations
  - IP 192.168.4.1
  - `esp_bt_controller_mem_release` stays in the WiFi build
- **Captive portal:** `DNSServer` answers every name with 192.168.4.1. `/generate_204`, `/hotspot-detect.html` and `/connecttest.txt` redirect to `/`, so phones offer to open the dashboard on join.
- **`esp_http_server`** (core 0, prio 6):

| Endpoint | Behaviour |
|---|---|
| `GET /`, `/app.js`, `/app.css` … | Embedded gzipped assets (`Content-Encoding: gzip`) |
| `GET /ws` | WebSocket, binary v3 frames; up to 3 sessions |
| `GET /api/files` | JSON `[{name, size}]` of `ARROW_nnnn.csv` and `BURST_nnnn.bin/.json`. **IDLE only**, otherwise HTTP 409 |
| `GET /files/<name>` | Streamed in 4 KB chunks with `Content-Disposition: attachment`. The name must match `^(ARROW_\d{4}\.csv\|BURST_\d{4}\.(bin\|json))$`, otherwise 404 (no path traversal). **IDLE only**, otherwise 409 |

- **SD concurrency:**
  - One FreeRTOS **SD mutex**, taken by `sdTask` per write batch and by the download handler per 4 KB chunk. The ring absorbs about 0.85 s of contention.
  - While a download is active, ARM_REQUEST is NAK'd BUSY/DOWNLOAD_ACTIVE.
  - Downloads are refused once the stand leaves IDLE.
- **Embedded assets:**
  - `esp32_firmware/web/` holds plain HTML/CSS/JS (no framework, no npm).
  - `tools/build_web.py` gzips them into `web_assets.h`. The generated file is committed, so `arduino-cli compile` needs no extra step.
  - A test regenerates the header and fails if the committed one is stale.

## 9. Bluetooth build (SP6)

- `TRANSPORT_BT` (in `config.h`) replaces WiFi with Bluetooth Classic SPP via `BluetoothSerial`. One client, the desktop app.
- The same v3 byte stream, with resync on `AA 55`.
- No web UI, no file download.
- The BT controller memory is kept (no `mem_release`). The frame ring falls back to its smaller capacity, which is logged at boot.
- `BluetoothSerial` is deprecated in arduino-esp32 4.0, so this build pins core 3.x. That is recorded in `esp32_firmware/README.md`.

## 10. Browser dashboard (SP4)

- **Files:** `esp32_firmware/web/` containing `index.html`, `app.css`, `app.js` (UI), `protocol.js` (framing, ACK tracker, heartbeat), `crypto.js` (CRC-32, SHA-256, HMAC, PBKDF2) and `plot.js` (a canvas rolling plot).
- **Pure-JS crypto is required.** Pages served over plain `http://` are not a secure context, so `crypto.subtle` and the Wake Lock API are unavailable.
- **First run:** enter the passphrase. K is derived (PBKDF2, about 0.2–0.5 s on a phone) and stored in `localStorage`; the passphrase is not stored. A "Forget key" option exists in settings.
- **Layout, mobile first:**
  - Portrait: status strip (link/RTT, state chip, arm key + pyro bus V, SD, ADC), then a big countdown, the live thrust plot (N vs s, 10 s window), and a bottom action bar in the thumb zone.
  - Landscape: plot left, controls right.
- **Actions:**
  - One primary action per state: IDLE → **ARM**; ARMED → **HOLD TO FIRE** (1.5 s press-and-hold with a progress fill and `navigator.vibrate`); COUNTDOWN and FIRING → **ABORT**, full-width, the largest control.
  - Disabled actions state why ("Arm key is OFF at the stand").
  - Each command shows pending → OK/NAK inline, with the cause and how to fix it.
  - Spectators see a "View only — another device is in control" banner and no action bar.
- **Screen lock:**
  - Before ARM, a "Keep this screen on" banner shows, because Wake Lock is unavailable.
  - On `visibilitychange` → hidden, heartbeats stop and the stand aborts within 1.5 s.
  - The UI explains this before arming and, if it happens, after the abort.
- **After the burn:**
  - A summary card computed from the 1200 Hz stream: peak N, burn time (2 % of peak threshold, as in `analysis.py`), approximate impulse and motor class.
  - A **Files** sheet (IDLE only) lists the SD files with download buttons.
- **Accessibility and style:**
  - High-contrast light theme by default, dark optional; contrast ≥ 4.5:1
  - state shown as text + icon + colour
  - tabular digits for all numbers
  - touch targets ≥ 48 px
  - `prefers-reduced-motion` respected
  - SVG icons, no emoji

## 11. Desktop app (SP5)

- **Layering:**
  - `core/protocol_v3.py` (pure: framing, CRC, HMAC, message codecs)
  - `core/link/` (`Transport` interface: `WebSocketTransport` via QtWebSockets, `SerialTransport` via pyserial)
  - `LinkWorker(QObject)` in its own `QThread` event loop: ACK tracker, retries, heartbeat, lease/nonce handling
  - UI updates **only via Qt signals**
- **Screens:** a left sidebar with **Operate**, **Captures**, **Calibration** and **Settings**.
  - **Operate:** the same layout logic as the browser: status bar, live plot, sequence stepper, countdown, ARM / HOLD TO FIRE / ABORT. **Esc and Space send ABORT** whenever the stand is armed or beyond.
  - **Captures:** open a local `BURST_nnnn.bin` or download from the stand (`/api/files` over WiFi). It auto-detects pre-fix captures (no `ads_interface`) and offers recovery (reusing `decode_burst.py`). Burn-window shading, peak marker, crosshair; impulse, peak, average, burn time and class via `analysis.py`; export `.eng`/`.csv`/`.png` via `exporter.py`.
  - **Calibration:** a stepwise known-mass wizard (tare, then 5/10/20/40 kg, loading and unloading). It fits N/count with a linear fit and shows residuals, then SET_CALIB to NVS.
  - **Settings:** link type (WiFi address or BT COM port, with the existing SPP auto-detect), passphrase → derived key in the user config directory (never in the repo), theme.
- **Shared look:** `design_tokens.json` (colours, state names, spacing) feeds both the desktop QSS and the web CSS variables.
- **Removed:** the old Pico protocol, the ARM/FIRE panel and `config_shared.py` constants that v3 supersedes.

## 12. Secrets

- `esp32_firmware/secrets.h` is **gitignored**. `secrets.example.h` is committed with an obviously invalid key that the boot self-test rejects.
- `tools/make_secrets.py` takes the WiFi passphrase and the control passphrase and writes `secrets.h` (WPA2 passphrase plus the derived K).
- The control passphrase should be ≥ 12 characters. The WiFi passphrase must differ from it.

## 13. Testing and verification

**Golden vectors** (`tests/vectors/protocol_v3.json`, generated by a Python script that also emits `vectors.h`):
- CRC-32 check value
- RFC 4231 HMAC cases
- PBKDF2-HMAC-SHA256 known answers
- encoded frames for every message type
- MAC'd ARM/FIRE examples

| Layer | Tests |
|---|---|
| Python (`pytest`) | Codec round-trip and vectors; CRC/len rejection and resync; ACK tracker retry/dedup; never-retry FIRE; lease and nonce handling; desktop integration against `stand_sim` (link drop mid-countdown, NAK paths, replayed/stale FIRE, spectator commands rejected) |
| C++ host (MinGW `g++`) | Protocol codec + vectors; the **state machine table in §7, row by row**; nonce single-use/expiry; dedup by seq; checksum verification and substitution |
| JS (`node --test`) | `crypto.js` and `protocol.js` against the same vectors |
| Firmware build | `arduino-cli compile` for the WiFi and BT builds; stale `web_assets.h` check; `static_assert`s |
| Simulator E2E | Phone-sized browser against `stand_sim`: arm → hold-to-fire → countdown → abort; screen-hidden abort |

**Bench checklist** (SP3 sign-off, igniter replaced by a lamp or dummy load):
1. `throughput_test` with the checksum: ≥ 37.6 kSPS, 0 drops, 0 timeouts over 60 s. **Repeat with WiFi on and a phone streaming.**
2. Load-cell noise floor with WiFi off vs on, the phone streaming, and TX at max. Look for RF coupling into the bridge and supply droop on AVDD.
3. Pulse width on a scope: 2000 ms ± 5 ms with WiFi under load. A stalled `stateTask` still cuts at the GPTimer.
4. Arm key OFF in each of ARMED/COUNTDOWN/FIRING → gates LOW immediately; ARM refused while OFF.
5. Button in ARMED/COUNTDOWN/FIRING → abort.
6. Pull the phone out of range, or lock its screen, mid-countdown → abort within 1.5 s.
7. Replay a captured FIRE frame; FIRE from a spectator; FIRE with a wrong key → all NAK'd, no countdown.
8. Download a full `BURST` file (~1.1 MB for 7 s at 38.4 kSPS) and a multi-MB `ARROW` CSV over WiFi in IDLE; ARM is refused during the download, and the idle CSV logging shows no ring drops.
9. Boot with the example `secrets.h` → FAULT, ARM refused.

## 14. Risks and open questions

- **iOS captive-portal sheet** is a restricted web view: `localStorage` may not persist and it closes on network change. The portal page tells you to open `192.168.4.1` in Safari or Chrome.
- **RF and ADC:** WiFi TX on the same board as a µV-level bridge signal. Measured in bench item 2. Mitigations if needed: lower TX power (`WiFi.setTxPower`), shielding, or routing the bridge leads away from the antenna.
- **Pyro supply** is a 3S LiPo (§4). The divider resistors must be fitted exactly as specified, or the thresholds in `config.h` must be updated to match.
- **The 38.4 kSPS noise floor** (≈ 2 N rms per datasheet Table 8-2) stays a known limitation. Post-processing filtering in Captures is the mitigation.
- **Phone screen lock** aborts a countdown. It's intentional, and it is surfaced in the UI.
- **Download blocking:** a spectator can block arming by downloading files. Accepted, because the AP is WPA2-protected.

## 15. Out of scope

Internet/cloud sync, multi-stand support, telemetry encryption, OTA firmware update, BLE, and remote firmware configuration beyond calibration.
