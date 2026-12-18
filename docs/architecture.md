# Architecture

How the stand, the link and the desktop app fit together, and where each piece lives in
the repository. For a first build, start with [`getting-started.md`](getting-started.md).

## System overview

```
 Laptop (Windows)                              Stand (ESP32 DevKit on the DAQ PCB)
┌──────────────────────┐    WiFi, the stand's  ┌──────────────────────────────────────┐
│ desktop_app (PyQt6)  │    own network        │ comms task ── WebSocket server       │
│  Stand / Arm & Fire  │◄────────────────────► │ state task ── StandCore (C++)        │
│  Results / Calib.    │  protocol v3 frames   │ ADC task ── ADS1262 ── load cell     │
│  link worker thread  │  CRC-32, HMAC on      │ SD task  ── microSD (session, burst) │
└──────────────────────┘  CLAIM / ARM / FIRE   │ GPTimer ISR ── igniter gates         │
                                               └──────────────────────────────────────┘
                                                arm key (hardware) ── pyro bus ── igniters
```

- **The stand is in charge.** It runs the countdown, checks every guard, fires, captures and
  aborts on its own. The app asks; the stand decides. Losing the laptop aborts an armed
  stand after about 1.5 s of silence and never energises a gate.
- **The arm key is outside the software.** No firmware or app state can supply igniter
  current with the key out.
- **The SD card is the master copy** of every capture. The app receives a CRC-checked copy
  after each burn.

## Repository map

| Path | What it is |
|---|---|
| `esp32_firmware/` | Arduino sketch for the stand. `config.h` holds every pin and constant |
| `esp32_firmware/src/stand/` | `StandCore`: the state machine, guards, lease and quiet window, in portable C++17 |
| `esp32_firmware/src/protocol/` | Protocol v3 framing, CRC-32, SHA-256/HMAC, field codecs (generated definitions) |
| `esp32_firmware/web/` | The same protocol in JavaScript, for a future phone page |
| `esp32_firmware/tools/` | `decode_burst.py`, and bring-up sketches: `lc_test`, `spi_diag`, `throughput_test`, `gate_timer` |
| `protocol/protocol_v3.json` | The single definition of every message, field, enum and constant |
| `desktop_app/` | The operator app. `core/` has no UI code; `ui/` is PyQt6; `sim/` is the simulated stand |
| `tools/` | `stand_sim.py`, `make_secrets.py`, `gen_protocol.py`, `bench.py`, `monte_carlo.py`, `app_screenshots.py` |
| `tests/` | pytest suite, C++ host tests, JS tests, golden protocol vectors |
| `hardware/` | KiCad PCB and the printed enclosure |
| `data/` | Static fire captures and their analysis |
| `docs/` | These docs, plus the design specs and plans under `docs/superpowers/` |

## Firmware

### Boot and start-up checks

Start-up is split in two, so nothing touches the load cell until someone is watching.

**At power-on** (no link needed, gates LOW throughout):

1. `Ignition::begin()` runs first: both gates written LOW before they become outputs, and
   the pulse-cutoff timer created.
2. The frame ring is allocated while the heap is still in one piece.
3. LED and buzzer self-test; arm-key and pyro sensing start; calibration and the session
   number are read from flash.
4. The SD card is mounted and the ADC task created, still before the radio starts
   fragmenting the heap.
5. The WiFi access point (`ARROW-Stand`, 192.168.4.1), the WebSocket server and the tasks
   start. State **WAIT_LINK**: blue LED blinking every 2 s.

**When a client first takes control** (an authenticated CLAIM), state **INIT** runs the
checks, reporting each one to the app as it passes or fails:

| Step | Passes when | Reported |
|---|---|---|
| SD card | mounted, session CSV open | free space |
| ADC ID | the ADS1262 answers with its ID | ID byte |
| Offset calibration | system offset cal completes | OFCAL |
| Tare | two passes agree within 2500 counts | zero, passes used |
| Register check | all 9 written registers read back | mismatches |
| Sample rate | within 2 % of 4800 SPS over 1 s | SPS |
| Pyro sense | (information only) | key, bus and battery voltage, continuity |

