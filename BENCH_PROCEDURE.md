# ARROW wireless stand: bench test procedure B1 to B13

> The same procedure is kept at `docs/superpowers/2026-12-12-bench-procedure.md`, next to the
> wireless spec. Change both copies together.

The sign-off for the wireless firmware before any live fire. It runs every check in the
wireless spec's section 15 (`docs/superpowers/specs/2026-12-11-arrow-wireless-link-design.md`)
on the real board, with the igniter replaced by a dummy load. Record the results in the
sheet at the end and post it on PR #6. Allow about three hours.

`tools/bench.py` does the measurements the app cannot: precise timings, forged frames, a
client that stops reading, and noise statistics. Every bench.py command prints PASS or FAIL
against the criteria below. Try any of them first against the simulator
(`python tools/stand_sim.py`, then `--host 127.0.0.1:8765`).

## Safety rules for the whole session

- **No igniter and no motor anywhere on the bench.** A dummy load only: a 1 to 2 Ω power
  resistor rated for a 5 s pulse at the battery voltage, or a 12 V bulb, on J9 (and on J10
  where a check says both channels). Meter it across the J9/J10 terminal screws with the
  key OFF before each fire: it must read its own resistance. Continuity `GOOD` covers anything
  under about 27 kΩ, so it cannot catch a bad contact (2026-12-12: a mis-seated lead read
  about 1 kΩ, still showed `GOOD`, and heated only at the bad contact).
- **Arm key OFF** whenever you touch J9, J10 or a dummy load. The key is in series with the
  pyro supply, so OFF removes the power as well as aborting.
- Know the four aborts before you start: **ABORT** in the app (also **Esc** or **Space**),
  the **arm key OFF**, and **any byte on the USB serial port**. In the serial monitor, type
  only to abort.
- Treat ARMED, COUNTDOWN and WARNING as live even with a dummy: the dummy gets hot, and the
  next test may use a real igniter.
- Close or disconnect the desktop app before a bench.py command that takes control
  (`transfer`, `linkloss`, `attacks`, `stall`): only one client can hold control.

## Equipment

| Item | For |
|---|---|
| Stand on PCB rev A, load cell mounted and unloaded, SD card (FAT32), main battery, arm key | everything |
| Two dummy loads | B4 both channels; one is enough elsewhere |
| Laptop with this repo, the desktop app and Python (`pip install -r desktop_app/requirements.txt`) | everything |
| USB cable and a serial monitor at 115200 baud (`arduino-cli monitor -p COMx -c baudrate=115200`) | boot logs, B1, B9, B12, B13 |
| Two-channel oscilloscope, **or** the gate timer: a spare Pico / Pico 2W (see below) | B1, B4, B8, B9, B11 |
| A known mass (500 g or more) | pre-check P4 |
| A build of the wired fork, `feat/protocol-v3` | B2 condition 1 |
| Optional: a second computer, and a phone to film the LEDs | B13 physical variant, B8 by eye |

