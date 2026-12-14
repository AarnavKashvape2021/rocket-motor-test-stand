# ARROW wireless link: design

- **Status:** draft for review
- **Date:** 2026-12-11
- **Branch:** `feat/wireless-link`, cut from `feat/protocol-v3` at 65a5db3
- **Builds on:** `2026-10-05-arrow-remote-link-design.md` (the "remote-link spec"). Where the
  two disagree, this document wins. Anything this document does not mention keeps the
  remote-link spec's decision (HMAC on CLAIM/ARM/FIRE, nonces, the controller lease, CRC-32
  frames, the arm key, abort semantics).
- **Hardware:** TEST STAND DAQ PCB rev A with the ESP32 DevKit v1 (WROOM-32).

## 1. What this is and why

Today the stand is driven over USB serial: you type `FIRE` in a serial monitor, so the
laptop has to be cabled to the stand. The desktop app still speaks the retired Pico
protocol and cannot talk to the ESP32 at all. The firmware has no radio code: the
protocol v3 library compiles but the linker drops it.

The user wants the laptop app to run the stand over the air:

1. The stand boots, runs its LED and buzzer self-test, then **waits for the app to
   connect**.
2. Only once the link is up does it run the real initialisation: SD card, ADC, offset
   calibration, tare, register check.
3. From then on it sends **load-cell readings and the health of every subsystem about once
   a second**.