All pass: **IDLE**. Any fail: **FAULT** with the reason, gates LOW, link kept up.
**Retry start-up checks** reruns them when the ADC never started (the usual cause is a
battery that was not connected); otherwise **Reboot**, available from IDLE or FAULT. A
missing cutoff timer or a build with the example secrets is a permanent fault: the stand
can never be armed.

### Tasks and cores

| Core | Task | Priority | Job |
|---|---|---|---|
| 1 | ADC | 21 | Busy-polls DRDY, reads the ADS1262, packs 4 KB frames into the ring. Alone on its core |
| 0 | State | 10 | Every 2 ms: StandCore tick, arm-key and continuity sensing, LEDs and buzzer, ignition backup check |
| 0 | Comms | 8 | WebSocket frames in and out, through queues. Never touches StandCore |
| 0 | HTTP server | 6 | WebSocket transport |
| 0 | Init | 4 | The start-up checks, once |
| 0 | SD | 3 | Drains the ring to the card; allowed to block |
| 0 | Diag | 1 | The 5 s serial heartbeat |
| any | GPTimer interrupt | (ISR) | Ends the igniter pulse by writing the gate register directly |

- **Why the state task outranks comms and SD:** an SD stall (up to 250 ms seen) or a stuck
  WebSocket send must never delay an abort, the countdown or the pulse cutoff.
- **Why the ADC stays below priority 22:** that is the esp_timer service task; a
  `static_assert` keeps it there.
- **Watchdog:** the ADC, state and comms tasks must feed the 8 s task watchdog. The SD task
  is deliberately not watched: a wedged card costs data, not a reset. After any reset the
  gate pull-downs hold the igniters off.
- **The ring:** 8 frames (32 KB), about 1.5 s of card stall at 4800 SPS. A full ring drops
  a frame and the next one is flagged, so a gap is never silent.

### The state machine

`esp32_firmware/src/stand/stand_core.cpp` holds every rule. It has no Arduino or ESP-IDF
code (the clock and all I/O are injected), so the same file runs in the host tests. Its
Python twin, `desktop_app/sim/stand_model.py`, drives the simulator and must change with
it.

```
WAIT_LINK ──claim──► INIT ──pass──► IDLE ──ARM──► ARMED ──FIRE──► COUNTDOWN ──T-5 s──► WARNING ──T-0──► FIRING
                       └──fail──► FAULT                                                                │ 12 s
              IDLE ◄────────────────────── POSTBURN (20 s) ◄──────────────────────────────────────────┘
```

| Command | Allowed from | Guards |
|---|---|---|
| ARM | IDLE only | Sender holds control (HMAC-signed, single-use nonce); start-up checks passed; SD card ready; arm key ON; pyro bus ≥ 9.0 V; continuity GOOD on at least one igniter; no file transfer running. Opens a 60 s arm window |
| FIRE | ARMED only, inside the window | HMAC-signed with the session nonce. Latches the channels with continuity at this moment; only those fire. Starts the 30 s countdown |
| ABORT | any live state | Echoes the session nonce. Always acted on, even in the quiet window |

**Aborts** (gates forced LOW, back to IDLE) from ARMED, COUNTDOWN and WARNING: ABORT from
the app, arm key OFF, a latched igniter losing continuity, the arm window expiring, 1.5 s
without a heartbeat from the controller, any fault, and any byte arriving on the USB serial
port. In FIRING, ABORT, key OFF or a serial byte cut the pulse at once and the capture
carries on; a lost link does not, because the pulse is already committed and timed by
hardware.