**Scope connections.** CH1 on the J9 gate (GPIO25, net PY1_FIRE, HIGH = fire). CH2 on the
pyro bus after the key (the J9 dummy's positive side), or on the J10 gate (GPIO26, PY2_FIRE)
for the two-channel fire. Ground at the board. 500 ms/div, single trigger on CH1 rising
through 1.5 V unless a step says otherwise.

**No scope? Use the gate timer.** Flash `esp32_firmware/tools/gate_timer` to a spare 3.3 V
board: a Raspberry Pi Pico or Pico 2W (Earle Philhower core), never the stand's own ESP32.
With the battery off, wire stand D25 → 1 kΩ → GP2 (CH1, the J9 gate), stand D26 → 1 kΩ →
GP3 (CH2, the J10 gate), and stand GND → Pico GND. Open the timer's serial monitor at 115200
on its own COM port. The stand's port aborts on any byte; the timer ignores input. It times
every edge to about 1 µs and prints `CH1 HIGH at …`, then `CH1 pulse 5000.214 ms`, and every
10 s `armed …: CH1 pulses N, CH2 pulses N, glitches N`. Anything HIGH for under 100 ms is
printed as a GLITCH. How to read it:
- Where a step says the scope must not trigger, the pass is: no `HIGH` line, and the pulse
  and glitch counts unchanged.
- Where a step reads a pulse width, use the `pulse` line.
- The pyro-bus trace on CH2 (B4, B9) is not part of any pass criterion. Skip it, or watch a
  meter on MIN.
- A cheap USB logic analyser with PulseView, wired the same way, also works.

## Once, before the first check

1. `python tools/make_secrets.py` writes `esp32_firmware/secrets.h` (gitignored) from your
   WiFi passphrase and control passphrase, and prints the control key fingerprint.
2. Build and flash the wireless firmware (`feat/wireless-link`, d163caf or later):

       arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware
       arduino-cli upload -p COMx --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware

3. In the app, Settings: Stand address `192.168.4.1`, Control key = the control passphrase
   (**Save key**). The fingerprint it shows must match the one make_secrets.py printed.
4. Join the laptop to the **ARROW-Stand** WiFi network once the stand is up. Windows may
   call it "No internet": that is expected; keep it connected.

## What the stand tells you

**LEDs**

| State | LEDs |
|---|---|
| Self-test at power-on | red, green, blue, all, with a beep |
| WAIT_LINK (waiting for the app) | blue blink every 2 s |
| INIT (start-up checks) | blue 4 Hz |
| IDLE | green solid, blue 1 Hz |
| ARMED | red 1 Hz |
| COUNTDOWN | red 2 Hz |
| WARNING (last 5 s) | red solid, buzzer |
| FIRING | all off |
| POSTBURN | blue solid |
| FAULT | red 4 Hz |

**Serial.** At boot: `===== ESP32 firmware start (wireless) =====`, the self-test,
`WiFi "ARROW-Stand" up at 192.168.4.1, waiting for the app`, and
`tasks up; ring 8 frames; free heap N B, largest block N B`. That banner appearing again later means the
stand reset. Every 5 s there is a diagnostic line:
`state=… quiet=… ctrl=… sps=… drdyMiss+=… ring=… drop=… raw=… key=… bus=… bat=… J9=… J10=… rssi=… heap=… big=… min=… txDrop=… stalled=…`
(`esp32_firmware/README.md`, "Reading the heartbeat", explains each field).
State numbers: 0 IDLE, 1 ARMED, 2 COUNTDOWN, 3 FIRING, 4 POSTBURN, 5 WAIT_LINK, 6 INIT,
7 WARNING, 255 FAULT.

**`bench.py watch`** is a second client that never takes control. It prints every STATUS
the stand sends (one a second), with the stand's uptime (`up … s`), state, ADC rate, new
DRDY misses and ring drops, the load cell's peak-to-peak over that second, pyro bus, free
heap, clients, RSSI and the gap since the previous STATUS. It also prints every event, and
a summary on Ctrl+C. It reconnects by itself and reports a reboot when the stand's uptime
goes backwards. `--csv file.csv` keeps every STATUS for the record.

## Order of work

B1, then the PCB checks P1 to P5 (carried over from the PCB rev A bring-up), then B2 to
B13 in order. B12 reflashes the stand with the example secrets, so it comes near the end;
reflash the real build straight after it.

---

## B1. Boot, waiting for the app, start-up checks

**Needs:** key OFF, dummy on J9, battery connected, serial monitor open, scope CH1 on the J9
gate with a single trigger armed (rising through 1.5 V, 1 s/div), app open but not connected.

1. Power the board (or press EN). The LEDs run the self-test with a beep; the serial log
   shows the boot lines above. The scope must **not** trigger at any point in this check:
   the gate stays LOW through reset and boot.
2. The blue LED blinks every 2 s (WAIT_LINK). Start `python tools/bench.py watch --csv b1.csv`.
   It connects and shows `WAIT_LINK`, `sps 0`: the ADC is not started yet.
3. Wait 30 s. The stand must stay in WAIT_LINK, with no `[INIT]` line on the serial port.
4. Press **Connect** in the app. Blue 4 Hz (INIT), serial `[INIT] start-up checks`. The
   app's Start-up checks list ticks through SD card, ADS1262 ID, offset calibration, tare,
   register read-back, sample rate, and arm key and igniters.
5. Serial `[INIT] done`, green solid with blue 1 Hz (IDLE). watch prints
   `control taken -> IDLE in … s`.

**Pass:** nothing started before Connect; all seven start-up checks pass; control to IDLE in
under 20 s; the scope never triggered.
**Record:** control to IDLE time, firmware build (from watch's HELLO line), free heap from the
`tasks up` boot line.

## P1 to P5. PCB checks (on the IDLE stand from B1)

- **P1** Key OFF. The diagnostic line shows `key=OFF`, `bus` about 1.6 V at most (the ESP32's
  ADC cannot read below about 0.14 V at the pin, which the 11:1 divider shows as ~1.56 V: that
  is 0 V), `bat` about 12 V,
  `J9=UNKNOWN J10=UNKNOWN`, `sps` about 4800 and `drdyMiss+=0`.
- **P2** Key OFF, remove the dummy, then key ON. `key=ON`, `bus` within about 3% of `bat`,
  `J9=OPEN J10=OPEN`. In the app, **ARM** stays greyed out, and the reason given is that no
  igniter has continuity.
- **P3** Key OFF, dummy back on J9, key ON. `J9=GOOD J10=OPEN`; the app's Igniters card
  agrees. Leave it like this unless a check says otherwise.
- **P4** Put the known mass on the load cell, loading it the way the motor will. The app's
  thrust reading must go **up** (positive), to the mass times 9.80665 m/s², within 0.5%.
  If it goes negative, flip `LOADCELL_INVERTED` in `config.h` and reflash; the calibration
  cannot fix the sign. If it is positive but off, calibrate on the Calibration page.
- **P5** Flash `esp32_firmware/tools/throughput_test` with this SD card: 0 drops. Then
  reflash the wireless firmware and repeat B1 steps 4-5.

**Record:** bus and battery voltage, the P4 reading against the expected force.

## B2. Load-cell noise: WiFi off, AP idle, app connected, radio silent

The question: does the radio disturb the load cell, and does going silent at T-0 fix it?
The measure is the standard deviation of the raw counts with slow drift removed, from
`bench.py noise`. The session CSV on the card keeps 1 sample in 48 (100 per second) without
averaging, so its figure is directly comparable with the full-rate burst file.

**Needs:** load cell unloaded, nobody touching the bench, key ON and dummy on J9 for all four
conditions (so the radio is the only thing that changes). Let the stand run 10 minutes
before the first window so it is warm.

1. **WiFi off.** Flash the wired fork (`feat/protocol-v3`, for example from a separate
   checkout: `git worktree add ../test_stand_wired feat/protocol-v3`), built the way its
   README says. It has no radio at all. Power it, key ON, and do not touch anything from 3
   to 5 minutes after power-on: the CSV's time column counts from power-on, so that is the
   window 180-300 s. Key OFF, power off, and copy its newest `ARROW_nnnn.csv` off the card.
2. Reflash the wireless firmware, boot, **Connect**, wait for IDLE, key ON. Then
   **Disconnect** the app.
3. **App connected.** Start `bench.py watch`. It is a client exactly like the app
   (STATUS at 1 Hz, heartbeats 5 times a second). Leave it 70 s and note the `up` figures at
   the start and end of a quiet 60 s.
4. **AP idle.** Stop watch (Ctrl+C) and note the last `up` figure. Leave the stand with no
   client at all for 70 s, then start watch again and note its first `up` figure. The window
   is from the first figure + 5 s to the second figure - 5 s.
5. **Radio silent.** Connect the app, **ARM**, **HOLD TO FIRE**, and let the dummy fire.
   The capture downloads by itself into `Documents/ARROW/tests/<date>_<time>_BURST_nnnn/`.
6. In the app, Results, **Files on the stand**, download the newest `ARROW_nnnn.csv` (the
   session that ran steps 2-5).
7. Run, with the windows you noted:

       python tools/bench.py noise <wired ARROW_nnnn.csv> --from 190 --to 290
       python tools/bench.py noise <ARROW_mmmm.csv> --from <app window start> --to <end>
       python tools/bench.py noise <ARROW_mmmm.csv> --from <AP idle start> --to <end>
       python tools/bench.py noise <capture folder>/BURST_nnnn.bin

   The burst is split three ways: before T-0 (radio on, app connected), the 5 s gate pulse,
   and after the pulse (radio silent).

**Pass:** the burst's "after the pulse, radio silent" std is no more than 10% above the
WiFi-off std. Record all four regardless, because they decide whether the quiet window is
worth keeping. Also look at the gate-pulse row: a dummy's 5 s pulse should not move the load
cell, and a big jump there means the pulse current is getting into the 5 V supply or the
ground.
**Record:** std in N and in counts for each condition; the gate-pulse std.

## B3. The ADC with the WiFi busy

**Needs:** IDLE, app disconnected, files worth downloading on the card (the session CSV
grows about 3 KB/s, so after B2 there is plenty; the tool warns if the largest file is
under 64 KB).

1. `python tools/bench.py transfer --seconds 60 --csv b3.csv`. It takes control, downloads
   the largest file on the card over and over, and prints the stand's STATUS every second.

**Pass:** the tool prints `B3 PASS`: every second's ADC rate within 2% of 4800 SPS (4704 to
4896), 0 new DRDY misses, 0 ring drops, and at least 50 KB/s actually moved.
**Record:** throughput, ADC rate range, lowest free heap.

## B4. Pulse width (scope or gate timer)

The spec asks for this "while a transfer runs", but no transfer can run then: ARM is refused
while one is active, and the radio is silent from T-0. The worst network load the stand can
meet during the pulse is traffic it cannot stop, so fire 2 adds a ping flood and a second
client.

**Needs:** scope CH1 on the J9 gate, CH2 on the pyro bus; 500 ms/div; single trigger on CH1.
Or the gate timer, with CH1 on the J9 gate and CH2 on the J10 gate throughout.
Let the dummy cool between fires.

1. **Fire 1, baseline.** App: **ARM**, **HOLD TO FIRE**, wait out the 30 s countdown.
   Measure the CH1 high time (gate timer: the `CH1 pulse` line).
2. **Fire 2, loaded.** In two terminals run `ping -t -l 1400 192.168.4.1` and
   `python tools/bench.py watch`, and keep them running through the fire. Measure again.
3. **Fire 3, both channels.** Key OFF, a dummy on J10 as well, key ON (`J10=GOOD`). Move CH2
   to the J10 gate. Fire. Both gates go high together and both measure the same (gate timer: `CH2 rose … ms
   after CH1`, then a `pulse` line for each channel).

After each fire wait for POSTBURN to end (20 s, blue solid) and for the capture to download
before arming again.

**Pass:** every pulse is 5000 ms ± 5 ms, a single pulse with no glitches; in fires 1 and 2
the J10 gate stays LOW.
**Record:** each pulse width; the scope screenshots or the gate timer's lines.

## B5. The quiet window at operating distance

**Needs:** the stand assembled as on the field (the DevKit antenna overhangs the board and
the structure is metal, so orientation matters), the laptop at the real stand-off distance.
Run `python tools/bench.py watch --csv b5.csv` alongside the app.

1. Note the RSSI in watch's lines before you start.
2. **ARM**, **HOLD TO FIRE**, dummy fire.
3. watch prints `QUIET_START`, then after the burst closes `QUIET_END (silent for … ms)`, and
   the summary shows how soon STATUS came back.

**Pass:** the app never reports the link lost during the window (it shows the radio-silent
panel throughout); watch never prints `link DOWN`; STATUS is back within 1.0 s of
QUIET_END; the window is under the 20 s cap; the capture then downloads and verifies.
**Record:** distance, RSSI, quiet length, STATUS-back time.

## B6. The capture arrives by itself and matches the card

**Needs:** any dummy fire (B4 and B5 give you several).

1. After the fire the app shows "Receiving the capture", then "Capture received and
   verified", and opens Results.
2. Key OFF, power off, take out the SD card and copy that burst's `BURST_nnnn.bin` and
   `.json` to the laptop.
3. Compare each with the app's copy in the capture folder:
   `certutil -hashfile <file> SHA256` on both, or `fc /b <card copy> <app copy>`.

**Pass:** the app says verified, and both files are byte-for-byte identical to the card's.
**Record:** burst number, the two hashes.

## B7. The laptop's WiFi drops mid-download

**Needs:** IDLE, a big file on the card (the session CSV after B2, several hundred KB at
least), app connected.

1. Results, **Files on the stand**, start downloading the largest `ARROW_nnnn.csv`.
2. At about a third of the way, turn the laptop's WiFi off (Windows quick settings). Wait
   10 s. Turn it back on and rejoin ARROW-Stand; **Connect** if the app does not reconnect
   by itself.
3. Repeat with a burst: **Download firing data**, and drop the WiFi as soon as it starts
   (it only takes 1 to 3 s, so this one may finish first; it is the CRC check that matters).

**Pass:** each download picks up after the reconnect and finishes without starting over; the
CSV's size matches the listing; the burst shows verified. The stand never resets (no boot
banner on the serial port).
**Record:** whether it resumed or restarted, and the final sizes.

