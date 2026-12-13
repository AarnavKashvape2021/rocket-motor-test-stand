# ARROW Safety Guide: ESP32 DevKit on the test stand DAQ PCB rev A

> **SAFETY:** Treat both pyro channels as live energy hardware at all times.

## Fail-safe design (as implemented in `esp32_firmware/`)

- **Arm key.** J8 sits in series with the pyro supply (battery → 10 A fuse F2 → key → both igniters). Key OFF removes ignition energy in hardware, whatever the firmware does. The firmware reads the bus behind the key on GPIO34 and treats it as ON above 6.0 V (after 50 ms) and OFF below 4.0 V (after 20 ms).
- **Gates default LOW.** `Ignition::begin()` is the first call in `setup()`. It writes LOW before `pinMode(OUTPUT)` on both gates (GPIO25 and GPIO26), then writes LOW again. External 10 kΩ pull-downs (R73, R77) hold the gates LOW through boot, reset, and any watchdog reset.
- **Hardware pulse cutoff.** `Ignition::fire()` arms a one-shot GPTimer alarm interrupt for `DEFAULT_FIRE_PULSE_MS` (5000 ms) **before** energising the gates. If the timer cannot be armed, it refuses to fire. If the timer could not even be created at boot, `setup()` halts with the red LED blinking, `fire()` refuses, and `FIRE` is refused before any countdown starts.
  - `Ignition::update()`, run on every 2 ms state tick, is a redundant millis()-based backup.
  - The ADC task priority is `static_assert`ed below the esp_timer task, so a busy ADC loop cannot starve the cutoff.