**Control.** Up to three clients can connect; one at a time holds control (the lease),
which it keeps with a 5 Hz heartbeat. Others can watch. Every command except taking control
and asking for status needs control, ABORT included; a spectator's laptop cannot abort, so
the arm key is the abort that always works.

### Firing, capture and the quiet window

1. **T-2 s:** the SD task opens `BURST_nnnn.bin` and starts streaming every sample, so
   each capture has 2 s of baseline with the radio on.
2. **T-0:** the stand sends its last frames (state FIRING, IGNITION, QUIET_START), arms the
   GPTimer for the pulse (5 s), and only then turns the gates on. If the timer cannot be
   armed, it does not fire.
3. **Quiet window:** the stand sends nothing (no STATUS, events or pings) until the burst
   file is closed, capped at 20 s, so radio transmit bursts cannot disturb the 5 V rails
   during the burn. It still listens, and acts on ABORT at once. The app stops its
   heartbeats and suspends its link alarm for the same window.
4. **T+12 s:** the burst closes with its sidecar and CRC-32, the radio resumes, and the
   stand announces both files. The app pulls them in 1015-byte chunks, up to 8 in flight,
   checks the whole-file CRC, and opens Results. An interrupted transfer resumes where it
   stopped.
5. **POSTBURN** (20 s, logging at 200 SPS), then IDLE.

Transfers run only in IDLE, POSTBURN and FAULT, never while armed. Files are requested by
kind and number, never by path, and only names matching `BURST_nnnn.bin/.json` and
`ARROW_nnnn.csv` are served.

## Protocol v3

One WebSocket message carries one frame. All integers are little-endian:

```
[AA 55] [ver=3] [type] [seq u16] [len u16] [payload: len bytes, max 1024] [CRC-32 u32]
```

The CRC-32 (zlib) covers everything from `ver` to the end of the payload.

**Authentication.** The control passphrase never leaves the laptop. Both sides derive a
32-byte key from it with PBKDF2-HMAC-SHA256 (20,000 iterations, salt `ARROW-psk-v3`);
`tools/make_secrets.py` bakes the stand's copy into `secrets.h`. CLAIM, ARM and FIRE carry
`HMAC-SHA256(key, type ‖ seq ‖ payload)` truncated to 16 bytes, over a fresh 16-byte nonce
from the stand, so a recorded command cannot be replayed. ABORT echoes the session nonce
instead, so it stays fast and still cannot be forged by a passer-by. A stand built with the
example secrets boots into FAULT and can never be armed.

**Messages**

| Stand → app | | App → stand | |
|---|---|---|---|
| `HELLO` | stand settings on connect | `HEARTBEAT` | 5 Hz while in control |
| `STATUS` | 1 Hz: state, force mean/min/max, ADC, SD, pyro, link, memory | `CLAIM_REQUEST`, `CLAIM` | take control (HMAC) |
| `EVENT` | state changes, key, continuity, warnings | `RELEASE` | give it back |
| `NONCE` | a fresh nonce for CLAIM/ARM | `ARM_REQUEST`, `ARM` | arm (HMAC) |
| `ACK` | result of every command, with a reason | `FIRE` | start the countdown (HMAC) |
| `INIT_STEP` | each start-up check | `ABORT` | nonce echo |
| `FILE_INFO` | a file is ready, or a list entry: size, CRC-32 | `TARE`, `SET_CALIB` | zero, set N/count |
| `FILE_CHUNK` | up to 1015 bytes of a file | `GET_STATUS`, `SET_TIME` | status now; set the clock |
| | | `RETRY_INIT`, `REBOOT` | recovery |
| | | `FILE_LIST`, `FILE_READ` | list and fetch files |

**One source.** `protocol/protocol_v3.json` defines every message, field, enum and
constant. `python tools/gen_protocol.py` generates the C++ header, the Python definitions
and the JavaScript module from it, and `tests/vectors/` holds golden frames that the C++,
Python and JS implementations must all decode identically. Change the JSON and regenerate;
never edit the generated files (`gen_protocol.py --check` fails if one is stale). The full design and rationale are in
[`docs/superpowers/specs/`](superpowers/specs).