## B8. Link lost while armed and while counting down

Two ways: bench.py for the timing, then the app for the real thing.

**Needs:** key ON, dummy on J9, scope CH1 single trigger armed (it must not trigger in this
check).

1. Close the app. `python tools/bench.py linkloss`: it takes control, arms, stops its
   heartbeats and times the stand's abort.
2. `python tools/bench.py linkloss --countdown`: the same, after FIRE, so the silence starts
   in COUNTDOWN. (If the stand failed to abort, the tool sends ABORT after 4 s, long before
   T-0.)
3. With the app: **ARM**, then turn the laptop's WiFi off. Film the LEDs: red 1 Hz should
   turn to green solid about 1.5 s later. WiFi back on, reconnect: the activity log shows the
   abort with reason "link lost".
4. Again from COUNTDOWN: **HOLD TO FIRE**, then WiFi off within the first 20 s (before
   WARNING).

**Pass:** bench.py prints `B8 (ARMED) PASS` and `B8 (COUNTDOWN) PASS`: a LINK_LOST abort 1400
to 1800 ms after the last heartbeat (1.5 s on the stand plus the WiFi both ways), then IDLE.
In steps 3-4 the stand is back in IDLE within about 1.5 s with reason "link lost". The scope
never triggered.
**Record:** the two measured times.