- **No re-entrant fire.** A second `fire()` call during a pulse is ignored; the pulse cannot be extended.
- **Watchdog.** The ADC and state tasks are subscribed to the IDF task watchdog (8 s, panic → reset). The SD task is deliberately not subscribed, so a wedged card costs data but never resets the stand mid-burn. After any reset the pull-downs hold the gates LOW.
- **Fatal init halts.** If the ADC does not respond, any ADS1262 register fails its boot read-back, or the frame ring cannot be allocated, the firmware forces the gates safe and blinks red forever. The state machine never starts, so no FIRE command can begin a countdown.
- **FIRE is gated.** The serial `FIRE` command is accepted only in IDLE, with the key ON, the bus at 9.0 V or more, and continuity on at least one igniter. Only the channels with continuity at that moment are fired. Input typed during boot is discarded.
- **Abort.** During COUNTDOWN and WARNING, any serial input (a bare Enter is enough), the key going OFF, or a latched igniter losing continuity aborts to IDLE with the gates forced LOW. During FIRING, any input or key OFF cuts the pulse at once. The capture continues.
- **USB loss does not abort.** Unplugging the cable is not detected. The key is the abort that always works.
- **Continuity sensing** (GPIO36/39) only works with the key ON, and it cannot tell an intact igniter from a dead short. A short from an igniter lead to ground, or a MOSFET that has failed short, bypasses the gate, so it fires the igniter **the moment the key goes in**. No firmware can prevent that. The [test plug check](#test-plug-pre-arm-short-check) finds it before the key goes in. Nor can it tell a good connection from a bad one: `GOOD` means anything under about 27 kΩ across the igniter (the 100k/10k sense divider), so a loose or oxidised lead that only passes milliamps still reads `GOOD`. On the 2026-12-12 bench run, a mis-seated lead measured about 1 kΩ and still showed `GOOD`. It heated only at the bad contact and could not have lit an igniter. **Meter every igniter at its terminal screws before arming** (checklist below).

## Hardware requirements

1. **R73 and R77 (gate pull-downs) must be populated.** They are all that holds the gates LOW before `setup()` runs.
2. **GPIO12 (buzzer) is the MTDI strapping pin.** It must be LOW at reset or the ESP32 selects 1.8 V flash and will not boot. R60 holds it LOW. Never fit a pull-up there.
3. **Battery required.** The ADS1262 analog supply, the LEDs and the buzzer run from the main battery. On USB power alone the stand halts at the ADC check, and the red LED cannot light.
4. **Both igniters share one 10 A fast fuse (F2).** Two low-resistance igniters fired together from a full 3S pack can draw more than 10 A. Check the igniters' resistance against the fuse before firing both channels.
5. The PCB keeps the pyro return (NT5) on its own path to the battery's GND pad, away from the ADC/bridge ground. Keep external wiring the same way.
6. Keep the igniters disconnected and the key OFF during all bench work and flashing.

## Test plug (pre-arm short check)

**Why.** The igniters are switched on their low side, so the arm key is the only thing between the battery and an igniter. If an igniter's low side (J9.2 / J10.2) touches ground, or its MOSFET has failed short, the igniter fires the instant the real key goes in. The test plug energises the bus through a resistor that limits the current to a level that cannot fire an igniter. A fault then shows up as a collapsed bus instead of an ignition.

**Build it.**
- Use a plug that fits your arm-key connector on J8, with a **2.2 kΩ, ≥ 0.25 W resistor** across its contacts instead of a short.
- Worst-case current through an igniter is 12.6 V / 2.2 kΩ = **5.7 mA**. Check your igniter's datasheet: its no-fire current must be at least 10× that (≥ 60 mA). If it is not, use a larger resistor. The healthy bus then reads lower than the table below, but a short still reads near 0 V.
- Label it clearly (for example a red tag reading "TEST — NOT A KEY"). With it fitted the firmware sees the key as ON and will even accept `FIRE`, but the pulse delivers only milliamps and nothing lights.
- Never wire the resistor permanently across the key. The key would then always read ON, and key-OFF aborts would stop working.

**Readings** (`STATUS`, about 1 s after inserting the plug, battery near 12.6 V):

| `STATUS` shows | Meaning | Action |
|---|---|---|
| `key=ON`, bus at least 90% of `battery` (typically 94–98%), `GOOD` on each fitted igniter | healthy | remove the test plug, continue |
| `key=OFF`, bus near 0 V, battery normal | **short to ground on the bus or an igniter's low side, or a shorted MOSFET** | **do not insert the key.** Remove the plug, disconnect the igniters, find the fault |
| `key=ON` but bus below 90% of `battery` | something on the pyro side leaks to ground | find it before arming |
| `key=ON`, an igniter you fitted reads `OPEN` | bad igniter or connection | fix it; `FIRE` would skip that channel |

With no igniters fitted the bus reads about 98% of battery, with one about 96%, and with two about 94%. The ESP32 ADC is accurate to roughly ±3%, so treat these as approximate.

## Operational checklist

**Before power**
1. Arm key OFF (removed). Igniters disconnected.
2. Serial monitor at 115200, line ending **Newline**.

**Before typing FIRE**
1. Check the serial boot log:
   - `[ADC] verifyId... OK`
   - tare converged
   - `[ADC] register check OK (9 registers)`
   - SD logger `OK`
   - ring allocated
2. Confirm the stand is IDLE (green solid, blue heartbeat) and the heartbeat shows `key=OFF`.
3. Clear the area. Only the operator remains, at a safe distance with a clear line of sight.
4. Connect the igniter(s) with the key OFF. **Meter each one across its J9/J10 terminal screws** (not across the igniter's own leads, so the screw contacts are included). It must read the igniter's rated resistance, typically 1–2 Ω. Anything far above that is a bad contact: reseat it and measure again. Continuity `GOOD` cannot catch this.
5. **Test plug check** (see [Test plug](#test-plug-pre-arm-short-check)): insert the test plug, wait about 1 s, and type `STATUS`.
   - Pass: `key=ON`, bus at least 90% of battery, `GOOD` on every igniter you mean to fire.
   - Bus near 0 V: **stop. Do not insert the key.** There is a short.
   - Remove the test plug.
6. Insert the real key last and retreat.
7. `STATUS` must show `key=ON`, a bus of at least 9 V, and `GOOD` on every igniter you mean to fire.

**During the countdown**
- To abort, press Enter (any input works) or turn the key OFF. The last 5 s are red solid plus buzzer.

**After the test**
1. Wait for POSTBURN (20 s) to end and IDLE to return. That is 32 s after T-0: 12 s FIRING plus 20 s POSTBURN.
2. **If no ignition was seen, treat it as a hang-fire.** The motor can still light. Static fire 2 lit 2.3 s after the igniter current had stopped (4.3 s after T-0). Keep clear for at least 60 s after T-0 before approaching.
3. Turn the arm key OFF (from a safe position if the key is remote) and disconnect the igniter before approaching.
4. Recover the SD card (`ARROW_nnnn.csv`, `BURST_nnnn.bin/.json`) and log any anomalies.

## Change control

Any change touching ignition, the watchdog, the state machine or (later) comms safety semantics must include:
1. A short rationale.
2. Validation notes: what was checked and how.
3. Confirmation that the gates still default LOW and the hardware cutoff is still armed before the gates energise.
