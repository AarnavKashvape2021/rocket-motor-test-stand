# ARROW Safety Guide: ESP32 DevKit on the test stand DAQ PCB rev A

> **SAFETY:** Treat both pyro channels as live energy hardware at all times.

## Fail-safe design (as implemented in `esp32_firmware/`)

- **Arm key.** J8 sits in series with the pyro supply (battery → 10 A fuse F2 → key → both igniters). Key OFF removes ignition energy in hardware, whatever the firmware does. The firmware reads the bus behind the key on GPIO34 and treats it as ON above 6.0 V (after 50 ms) and OFF below 4.0 V (after 20 ms).
- **Gates default LOW.** `Ignition::begin()` is the first call in `setup()`. It writes LOW before `pinMode(OUTPUT)` on both gates (GPIO25 and GPIO26), then writes LOW again. External 10 kΩ pull-downs (R73, R77) hold the gates LOW through boot, reset, and any watchdog reset.
- **Hardware pulse cutoff.** `Ignition::fire()` arms a one-shot GPTimer alarm interrupt for `DEFAULT_FIRE_PULSE_MS` (5000 ms) **before** energising the gates. The interrupt writes the gates LOW straight to the GPIO register, preempting every task. If the timer cannot be armed, it refuses to fire. If the timer could not even be created at boot, the stand goes to a permanent FAULT (`CUTOFF_TIMER`) and can never be armed.
  - `Ignition::update()`, run on every 2 ms state tick, is a redundant millis()-based backup.
  - The ADC task priority is `static_assert`ed below the esp_timer task, so a busy ADC loop cannot starve the timers.