## B9. Key OFF, and ABORT, in every live state

**Needs:** scope CH1 on the J9 gate, CH2 on the pyro bus, dummy on J9, app connected.

| Run | Do | Expect |
|---|---|---|
| 1 | ARM, then key OFF | IDLE, reason key off |
| 2 | HOLD TO FIRE, key OFF during the countdown | IDLE, reason key off |
| 3 | HOLD TO FIRE, key OFF about 1 s into the pulse | CH1 falls within 25 ms of CH2 falling; the capture continues and downloads; its `.json` has a non-zero `pulse_cut_t_us` |
| 4 | ARM, then **ABORT** in the app | IDLE, reason client abort |
| 5 | HOLD TO FIRE, **Esc** during the countdown | IDLE, reason client abort |
| 6 | HOLD TO FIRE, **Space** about 1 s into the pulse | the pulse ends early (CH1 well under 5000 ms); the app shows the abort acknowledged even though the radio is silent; capture continues |
| 7 | HOLD TO FIRE, press Enter in the serial monitor during the countdown | IDLE, reason serial input; serial `local abort from the USB serial port` |

In run 3 the key also cuts the pyro supply directly; what this checks is that the firmware
drops the gate too (OFF counts after 20 ms of readings, then one 2 ms tick).

**Pass:** every run ends with the gates LOW and the stand back in IDLE (after POSTBURN for
runs 3 and 6); the run 3 delay is 25 ms or less.
**Record:** the run 3 delay, the run 6 pulse width, the abort reason the app showed for each.