4. **ARM and FIRE move to the wireless link.** The USB `FIRE` command goes away.
5. **While firing, the stand goes radio-silent without dropping the connection.** Radio
   transmit bursts pull current in pulses; the user wants nothing disturbing the 5 V rails
   (and the load cell's excitation and reference with them) while the motor burns.
   Dropping the link instead would cost a reconnect storm right after the burn.
6. **After the burn, while the SD card is flushed, the stand sends the whole capture to the
   app.** The app also gets a **button to download the firing data** from the stand.

Why: the operator stands well back from a live motor. A cable run is a trip hazard and a
path for fault current, and the serial-monitor workflow cannot show the stand's health or
get the data off the card without pulling it.

## 2. Branches

- `feat/wireless-link` is the **main line** from now on. All new work lands here, and it is
  the branch that eventually replaces `main`.
- `feat/protocol-v3` stays as the **wired fork**: USB-serial `FIRE`, no radio. It is frozen
  as a fallback that is known to work on PCB rev A. Bug fixes that matter to both get
  cherry-picked across.
- The pull request is `feat/wireless-link` into `main`. It is a draft until the bench
  checks in section 15 pass. Because `feat/protocol-v3` was never merged, the diff also
  carries PR #5 (the ADS1262 framing fix and SF2 follow-ups) and the PCB rev A pin map.
  Merging it retires `main`'s old DevKit pin map, which must never be flashed onto the PCB.

## 3. Goals, non-goals, anti-goals

**Goals**
1. The desktop app connects to the stand over WiFi and runs the whole test from there:
   initialise, watch, tare, arm, fire, abort, collect the data.
2. Boot is split in two. The stand does nothing that touches the load cell until the app is
   connected and can see each init step succeed or fail.
3. A 1 Hz status message carries the force reading and the health of every subsystem.
4. The stand transmits nothing for the whole firing window but stays associated, so the
   link is back within a second of the window closing.
5. The full-rate capture reaches the laptop automatically after every burn, checked
   end-to-end with a CRC. Any capture on the card can be fetched again on demand.

**Non-goals (this branch)**
- The phone browser dashboard (remote-link spec SP4). The protocol keeps it possible.
- The Bluetooth transport (remote-link spec SP6). The link layer is written so a second
  transport can be added without touching the session logic.
- A live high-rate plot. 1 Hz is the requirement; full rate arrives after the burn.
- Sampling the strain, pressure and NTC channels.

**Anti-goals (would be a failure even if it works)**
- Any path where a lost or garbled packet, a dropped link, or a confused app can energise
  a gate. Every safety rule in `CLAUDE.md` and the remote-link spec still holds.
- A radio that keeps talking during the burn, or that drops the link and spams reconnects.
- A stand that halts dark and silent on an init failure. With no cable, a halt you cannot
  see the reason for is useless; the stand must stay connected and say what failed.
- Losing the capture because a transfer was interrupted. The SD copy is the master; the
  transfer is resumable and verified.

## 4. Decisions

"User" rows were stated by the user (2026-12-11 or earlier). "Proposed" rows are Claude's
calls, open to correction.

| Topic | Decision | Source |
|---|---|---|
| Line of work | Wireless branch is the main line; wired branch kept as a fork | User |
| Boot | LED + buzzer self-test, wait for the link, then ADC/load cell/tare init | User |
| Telemetry | Readings + every subsystem's status at about 1 Hz | User |
| Commands | ARM and FIRE over the wireless link only | User |
| Firing | Radio silent, link kept up | User |
| After firing | Capture sent to the app alongside the SD flush; download button in the app | User |
| Transport | WiFi softAP hosted by the stand, WebSocket, as in the remote-link spec. Bluetooth later as a second transport | Proposed (user said "BL/WiFi") |
| "Link established" | A client holds the controller lease (authenticated CLAIM), not just a TCP connection | Proposed |
| Readings at 1 Hz | Mean, min and max force over the last second, plus the sample count, not one sample | Proposed |
| Quiet window | Starts at T-0 (gates on), ends when the burst file is closed and flushed, hard cap 20 s | Proposed |
| Transfer | In-band, client-pulled chunks with a whole-file CRC-32; the stand announces, the app pulls at once | Proposed |
| What is sent automatically | `BURST_nnnn.bin` + `BURST_nnnn.json`. The session CSV only on request | Proposed |
| Init failure | FAULT state with the reason, link stays up, "Retry init" allowed. No more dark halt | Proposed |
| ARM needs the SD card | Yes. Without it there is no capture to send | Proposed |
| Countdown length | Unchanged: `COUNTDOWN_DURATION_S` (30 s), warning in the last 5 s | Existing |
| Pulse cutoff | GPTimer ISR instead of `esp_timer`, because the WiFi task outranks the esp_timer task | Remote-link spec 5.3 |
| Core layout | ADC busy-poll moves to core 1 alone; WiFi, state, comms and SD on core 0 | Remote-link spec 5.1 |

## 5. Approaches considered

The quiet-while-connected requirement is what separates the options. No connected radio
is truly silent: something has to keep the association alive.

| Option | Quiet while firing | Capture transfer (~270 KB) | Other |
|---|---|---|---|
| **A. WiFi softAP on the stand** (picked) | App traffic stops both ways. The stand still sends beacons (~1-2 ms every 102 ms by default), MAC ACKs and ARP replies. Beacon interval and TX power are tunable | Under 1 s | No infrastructure needed; a phone dashboard stays possible; the protocol v3 work already assumes WebSocket |
| B. WiFi station, stand joins a laptop or phone hotspot | Quietest WiFi option: the stand only transmits ACKs for frames it receives | Under 1 s | Needs a hotspot on the field. Windows Mobile Hotspot and some phones refuse to start without an upstream connection |
| C. Bluetooth LE (NimBLE) | The stand answers every connection event (tiny packets, every 15-30 ms on Windows) unless the laptop accepts a slave-latency request | 5-15 s | `bleak` on Windows works but is fussy about GATT caches; no iPhone browser |
| D. Bluetooth Classic SPP | The master polls continuously; sniff mode is not under our control from Windows | 2-3 s | The old app's transport; `BluetoothSerial` is deprecated in core 4.0 |

**Why A:** it keeps every earlier decision (launch day without a laptop is still possible
later through the phone page), it moves the capture fastest, and its remaining transmit
activity can be cut further with two knobs: the beacon interval (set at AP start) and the
maximum TX power (changeable at runtime without dropping clients). Whether the remaining
beacons matter at all is measured on the bench (section 15, B2) before anything more is
done. If they do, B is the fallback; the session and protocol code do not change between
A and B, only the WiFi bring-up.

Bluetooth stays on the roadmap as a second transport. If it is built, BLE (C) suits the
quiet requirement better than Classic (D).

## 6. Boot sequence

**Phase 1: power-on, no link needed** (gates LOW throughout)

1. `ignition.begin()` first, as today: gates LOW, cutoff timer created.
2. Serial, BT memory release, frame ring allocation (before WiFi, so the 32 KB block is
   still contiguous).
3. LED and buzzer self-test (`LEDs::selfTest()`, unchanged).
4. Arm-key and pyro sense, calibration and session number from NVS. NVS writes happen
   here, before any task streams data.
5. SD card mounted (no file opened yet) and the ADC task created but parked, so the FAT
   layer's ~25 KB block and the task's stack also come from the heap while it is whole.
   As built, 2026-12-12: the first bench run left both to start-up and ran out of
   contiguous RAM (see the memory note in section 12).
6. WiFi AP, WebSocket server, comms task and state task start. Watchdog armed.
7. State **WAIT_LINK**. LEDs show "waiting for the app" (proposed: blue blinking once every
   2 s, green off). The ADC is held in reset and its task is parked; no file is open.

**Phase 2: runs once, when a client first takes the controller lease**

The state becomes **INIT** and a one-shot init task runs on core 1 (free until the ADC
task starts there). Each step sends an `INIT_STEP` event with a pass/fail result and a
value, so the app ticks off a checklist as it happens:

| Step | Pass condition | Value reported |
|---|---|---|
| SD mount, open the session CSV | mounted and writable | free space, MB |
| ADC reset, `verifyId()` | ID matches | ID byte |
| System offset cal (SYOCAL1) | completes | OFCAL, counts |
| Tare | two passes agree within `TARE_STABLE_COUNTS` | zero, counts; passes used |
| Register read-back | every register matches | mismatches |
| Start the ADC task, measure the rate for 1 s | within 2% of 4800 SPS | SPS |
| Pyro sense snapshot | informational | key, bus mV, battery mV, continuity |

- All pass: one chirp, state **IDLE**.
- Any fail: state **FAULT** with the failed step as the reason. The gates stay LOW, the
  link stays up, the LEDs show the fault pattern.
- **Retry init** (new command) reruns phase 2 from the top while the ADC task has not
  started yet. That covers the common case of a forgotten main battery. After the ADC task
  has started, recovery is a **REBOOT** command (IDLE or FAULT only).
- A missing pulse-cutoff timer is a permanent FAULT. Retry is refused; reboot is the
  only way out.
- If the link drops during INIT, init carries on (nothing in it can fire). The app reads
  the result from the next STATUS (it carries the init pass/fail bitmasks).
- The stand never returns to WAIT_LINK after phase 2. Later link drops follow section 8.
- The tare can be redone from the app in IDLE. That is a software tare: the mean of 2 s of
  the live stream. SYOCAL is only run at boot.

## 7. Status and readings at 1 Hz

One `STATUS` message per second (`STATUS_HZ = 1`, down from 10) to every connected client.
It replaces both the 10 Hz STATUS and the 20/s DATA stream of the remote-link spec. Each
message stands alone: counters are cumulative since boot, so a lost STATUS loses nothing
and the app works out rates by differencing.

| Group | Fields |
|---|---|
| Stand | uptime, state, flags, time left in the state, fault reason, last abort reason, init pass/fail bitmasks |
| Load cell | samples in the last second; mean, min and max raw counts over that second (untared); the tare offset and N/count scale in force |
| ADC | measured SPS, DRDY misses, PGA alarms, REF alarms, ADC resets |
| SD | mounted, free MB, write errors, ring drops, ring depth, worst write stall (ms), current burst number |
| Pyro | arm key, bus mV, main battery mV, continuity state and mV per channel |
| Link | controller RSSI, clients connected, RX CRC errors, RX sequence gaps, echo of the last heartbeat time (for RTT) |
| System | free heap, lowest free heap |

- **Why mean/min/max:** a single sample per second hides spikes and noise. With the three,
  the app shows the force, a min-max band, and a noise estimate, still at 1 Hz.
- The app converts counts to newtons with the offset and scale in the same message, so the
  displayed force always matches what the stand would log.
- **Not tied to the 1 Hz tick:** ACK/NAK replies, NONCE, and EVENT messages (state
  changes, init steps, key on/off, continuity changes, warnings) go out immediately.
- The client heartbeat stays at 5 Hz with a 1.5 s link timeout, as in the remote-link spec.

## 8. Arm, fire and the state machine

The remote-link spec's state machine (its section 7) is adopted, with the stand's current
guards and timings and three new states.

```
WAIT_LINK --lease--> INIT --pass--> IDLE --ARM--> ARMED --FIRE--> COUNTDOWN --T-0--> FIRING
                        \--fail--> FAULT                         (WARNING = last 5 s)   |
IDLE <-- POSTBURN <--capture window ends (12 s)-------------------------------------------/
```

- **ARM** (HMAC, arm nonce) from IDLE only. Guards: controller, arm key ON, pyro bus at
  least 9.0 V, continuity GOOD on at least one channel, ADC OK, SD OK, no transfer running,
  not FAULT. Opens the arm window (default 60 s).
- **FIRE** (HMAC, session nonce) from ARMED only, inside the window. The channels with
  continuity at this moment are latched and are the ones fired, as today. Starts the 30 s
  countdown; the last 5 s are the WARNING phase (red solid, buzzer).
- **Aborts back to IDLE with `forceSafe()`** from ARMED or COUNTDOWN: ABORT (nonce echo),
  arm key OFF, loss of continuity on a latched channel, link lost (1.5 s without a
  controller heartbeat), arm window expired, any fault.
- **FIRING:** ABORT or key OFF cut the pulse at once; the capture keeps running. Link loss
  does not cut the pulse (it is already committed and hardware-timed), and in FIRING the
  link is deliberately quiet anyway (section 9).
- **USB serial** keeps the boot log and the 5 s heartbeat. It accepts no ignition
  commands. Any byte received during ARMED/COUNTDOWN/FIRING still aborts or cuts the pulse,
  as today, as a local abort for whoever is at the stand with a laptop.
- The state machine becomes a pure C++ class with an injected clock and an IO interface
  (gates, LEDs, buzzer, key and continuity sense, link status), so every transition is
  covered by host tests before it runs on the board.

## 9. Radio quiet while firing

**When.** The quiet window opens at T-0, just before the gates energise, and closes when
the burst file is closed and flushed to the card (12 s capture plus the flush). A hard cap
of `QUIET_MAX_MS` (20 s) closes it even if the SD task hangs; the stand then reports the
SD problem.

**Both sides know the window in advance.** The FIRE ACK and the COUNTDOWN_START event
carry the countdown length and `QUIET_MAX_MS`. At T-0 the stand sends one last
`EVENT QUIET_START` and then goes silent.

As built, 2026-12-12: the T-0 frames (STATUS FIRING, EVENT IGNITION, EVENT QUIET_START) are
sent *forced*. The comms task sends only after the state task's whole tick, by which time
the window is open, and it drops anything unforced. On the first bench fires those frames
were dropped. The app never heard the window open, called the link lost after 3.5 s,
reconnected every ~4 s and lost control until the window closed. The C++ test driver now
queues frames and applies the same rule after each step, and a parity test covers it.

**During the window**
- The stand sends no STATUS, no EVENTs, no WebSocket pings. The captive DNS responder is
  paused. Optionally the WiFi TX power drops to `QUIET_TX_POWER` (runtime change, clients
  stay associated); the default leaves it unchanged until the bench shows it helps and
  that the link survives at range.
- The app stops its heartbeats and suspends its link-loss alarm until the cap plus 3 s.
- The stand still receives. An ABORT from the app is acted on immediately (pulse cut if
  still live) and ACKed straight away: an operator's abort outranks silence.
- What still transmits, and cannot be stopped without dropping the association: beacons,
  802.11 ACKs for any frame the laptop sends, and ARP or probe replies. The beacon interval
  is a config constant (`AP_BEACON_INTERVAL_TU`, default 100) for the bench to try longer
  values.

**After the window**
- `EVENT QUIET_END`, then STATUS resumes at 1 Hz and the app resumes heartbeats.
- The controller lease survives the window. If the app's heartbeats have not resumed 5 s
  after QUIET_END, the lease is released (POSTBURN does not abort on link loss) and the app
  re-claims when it reconnects. Nothing on the stand depends on the app after T-0.

**Proving it matters.** The full-rate capture now opens 2 s before T-0 (proposed; today it
opens at T-0). The stand knows T-0 in advance, so at T-2 s it publishes the burst window
early and the SD task starts the burst file. Every capture then holds 2 s of baseline
with the radio active, followed by the quiet window. The app computes the noise floor of
both stretches (the quiet one up to thrust onset) and shows them side by side. Bench
check B2 does the same comparison with no motor. An abort inside those last 2 s leaves a
short burst file, which is kept: it records what the stand saw when it was aborted.

## 10. Sending the capture to the app

**What is captured.** 2 s of pre-trigger plus the 12 s window at 4800 SPS in 4096 B
frames: about 66 frames, ~270 KB in `BURST_nnnn.bin`, plus the ~1 KB `BURST_nnnn.json` sidecar (rate, gain, tare, scale, gate
times). That does not fit in RAM next to the frame ring, so the SD file is the source and
the transfer reads it back.

**Automatic send after every burn.** When the SD task closes the burst it computes the
file's CRC-32 as it writes (no second pass), closes the sidecar, and the stand sends
`FILE_READY` (a FILE_INFO, section 11) for both files: kind, number, size, CRC-32. That is the "send it with the SD flush"
step. The app starts pulling at once:

- The app sends `FILE_READ(kind, number, offset, length)` requests, up to 8 outstanding, and the
  stand answers each with a `FILE_CHUNK(kind, number, offset, bytes)` of up to 1015 bytes (a chunk fills exactly MAX_PAYLOAD). Each
  frame already has its own CRC-32; a lost or bad chunk is simply re-requested.
- When the app has every byte it checks the whole-file CRC-32 against `FILE_READY`, writes
  the file, and marks the capture "verified". A mismatch re-fetches the file.
- An interrupted transfer resumes from the first missing offset after a reconnect. The SD
  copy is never deleted or modified by the transfer.
- Expected time over WiFi: about 1-3 s.

**The download button.** The app's Results tab gets:
- **Download firing data**: fetches the latest burst again (for when the automatic send was
  missed, or the app was not running).
- **Files on stand**: `FILE_LIST` returns every `BURST_*` and `ARROW_*` file with size;
  any of them can be downloaded the same way, including the session CSV.

**Rules on the stand**
- Transfers run only in IDLE, POSTBURN and FAULT (gates are LOW in all three, and after a
  fault the capture is exactly what you want; Monte Carlo found captures stranded when FAULT
  was excluded). ARM is refused while one is running (detail
  TRANSFER_ACTIVE). An ARM request cancels nothing; the app shows why it was refused.
- The SD task and the transfer share the card through one mutex. A transfer takes it per
  chunk; the ring (about 1.5 s of samples) absorbs the wait for the idle CSV logging.
- Only the controller may request files (spectators could otherwise block arming).
- File names on the card are matched against `BURST_\d{4,5}\.(bin|json)` and
  `ARROW_\d{4,5}\.csv` (number at most 65535, since the session counter can pass 9999);
  anything else is never listed or served. Requests name files by (kind, number), so no
  path can reach outside the card root.

**In the app:** a verified capture is saved to a per-test folder (section 13), decoded
with the existing `decode_burst.py` logic, and opened in Results with the existing
analysis (impulse, peak, burn time, class) and `.eng`/`.csv` export.

## 11. Protocol changes

Protocol v3 has never run on a stand, so it is edited in place (`ver` stays 3) in
`protocol/protocol_v3.json`; the generator rebuilds the C++, Python and JS definitions and
the golden vectors. Framing, CRC-32, HMAC, nonces and the lease are unchanged.

**States:** add `WAIT_LINK`, `INIT` and `WARNING` (the last 5 s of the countdown, which the
firmware already has as its own state). Firmware state codes come from the generated
header; the duplicate `STATE_*` list in `config.h` goes.

**Constants:** `STATUS_HZ` 10 → 1. Remove `DATA_PACKETS_HZ`, `TELEMETRY_RATE_HZ`,
`DATA_SAMPLES_PER_PACKET`. Add `QUIET_MAX_MS` 20000, `QUIET_RESUME_GRACE_MS` 5000,
`FILE_CHUNK_MAX` 1015, `FILE_WINDOW` 8, `PRETRIGGER_MS` 2000.

**Changed messages**
- `HELLO`: drop `telem_rate`; add `state`, `capture_s`, `pretrigger_ms`, `quiet_max_ms`.
- `STATUS`: redefined with the fields in section 7 (95 bytes).
- `DATA` (0x03): removed; the type number stays reserved.

**New stand → client messages**

| Type | Name | Payload |
|---|---|---|
| 0x07 | INIT_STEP | `step u8, result u8 (0 running / 1 pass / 2 fail / 3 info), value i32, value2 i32` |
| 0x08 | FILE_INFO | `kind u8, number u16, size u32, crc32 u32 (0 = not known), purpose u8 (0 listing / 1 ready), index u16, total u16` |
| 0x09 | FILE_CHUNK | `kind u8, number u16, offset u32, n u16, data[n]` (n at most 1015) |

- `kind`: 0 = `BURST_nnnn.bin`, 1 = `BURST_nnnn.json`, 2 = `ARROW_nnnn.csv`; `number` is
  `nnnn`. Files are named by (kind, number), never by a path string.
- "FILE_READY" in section 10 is a FILE_INFO with purpose 1 and a real CRC. A FILE_LIST
  reply is one FILE_INFO per file (purpose 0, `index` of `total`); listing does not read
  the files, so its `crc32` is 0, except the burst `.bin`, whose CRC is kept in its sidecar.
  (One message per file keeps the generator's simple field-plus-tail layouts.)

**New client → stand commands** (all need the controller lease; none need HMAC because
none can energise a gate)

| Type | Name | Payload | When |
|---|---|---|---|
| 0x4B | RETRY_INIT | — | FAULT from an init step, before the ADC task started |
| 0x4C | REBOOT | — | IDLE or FAULT |
| 0x4D | FILE_LIST | — | IDLE, POSTBURN or FAULT |
| 0x4E | FILE_READ | `kind u8, number u16, offset u32, len u16` | IDLE, POSTBURN or FAULT |
| 0x4F | SET_TIME | `unix_s u32, ms u16` | any; recorded in the session CSV and the burst sidecar |

**New events:** `QUIET_START`, `QUIET_END`, `INIT_DONE`, `CONTINUITY_CHANGED`,
`TRANSFER_DONE`. **New ACK/abort reasons:** `SD_FAIL`, `NO_CONTINUITY`, `CONTINUITY_LOST`,
`INIT_FAIL`, `CUTOFF_TIMER`, `NOT_READY`; `DOWNLOAD_ACTIVE` is renamed `TRANSFER_ACTIVE`.

**Retries, nonces and the lease.** Rules the Monte Carlo campaign added
(`docs/superpowers/2026-12-11-monte-carlo-report.md`); none changes a frame layout.
- Only a well-formed HEARTBEAT, or the CLAIM that grants control, restarts the lease clock.
  No other frame does, authenticated or not (a CRC-valid garbage frame once kept an armed
  stand alive past the 1.5 s timeout).
- A retry (same seq) is answered from the client's ACK cache (8 entries) and never re-run.
  Inside the quiet window the cached ACK is sent only for an ABORT, like a fresh one.
- A retried CLAIM_REQUEST or ARM_REQUEST whose first answer was OK also re-sends the
  outstanding nonce: the same one, never a fresh one (a late copy of the first NONCE would
  otherwise burn the new single-use nonce), and the arm nonce keeps its original expiry.
  The app re-sends the request byte for byte when the ACK arrived without its NONCE, up to
  ACK_RETRIES times, then reports a timeout. It acts on a nonce once, however many copies
  arrive.
- The app takes control back by itself (CLAIM_REQUEST at most every 2 s) whenever STATUS
  shows no controller, for example after a blackout longer than the lease.

## 12. Firmware changes

**Core and task layout** (from remote-link spec 5.1, adjusted)

| Task | Core | Prio | Role | WDT |
|---|---|---|---|---|
| `adcTask` | 1 | 21 | Busy-poll DRDY, read, frame ring; also the per-second mean/min/max | yes |
| IDF WiFi / lwIP | 0 | 23 / 18 | — | — |
| `stateTask` | 0 | 10 | 2 ms tick: StandCore (state machine, lease, nonces, auth, ACKs, events, 1 Hz STATUS, quiet gating), sense, LEDs, buzzer, `Ignition::update()` | yes |
| `commsTask` | 0 | 8 | TX queue to the WebSocket; FILE_LIST and FILE_CHUNK read from the card (every wait bounded: sends give up after 1 s, `WS_SEND_TIMEOUT_S`, and a client whose send fails is disconnected at once) | yes |
| IDF httpd | 0 | 6 | WebSocket sessions; received frames go to the state task's inbox | — |
| `initTask` | 0 | 4 | Phase 2 init, then deletes itself and starts `adcTask` | no |
| `sdTask` | 0 | 3 | Frame ring to SD, burst CRC, SD mutex (not watched: a wedged card costs data, not a reset) | no |
| `diagTask` | 0 | 1 | Serial diagnostic line every 5 s | no |
| `loop()` | 1 | 1 | Deletes itself at once; `adcTask` owns core 1 | no |

- The ADC moves to core 1 because the WiFi stack is pinned to core 0 in this core build.
- `stateTask` stays above comms and SD, so neither network traffic nor a card stall can
  delay an abort. The WiFi task outranks it, which is why the pulse cutoff moves to a
  **GPTimer alarm ISR** (IRAM, direct GPIO register writes), armed before the gates go live.
  `Ignition::update()` stays as the backup.

**New or changed modules**
- `link/` (new): `LinkSession` (pure C++: lease, nonces, seq de-dup, HMAC check, command
  routing; host-tested), `WsServer` (esp_http_server WebSocket glue), `FileServer`
  (FILE_LIST / FILE_READ against the card, name whitelist, SD mutex).
- `state_machine.*`: pure class with an IO interface, the new states, ARM/FIRE from the
  link, serial input reduced to the local abort.
- `init_sequencer.*` (new): phase 2 steps, each reporting through the event queue.
- `sd_logger.*`: SD mutex, running CRC-32 of the burst, wall-clock time in the sidecar.
- `ignition.*`: GPTimer cutoff.
- `config.h`: WiFi constants (`AP_SSID`, `AP_CHANNEL`, `AP_BEACON_INTERVAL_TU`,
  `QUIET_TX_POWER`), task table. Pins unchanged.
- `secrets.h` (gitignored) from `tools/make_secrets.py`: WPA2 passphrase and derived key.
  The example key is refused at boot (FAULT `SELFTEST_FAIL`).
- Shared state: a FreeRTOS queue carries events from the state, init and SD tasks to the
  comms task. STATUS is assembled from the existing atomics.

**Memory:** the ring is 32 KB (8 frames, about 1.5 s of SD stall at 4800 SPS against the
250 ms worst case seen), allocated before WiFi starts. The burst pre-trigger does not
depend on it: the capture window opens at T-2 s and frames are routed live. The build
leaves 273 KB of the WROOM-32's 320 KB DRAM free after globals.

As built, 2026-12-12. The first wireless build used a 64 KB ring (16 frames; 128 KB
before WiFi), mounted the SD card at start-up step 1 and created the ADC task at step 6.
On the bench that left 44 KB free by step 6 with the largest block at 1.6 KB. The ADC
task's 4 KB stack could not be allocated (0 SPS, INIT_FAIL), and the link stopped
carrying frames from just after the SD mount until the stand faulted and memory came
back. Fixes: the ring went to 8 frames, and the SD mount and the ADC task (parked until
step 6) moved to boot, before WiFi. The boot banner, every start-up step and the 5 s
diagnostic line now print free heap and the largest free block (`big=`).

## 13. Desktop app changes

The app keeps PyQt6 and pyqtgraph. The old Pico serial protocol goes, and so does the
tab-and-label layout: the app is redesigned around **cards** (user request, 2026-12-11).
Every reading the stand reports appears in a card instead of a console line.

**Look and layout** (mockup: https://claude.ai/artifact/NdGAmY8mCh2UQcxmu5hicf; three
screens, clickable)
- A dark left sidebar with icon + label navigation (Stand, Arm & Fire, Results,
  Calibration, Settings) and the connected stand's name and address at the bottom. It
  replaces the tab bar and the toolbar.
- Each screen has a title, a one-line explanation, and status pills at the top right:
  link quality (RSSI and round trip), "You are in control", and the stand state.
- **Dark theme** (user, 2026-12-11): a near-black sidebar (#15181C), a dark grey ground
  (#1E2227) and lighter grey cards (#353B45, 1 px #454D58 border), light text (#ECEFF3).
- **The ground follows the stand state** (user, 2026-12-11), as a flat tint that fades in
  0.6 s (no fade with reduced motion): grey in IDLE, amber in ARMED and COUNTDOWN, red in
  WARNING, FIRING and FAULT, blue in POSTBURN and while a capture downloads, green once a
  capture is verified, desaturated grey with no link. Cards stay the same colour, so text
  contrast never depends on the state. A setting turns the tint off.
- Cards: 16 px corners and a faint shadow. Each card has a title, a status chip (dot +
  word, never colour alone), one large reading in a monospaced font, a one-line caption,
  and label/value rows.
- Colours: green for OK, amber for "live or needs attention", red only for FIRE, ABORT and
  faults, blue for actions. Fonts: IBM Plex Sans for text and IBM Plex Mono for every
  number (OFL licence, bundled with the app and loaded with `QFontDatabase`).
- Qt mapping: a card is a `QFrame` with an object name styled in one app-wide QSS file;
  card grids are `QGridLayout`s that reflow by column count when the window is resized;
  plots are pyqtgraph with the same palette.
- **Activity** card replaces the console: newest first, one line per event with time, a
  coloured dot, a title and a plain-language detail, filters (All / Warnings / Commands),
  and Save log. The raw frame log stays available in Settings for debugging.

**Link layer** (`desktop_app/core/link/`, new)
- `WsTransport` on `PyQt6.QtWebSockets` (checked: present in PyQt6 6.9.1), behind a
  small `Transport` interface so a Bluetooth transport can slot in later.
- `LinkWorker(QObject)` in its own `QThread`: HELLO, CLAIM with the derived key, 5 Hz
  heartbeat, ACK tracking with 3 retries at 300 ms (never for FIRE), nonce handling, the
  quiet window, reconnect with backoff.
- `FileFetcher`: the windowed FILE_READ pull, resume after reconnect, whole-file CRC check.
- Everything reaches the UI through Qt signals only.

**Screens**
- **Stand:** a Thrust card (1 Hz force in N, min/max/samples, 5-minute trend with the
  min-max band, Tare now) beside a Stand state card (state, "Ready to arm" or why not,
  countdown/pulse/capture lengths, a button to Arm & Fire). Below: six subsystem cards
  (Load cell ADC, SD card, Arm key and pyro bus, Igniters, Wireless link, Stand system),
  then the Start-up checks card (the live init checklist, Retry init, Reboot) and the
  Activity card. Connecting (address, default 192.168.4.1) happens from the sidebar.
- **Arm & Fire:** a sequence stepper (Armed, Fire sent, Countdown, Firing, Transfer,
  Results). One large panel shows the current phase: the pre-arm checklist with ARM, then
  HOLD TO FIRE (1.5 s press), then the countdown with a full-width ABORT as the largest
  control; Esc and Space send ABORT whenever the stand is ARMED or beyond. During the quiet
  window the panel turns dark: "Firing · radio silent", the time until the stand reports
  back, and ABORT still available. Beside it: a Live checks card and a "What happens next"
  card.
- **Calibration:** a Current calibration card (N/count, where it is stored, difference
  from theoretical, date, fit error, tare, Tare now, Use the theoretical scale) and a
  Reading now card (grams and newtons, "Steady" chip). Below, the known-mass wizard:
  unload and tare, add weighed masses (one row each with reading, fit and error), check
  the fit (counts per gram, rms and worst error), then Save to the stand (SET_CALIB, IDLE
  only).
- **Results:** a transfer card (progress, then "received and verified", where it was
  saved); **Download firing data**; metric cards (class, impulse, peak, average, burn time,
  rise time); the thrust curve card; a Radio quiet check card (noise before T-0 vs during
  the quiet window); Export (.eng, .csv, .png); and a **Files on the stand** table with
  per-file download.

**Per-test folder:** `Documents/ARROW/tests/<date>_<time>_BURST_nnnn/` holding the `.bin`,
`.json`, decoded `.csv`, `.eng`, and an `events.log` of everything the link saw (init
report, state changes, status snapshots from the minute before T-0, aborts, transfer).

**Settings** (cards, stored on the laptop):
- Connection: stand address, Test link, link type (WiFi; Bluetooth later), connect on open.
- Control key: the passphrase is turned into the key once and the key is kept in the
  user's app-config folder, never in the repo; change passphrase, forget the key.
- Captures and files: test folder, download each capture automatically, open Results on
  arrival, also download the session CSV.
- Firing and alerts: Esc/Space abort (always on, shown locked), countdown sounds, warn on a
  weak link, hold-to-fire time.
- Display: state-following background on/off, force units for display (N, kgf, lbf;
  files stay in N).
- Stand and debugging: firmware and session, raw frame log, Retry start-up checks and
  Reboot (IDLE or FAULT only).

## 14. Suggested additions

Already folded into the sections above, because they cost little and close real gaps:

1. **Live init checklist and FAULT-with-reason** instead of the dark red-blink halt, plus
   **Retry init** and **Reboot** from the app (section 6).
2. **Mean/min/max force per second**, so 1 Hz still shows spikes and noise (section 7).
3. **Pre-arm checklist** in the app that says exactly why ARM is unavailable (section 13).
4. **Resumable, CRC-verified capture transfer** and a per-test folder with an event log
   (sections 10 and 13).
5. **SET_TIME** from the app, so files and sidecars carry real dates (section 11).
6. **Quiet-window noise comparison** in Results: noise before T-0 vs during the quiet
   window, so the silence is measured, not assumed (section 9).
7. **Software re-tare in IDLE** from the app (section 6).

Proposed for later, not in this branch's plan:

8. **Stand simulator** (`tools/stand_sim.py`, remote-link SP2): the stand's protocol and
   state machine in Python, so the app is developed and tested without the board. Strongly
   recommended; it is listed as phase 2 of the plan because the app work depends on it.
9. **Optional live stream** in IDLE (the old DATA message at 100-1200 Hz) for bench
   noise work, off by default.
10. **Igniter resistance** from the continuity voltages, shown per channel before ARM.
11. **Phone dashboard** (remote-link SP4) on the same WebSocket.
12. **Bluetooth LE transport** for when WiFi is not wanted (section 5).
13. **Post-burn safety timer** in the app: a "do not approach" countdown after a burn or a
    hang-fire (pulse cut with no thrust seen).

## 15. Testing and bench checks

**Automated, no hardware**
- Python (`pytest`): codec round-trips and golden vectors for every new message; the
  windowed file pull with drops, duplicates, reorders and a bad CRC; quiet-window handling
  in `LinkWorker`; the app against the stand simulator end to end (connect, init, arm,
  fire, quiet, transfer, abort paths, link drop in COUNTDOWN).
- C++ host tests (MinGW `g++`, as today): `LinkSession` (lease, nonces, de-dup, HMAC);
  the state machine row by row, including WAIT_LINK, INIT, FAULT and retry; the quiet
  window open/close/cap; file-name whitelist and chunk bounds.
- JS (`node --test`): regenerated definitions against the same vectors.
- Firmware build: `arduino-cli compile` with the WiFi build; heap budget printed at boot.

**Bench, igniter replaced by a dummy load** (sign-off before any live fire). Step by step,
with the measurements and a results sheet: `docs/superpowers/2026-12-12-bench-procedure.md`;
`tools/bench.py` does the timings, forged frames and noise figures.

| # | Check | Pass |
|---|---|---|
| B1 | Boot: self-test, WAIT_LINK pattern, app connects, every init step passes | IDLE in under 20 s after connect |
| B2 | Noise floor, 60 s each: WiFi off (wired fork build), AP idle, AP + app at 1 Hz, quiet window | Quiet is no worse than WiFi off; record all four |
| B3 | ADC with WiFi busy (file transfer running) | 4800 SPS within 2%, 0 drops, 0 DRDY misses over 60 s |
| B4 | Pulse width on a scope (or the gate timer, `esp32_firmware/tools/gate_timer`), also under a ping flood with a second client connected (no transfer can run in FIRING: ARM is refused during one and the radio is silent from T-0) | 5000 ms within 5 ms |
| B5 | Quiet window: laptop at operating distance | No disconnect; STATUS back within 1 s of QUIET_END |
| B6 | Capture sent automatically after a dummy fire | Verified CRC, matches the card byte for byte |
| B7 | Pull the laptop's WiFi mid-transfer, reconnect | Resumes, verifies |
| B8 | Link lost in ARMED and in COUNTDOWN | Back to IDLE, gates LOW within 1.5 s |
| B9 | Key OFF in ARMED, COUNTDOWN, FIRING; ABORT in each | Gates LOW at once |
| B10 | Init with the main battery off, then on, Retry init | FAULT with ADC reason, then IDLE |
| B11 | Replayed FIRE frame; FIRE with a wrong key; FIRE from a second client | All refused, no countdown |
| B12 | Example `secrets.h` | FAULT, ARM refused |
| B13 | Laptop stops reading mid-transfer and mid-file-list (sleep it, or walk it out of range) with a second client connected | No watchdog reset (boot log); the second client keeps getting STATUS |

## 16. Risks and open questions

- **The radio near a microvolt bridge.** WiFi TX is 240 mA peaks at full power, on the
  same board as a signal of a few microvolts at gain 32. The bridge is ratiometric to +5VA
  from a TPS7A4700, which rejects most supply ripple, so RF pickup on the cell leads is the
  likelier path. B2 decides. Fallbacks in order: lower TX power, longer beacon interval,
  station mode (option B), shielded cell leads.
- **Range at reduced TX power.** If `QUIET_TX_POWER` is lowered, the laptop may stop
  hearing beacons at distance and disconnect mid-capture. B5 at the real stand-off
  distance decides whether it is used.
- **The DevKit antenna** overhangs the PCB's top edge by about 5 mm, and the stand
  structure is metal. Orientation matters; B5 is run with the stand assembled.
- **Heap.** The first bench run ran out of contiguous RAM at start-up (section 12, memory
  note). After the fix, watch `big=` on the diagnostic line, above all during B3 (transfer)
  and with several clients connected.
- **Windows behaviour on a network with no internet.** Windows may flag the stand's AP as
  "No internet" and, with some settings, switch to another network. The app warns if the
  route to 192.168.4.1 disappears; the setup notes say to forget other networks or turn
  off auto-switching on the test laptop.
- **Open: is the 1.5 s link-loss abort in COUNTDOWN still wanted** now that the operator
  is on a laptop rather than a phone? It is kept (fail-safe) unless the user says otherwise.

## 17. Left to the builder

- Exact field order and widths in STATUS, and the numeric values of new enum members.
- LED patterns for WAIT_LINK, INIT and FAULT, within the existing three LEDs and buzzer.
- WebSocket details: path `/ws`, at most 3 sessions, binary frames only.
- Whether the init task and `loop()` share core 1 before `adcTask` starts.
- App layout and styling inside the four tabs, following the existing theme.

**Plan phases** (one plan file per phase, each with its own tests and review):
1. Protocol update: JSON, generator, Python/C++/JS libraries, vectors. No hardware.
2. Stand simulator. No hardware.
3. Desktop app: link layer, tabs, transfer, per-test folder. Tested against the simulator.
4. Firmware: core swap, GPTimer, pure state machine, init sequencer, link session, WiFi
   and WebSocket, 1 Hz status, quiet window, file server. Host tests, then the board.
5. Bench sign-off: B1 to B13, results recorded in the PR.