## Desktop app

```
desktop_app/
├── main.py              entry point
├── core/                no Qt widgets: testable on its own
│   ├── link/            StandClient (protocol state, lease, heartbeats, ACK retries),
│   │                    LinkWorker (a QThread that owns the WebSocket), file transfers
│   ├── protocol_v3/     framing, codecs, HMAC (generated defs)
│   ├── stand_view.py    everything the UI shows, computed from the link's reports
│   ├── captures.py      saves, decodes and analyses each received capture
│   ├── analysis.py      burn window, impulse, peak, class
│   ├── calibration_fit.py   known-mass calibration fit
│   └── exporter.py      .csv and .eng export
├── ui/                  PyQt6 pages: Stand, Arm & Fire, Results, Calibration, Settings
└── sim/                 StandModel (the simulated stand) and its WebSocket server
```

- **Threads:** the link runs in its own `QThread`; it talks to the UI only through Qt
  signals, never by touching widgets.
- **One truth for the screen:** `StandView` decides what is green, amber or red and what
  every card says. The pages only render it.
- **Safety in the UI:** FIRE needs a 1.5 s hold; Esc or Space aborts from any page; the
  background tint follows the stand's state. None of it replaces the stand's own checks.

Usage is described in [`desktop_app/README.md`](../desktop_app/README.md).

## Testing

```
python -m pytest tests                  # about 280 tests, a minute or two
python tools/monte_carlo.py --sessions 1000
```

| Layer | What runs | Needs |
|---|---|---|
| Protocol | Framing, codecs, HMAC and golden vectors in Python, C++ (`tests/firmware_host`, built with g++) and JS (`tests/web`, run with node) | g++ and node; those tests skip without them |
| Stand logic | The same scenarios against the Python `StandModel` and the C++ `StandCore` (through `tests/stand_driver`), which must agree step by step | g++ for the C++ half |
| Link | The real `StandClient` against the simulator over a lossy, reordering channel and over a real WebSocket | |
| App | `StandView` rules, capture decoding and analysis, exporters, a UI smoke test of every page | PyQt6 |
| Monte Carlo | Thousands of randomised test days per stand with injected faults; safety invariants checked every tick; seeds 35 and 2268 are kept as regression tests | |
| Bench | B1 to B13 and P1 to P5 on real hardware with a dummy load: [`BENCH_PROCEDURE.md`](../BENCH_PROCEDURE.md) | the stand |

The firmware's ESP32 glue (WiFi, tasks, SD, the GPTimer) is checked only on the bench;
everything it calls is covered above.

## Design history

The stand has been a Raspberry Pi Pico 2W, then a Teensy 4.1 with an ESP32-CAM radio
bridge, then an ESP32 DevKit on a hand-wired harness, and now the DevKit on its own PCB.
The older firmware is kept on the `legacy/pico` and `legacy/teensy` branches and the
`snapshot/*` tags.

`docs/superpowers/` holds the design documents behind the current system, written before
each piece was built:

| Document | What it decided |
|---|---|
| `specs/2026-10-05-arrow-remote-link-design.md` | Protocol v3: frames, CRC-32, HMAC, nonces, the controller lease, the arm key |
| `specs/2026-12-11-arrow-wireless-link-design.md` | WiFi operation, split start-up, 1 Hz status, the quiet window, capture transfer, the app redesign |
| `plans/2026-11-21-ads1262-sf2-followups.md` | The fixes that came out of static fire 2 |
| `plans/2026-10-05-sp1-protocol-v3-core.md`, `plans/2026-12-11-wl1-protocol-update.md` | Step-by-step build plans |
| `2026-12-11-monte-carlo-report.md` | The Monte Carlo results |

Where a spec and the code disagree, the code and these docs are current.