## B10. Start-up with the main battery off, then Retry

**Needs:** the ESP32 powered from USB only, main battery disconnected, so the ADS1262 has no
supply.

1. Boot, **Connect**. The start-up checks stop at ADS1262 ID: FAULT, red 4 Hz, and the app
   shows the failed step and **Retry start-up checks**. **ARM** is unavailable.
2. Connect the battery. Press **Retry start-up checks**. All seven pass, IDLE.

**Pass:** FAULT names the ADC step, ARM is unavailable while faulted, and Retry reaches IDLE
without a reboot.
**Record:** the fault text the app showed.

## B11. Forged FIREs

**Needs:** IDLE, key ON, dummy on J9, app closed, scope CH1 single trigger armed.

1. `python tools/bench.py attacks`. It takes control and arms, then sends three FIREs, none
   of which may start a countdown:
   - from a second connection that never took control, with the right key and the right
     nonce: expect NOT_CONTROLLER;
   - from the controller with a MAC made from the wrong key: expect BAD_AUTH;
   - a valid FIRE built for the previous arm session, sent after a disarm and a fresh ARM:
     expect BAD_NONCE.
   It disarms at the end. If a countdown ever starts it aborts at once and tells you.
2. In the app, Settings, put in a wrong control passphrase and **Connect**: it must not get
   control (refused passphrase). Put the right one back.