- **No re-entrant fire.** A second `fire()` call during a pulse is ignored; the pulse cannot be extended.
- **Watchdog.** The ADC, state and comms tasks are subscribed to the IDF task watchdog (8 s, panic → reset). The SD task is deliberately not subscribed, so a wedged card costs data but never resets the stand mid-burn. After any reset the pull-downs hold the gates LOW.
- **Failed start-up checks go to FAULT.** If the SD card, the ADC, its offset calibration, the tare, the register read-back or the sample rate fails, the stand stays in FAULT with the gates LOW and tells the app which check failed. It cannot be armed until the checks pass. Only a failure before the network exists (the frame ring, the ADC task or the queues cannot be allocated) halts with the red LED blinking.
- **ARM and FIRE come only over WiFi, signed.** Both are signed with a key derived from the control passphrase, over a fresh single-use nonce, so a recorded or forged command is refused. The USB serial port accepts no ignition commands.
- **ARM is gated.** ARM is accepted only in IDLE, from the client holding control, with the start-up checks passed, the SD card ready, the key ON, the bus at 9.0 V or more, continuity on at least one igniter, and no download running. It opens a 60 s window.
- **FIRE is gated.** FIRE is accepted only in ARMED, inside the window. It starts a 30 s countdown. Only the channels with continuity at that moment are fired.
- **Abort.** In ARMED, COUNTDOWN and WARNING, the stand aborts to IDLE with the gates forced LOW on: ABORT from the app (or Esc or Space in it), the key going OFF, a latched igniter losing continuity, the arm window expiring, 1.5 s without a heartbeat from the app, or **any byte on the USB serial port**. During FIRING, ABORT, Esc, Space, key OFF or a serial byte cuts the pulse at once; the capture continues.
- **Losing the link while firing does not cut the pulse.** It is already committed and timed by hardware. The radio is deliberately quiet then anyway: the stand transmits nothing from T-0 until the capture is saved (20 s at most), though it still acts on an ABORT. **The key is the abort that always works.**
- **Continuity sensing** (GPIO36/39) only works with the key ON, and it cannot tell an intact igniter from a dead short. A short from an igniter lead to ground, or a MOSFET that has failed short, bypasses the gate, so it fires the igniter **the moment the key goes in**. No firmware can prevent that. The [test plug check](#test-plug-pre-arm-short-check) finds it before the key goes in. Nor can it tell a good connection from a bad one: `GOOD` means anything under about 27 kΩ across the igniter (the 100k/10k sense divider), so a loose or oxidised lead that only passes milliamps still reads `GOOD`. On the 2026-12-12 bench run, a mis-seated lead measured about 1 kΩ and still showed `GOOD`. It heated only at the bad contact and could not have lit an igniter. **Meter every igniter at its terminal screws before arming** (checklist below).

## Hardware requirements

1. **R73 and R77 (gate pull-downs) must be populated.** They are all that holds the gates LOW before `setup()` runs.
2. **GPIO12 (buzzer) is the MTDI strapping pin.** It must be LOW at reset or the ESP32 selects 1.8 V flash and will not boot. R60 holds it LOW. Never fit a pull-up there.
3. **Battery required.** The ADS1262 analog supply, the LEDs and the buzzer run from the main battery. On USB power alone the start-up checks fail at the ADC, and the LEDs cannot light.
4. **Both igniters share one 10 A fast fuse (F2).** Two low-resistance igniters fired together from a full 3S pack can draw more than 10 A. Check the igniters' resistance against the fuse before firing both channels.
5. The PCB keeps the pyro return (NT5) on its own path to the battery's GND pad, away from the ADC/bridge ground. Keep external wiring the same way.
6. Keep the igniters disconnected and the key OFF during all bench work and flashing.

## Test plug (pre-arm short check)

**Why.** The igniters are switched on their low side, so the arm key is the only thing between the battery and an igniter. If an igniter's low side (J9.2 / J10.2) touches ground, or its MOSFET has failed short, the igniter fires the instant the real key goes in. The test plug energises the bus through a resistor that limits the current to a level that cannot fire an igniter. A fault then shows up as a collapsed bus instead of an ignition.

**Build it.**
- Use a plug that fits your arm-key connector on J8, with a **2.2 kΩ, ≥ 0.25 W resistor** across its contacts instead of a short.
- Worst-case current through an igniter is 12.6 V / 2.2 kΩ = **5.7 mA**. Check your igniter's datasheet: its no-fire current must be at least 10× that (≥ 60 mA). If it is not, use a larger resistor. The healthy bus then reads lower than the table below, but a short still reads near 0 V.
- Label it clearly (for example a red tag reading "TEST — NOT A KEY"). With it fitted the firmware sees the key as ON and will even let you ARM and FIRE, but the pulse delivers only milliamps and nothing lights.
- Never wire the resistor permanently across the key. The key would then always read ON, and key-OFF aborts would stop working.

**Readings**, about 2 s after inserting the plug, with the battery near 12.6 V. Read them in the app (Stand page: the **Arm key and pyro bus** and **Igniters** cards, refreshed every second) or from the 5 s serial heartbeat (`key=`, `bus=`, `bat=`, `J9=`, `J10=`):

| Reading | Meaning | Action |
|---|---|---|
| Key ON, bus at least 90% of battery (typically 94–98%), `GOOD` on each fitted igniter | healthy | remove the test plug, continue |
| Key OFF, bus near 0 V (the heartbeat shows about 1.6 V, its floor), battery normal | **short to ground on the bus or an igniter's low side, or a shorted MOSFET** | **do not insert the key.** Remove the plug, disconnect the igniters, find the fault |
| Key ON but bus below 90% of battery | something on the pyro side leaks to ground | find it before arming |
| Key ON, an igniter you fitted reads `OPEN` | bad igniter or connection | fix it; FIRE would skip that channel |

With no igniters fitted the bus reads about 98% of battery, with one about 96%, and with two about 94%. The ESP32 ADC is accurate to roughly ±3%, so treat these as approximate.

## Operational checklist

**Before power**
1. Arm key OFF (removed). Igniters disconnected.
2. A USB serial monitor is optional (boot log and the 5 s heartbeat). **Anything typed into it aborts**, so do not type into it during a test unless you mean to abort.

**Before arming**
1. Power the stand, join the laptop to the **ARROW-Stand** network, and connect in the app. Every start-up check must pass; the stand shows IDLE (green solid, blue heartbeat) and the app shows the key OFF.
2. Clear the area. Only the operator remains, at a safe distance with a clear line of sight. Check the WiFi link at that distance: the app's link chip should stay green.
3. Connect the igniter(s) with the key OFF. **Meter each one across its J9/J10 terminal screws** (not across the igniter's own leads, so the screw contacts are included). It must read the igniter's rated resistance, typically 1–2 Ω. Anything far above that is a bad contact: reseat it and measure again. Continuity `GOOD` cannot catch this.
4. **Test plug check** (see [Test plug](#test-plug-pre-arm-short-check)): insert the test plug and wait about 2 s.
   - Pass: key ON, bus at least 90% of battery, `GOOD` on every igniter you mean to fire.
   - Bus near 0 V: **stop. Do not insert the key.** There is a short.
   - Remove the test plug.
5. Insert the real key last and retreat to the laptop.
6. On **Arm & Fire**, every live check must be green: key ON, bus at least 9 V, `GOOD` on every igniter you mean to fire. The page names the channels that will fire.

**Arming and firing**
1. **ARM**, then **HOLD TO FIRE** for 1.5 s within the 60 s arm window. The 30 s countdown runs on the stand.
2. To abort: **ABORT**, Esc or Space in the app, or turn the key OFF. The last 5 s are red solid plus buzzer at the stand.
3. At T-0 the radio goes quiet until the capture is saved (up to 20 s). That is expected; ABORT and the key still work.

**After the test**
1. The capture arrives in Results by itself. Wait for POSTBURN (20 s) to end and IDLE to return: 32 s after T-0 (12 s FIRING plus 20 s POSTBURN).
2. **If no ignition was seen, treat it as a hang-fire.** The motor can still light. Static fire 2 lit 2.3 s after the igniter current had stopped (4.3 s after T-0). Keep clear for at least 60 s after T-0 before approaching.
3. Turn the arm key OFF (from a safe position if the key is remote) and disconnect the igniter before approaching.
4. The SD card keeps the master copy (`ARROW_nnnn.csv`, `BURST_nnnn.bin/.json`). Log any anomalies.

## Change control

Any change touching ignition, the watchdog, the state machine or the comms safety semantics (authentication, the lease, aborts, the quiet window) must include:
1. A short rationale.
2. Validation notes: what was checked and how.
3. Confirmation that the gates still default LOW and the hardware cutoff is still armed before the gates energise.
