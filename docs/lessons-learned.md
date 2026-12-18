# Lessons learned

The bugs and surprises that cost the most time, written up so the next person building a
load-cell stand on an ADS1262 and an ESP32 can skip them. Each entry says what happened,
why, and what the stand does now. Commit hashes point at the fix.

## The ADS1262

**A one-byte framing error survived to a live fire** (`7c0cc35`). The firmware wrote
INTERFACE = `0x08`, which turns the status byte *off*, but still read six bytes as
command, status, data × 4. Every sample came out rotated by one byte. The values looked
like plausible numbers, and the "alarms" in the misread status byte were blamed on wiring.
Static fire 2's data looked like ±46 kN spikes and drift until the error was found; it was
then recovered exactly, because the chip repeats the data bytes when clocked past the end
([how](../data/static_fire_2#how-the-capture-was-recovered)).
*Now:* the firmware reads back every register it writes and refuses to run on a mismatch,
the sidecar records INTERFACE, and the decoder warns on captures without it.
*Lesson:* check framing with a known input (shorted inputs, a reference voltage) before
trusting a 32-bit number that merely looks reasonable.

**MODE2 field order.** MODE2 is `(gain << 4) | data_rate`. An earlier (Teensy) version had
it backwards and ran at 50 SPS with the PGA bypassed, silently. *Now:* the register
read-back, plus the measured sample rate in every heartbeat and start-up check.

**The filter you ask for is not always the filter you get.** At 38,400 SPS the ADS1262
only has sinc5; the configured sinc1 was ignored. Dropping to 4800 SPS with sinc4 was
predicted to cut noise about 12×; the bench measured 4.9× (2.4 → 0.49 N rms per sample),
so the rest of the noise comes from outside the chip. 4800 SPS is still roughly 10 samples
per millisecond, far more than a thrust curve needs.

**DRDY on the data line corrupts register reads** (`918a320`). DOUT doubles as DRDY, and a
conversion finishing mid-read flips bit 0 of the register being read. One boot in fifteen
failed its read-back. *Now:* conversions are stopped around the register check.

**The opcode named SFOCAL1 was really SYOCAL1** (`44e6d7a`). `0x16` is the *system* offset
calibration, which stores the live bridge offset and preload in OFCAL, so it worked as a
hardware tare. Harmless, but confusing until renamed. An ADC reset also cleared it; the
firmware now restores it.

**Status bits.** The Teensy code masked `status & 0x30` as "PGA clip"; those bits are
EXTCLK and REF_ALM. The PGA alarms are bits 3 to 1 (`0x0E`). And with the reference taken
from the analog supply, REF_ALM can only mean a framing error or a collapsed rail: it
cannot detect a broken excitation wire.

**Tare convergence.** A stability threshold set as a percentage of the zero never converged
once the hardware offset calibration had made the zero small. *Now:* an absolute threshold
(2500 counts, about 0.05 N), and the mean of the two agreeing passes.

## The ESP32

**Internal flash cannot buffer a burn.** The first plan was to stream the capture into a
flash partition. But writing the ESP32's flash disables the instruction cache and **stops
the other core** for about 8 ms per 4 KB, which would have lost most of the burn. *Now:*
the burn streams to the SD card on its own SPI bus, in 4 KB frames, through a lock-free
ring buffer. Settings in flash (NVS) are written only during start-up, never while the ADC
is running.

**A high-priority task can starve the pulse cutoff.** When the cutoff was an `esp_timer`
callback, an ADC task at priority 24 on the same core starved the esp_timer task
(priority 22) outright, and the WiFi task also outranks it. A late cutoff means a longer
ignition pulse. *Now:* the pulse is ended by a GPTimer interrupt that writes the gate
register directly, the ADC task is held below priority 22 by a `static_assert`, and the
stand refuses to fire at all if the timer cannot be armed (`534164b`).

**GPIO12 is a strapping pin.** If it is high at reset, the ESP32 selects 1.8 V flash and
does not boot. On the PCB it drives the buzzer FET, with a 100 kΩ pull-down. The hand-wired
harness once had igniter gate 1 on GPIO12; the PCB moved both gates to non-strapping pins.

**Free heap is not the same as usable heap** (`280888e`). The first wireless bench run
failed its start-up checks with 44 KB free, because the largest free block was 1.6 KB, too
small for the ADC task's 4 KB stack. The SD mount had taken a 25 KB block while WiFi was
busy and broken the heap into pieces. *Now:* the frame ring, the SD mount and the ADC task
take their memory at boot, before WiFi starts, and the heartbeat reports the largest free
block (`big=`) as well as the total.

**The idle-task watchdog fights a busy-polling core.** The ADC task busy-polls DRDY on core
1, so that core's idle task never runs. Idle-task monitoring is off; the ADC, state and
comms tasks feed the task watchdog themselves.

## The wireless link

**Frames sent at the moment of going quiet were dropped** (`b0da6b7`). At T-0 the stand
announces FIRING and the start of its radio-quiet window, then stops transmitting. But
the comms task sent after the state task's whole tick, by which time the window was open,
so those frames were dropped as unforced. The app never heard the window open, decided the
link was lost, and reconnected every few seconds until the burn was over. *Now:* the T-0
frames are sent forced, and the C++ test driver applies the same rule so a parity test
catches it.

**One slow client slowed everyone** (`3edff0f`). A laptop that stopped reading (asleep,
out of range) made every WebSocket send wait out the IDF's 5 s timeout, holding up the
link for the other clients. *Now:* sends time out after 1 s, and a client whose send fails
is disconnected on the spot; it reconnects like any dropped client.

**Silent radio without dropping the link.** A connected WiFi access point can never be
fully silent: it still sends beacons and acknowledges frames. The stand stops all its own
traffic during the burn instead, and the app stops its heartbeats and suspends its
link-loss alarm until the window's 20 s cap. The capture includes 2 s of pre-trigger with
the radio on, so every test measures whether the radio matters.

## Sensing and ignition

**Thrust read negative on the PCB** (`261e58f`). The board and the wiring were both right
by the datasheets, but an S-beam cell reads positive in tension and the motor compresses
it. *Now:* the input mux reads AIN3 against AIN2 (`LOADCELL_INVERTED`), the same as
swapping the signal wires, and a calibration scale of zero or less is refused, so the sign
cannot be "fixed" with the scale. The sidecar records which way each capture was taken.

**Continuity `GOOD` does not mean a good connection.** The sense divider reads anything
under about 27 kΩ as `GOOD`. On the bench, a mis-seated igniter lead measured about
1 kΩ and still showed `GOOD`; it could never have lit an igniter. *Now:* the safety
checklist says to meter every igniter at the terminal screws before arming.

**Igniter current showed up on the load cell.** Static fire 2 saw +360 N and −407 N spikes,
about 0.1 ms long, exactly at gate on and gate off. A later dummy fire with no current
flowing showed nothing, so the cause is the pyro current sharing a return path with the
bridge, not the gate drive. *Now:* the PCB returns pyro current to the battery on its own
path. The 1 ms median in the analysis removes such spikes anyway.

**Motors can light late.** Static fire 2 lit 2.3 s after the igniter current had stopped,
4.3 s after T-0, and the 7 s capture nearly missed the end of the burn. *Now:* a 12 s
capture with 2 s of pre-trigger, a 5 s pulse, and a hang-fire rule: if nothing is seen,
keep clear for at least 60 s.

**A single fault can fire an igniter on key-in.** With low-side switching, a short from an
igniter's low side to ground fires it as soon as the arm key closes, whatever the
firmware does. *Now:* a resistor "test plug" check before every arming, and a per-channel
high-side switch is planned for rev B.

## The desktop app

**Another program's Qt on PATH breaks PyQt6** (`03da125`). Started from a desktop shortcut
(no `conda activate`), the app picked up the Qt DLLs that KeePassXC puts on the machine
PATH, a different Qt version from PyQt6's, and failed to import with "DLL load failed".
With no console, the window simply never opened. *Now:* `qt_env.ensure_qt_dlls()` puts the
interpreter's own DLL folders first, and with no console the app logs every error to
`Documents/ARROW/app.log` and shows a message box naming it.

**Keep the UI out of the protocol.** Everything the app shows about the stand is computed
in one pure-Python class (`core/stand_view.py`) from what the link reports. The UI only
reads it. That made readiness rules, wording and colours unit-testable without Qt.

## General

- **Keep the raw capture.** Static fire 2 was saved only because the original `.bin` was
  kept. Every number derived from it was wrong until the framing bug was found, and every
  number was recoverable afterwards.
- **Measure, don't trust the configuration.** The real sample rate, the real filter, the
  real register contents and the real heap layout all differed from what the code said at
  some point. The stand now reports each of them.
- **Test the stand logic off the hardware.** The state machine is a portable C++ class
  (`StandCore`) with a Python twin used by the simulator. Parity tests hold the two to the
  same scenarios. A Monte Carlo campaign runs 5000 randomised test days against each:
  operator aborts, key-off, continuity loss, SD death, failed start-up checks, a broken
  cutoff timer, forged and replayed frames, over a channel that loses, corrupts, reorders
  and blacks out. Safety invariants (gates live only in FIRING with the key on, and so on)
  are checked on every tick; none has been violated. See
  [`architecture.md`](architecture.md#testing).
- **Put the safety rule where the operator will see it.** The enclosure's roof says
  DISARM BEFORE WIRING, and [`SAFETY_GUIDE.md`](../SAFETY_GUIDE.md) is a checklist to
  follow at the stand, not background reading: key out while wiring, meter the igniter,
  test plug, hang-fire wait.