**Pass:** `B11 PASS`, no red 2 Hz at any time, the scope never triggered; step 2 refused.

## B12. The example secrets are refused

1. Rename `esp32_firmware/secrets.h` to `secrets.h.bench`, then build and flash. The serial
   log says `!! secrets.h missing: FAULT. Run tools/make_secrets.py and rebuild.`
2. The stand is in FAULT (red 4 Hz). Its WiFi now uses the example passphrase
   (`change-me-wifi`); join it and **Connect**. The app cannot take control with your real
   key and shows the stand faulted; **ARM** is unavailable.
3. Rename `secrets.h.bench` back to `secrets.h`, rebuild, reflash, and repeat B1 steps 4-5.

**Pass:** FAULT with the example key, no way to arm; normal again after the restore.

## B13. A client that stops reading

The comms task is watched by the watchdog, each WebSocket send gives up after 1 s
(`WS_SEND_TIMEOUT_S`), and a client whose send fails is disconnected at once. This checks
that a laptop which stops reading neither resets the stand nor slows the link for the
other clients.

**Needs:** IDLE, app closed, serial monitor open, the session CSV large (after B2).

1. `python tools/bench.py stall --seconds 30`. One connection watches STATUS; a second one,
   with a 4 KB receive window, takes control, keeps asking for chunks of the largest file and
   for file lists, and never reads the answers.
2. Optional, physical: on a second computer run `bench.py watch`. On the laptop, start a big
   download in the app, then close the lid (sleep) or walk out of range. Watch 60 s.

**Expect:** within a few seconds bench.py prints `the stand dropped the stalled client`, and
`stalled=` in the diagnostic line goes up by one for each connection that stopped reading.
**Pass:** `B13 PASS`: no reboot, and the watching client never went more than 2.5 s without a
STATUS. The serial port shows no new boot banner.
**Record:** largest STATUS gap, how long until the stand dropped the stalled client, `stalled`
and `txDrop` in the diagnostic line before and after.

---

## Results sheet

Copy this into a comment on PR #6.

| Check | Result | Measured | Notes |
|---|---|---|---|
| Firmware build / date | | | |
| B1 boot, start-up checks | | control to IDLE … s, free heap … B | |
| P1-P5 PCB checks | | bus … V, battery … V, known mass … N for … N | |
| B2 noise | | WiFi off … N, app … N, AP idle … N, silent … N, pulse … N | |
| B3 ADC with WiFi busy | | … KB/s, … to … SPS, misses …, drops … | |
| B4 pulse width | | fire 1 … ms, fire 2 … ms, fire 3 … / … ms | |
| B5 quiet window at distance | | … m, RSSI −… dBm, silent … ms, STATUS back … s | |
| B6 capture matches the card | | BURST_…, hashes match | |
| B7 WiFi drop mid-download | | resumed / restarted | |
| B8 link lost | | ARMED … ms, COUNTDOWN … ms | |
| B9 key OFF and ABORT | | run 3 delay … ms, run 6 pulse … ms | |
| B10 battery off, Retry | | | |
| B11 forged FIREs | | | |
| B12 example secrets | | | |
| B13 stalled client | | largest gap … s, dropped after … s, reboots …, stalled … | |

All thirteen must pass before an igniter goes on the stand.
