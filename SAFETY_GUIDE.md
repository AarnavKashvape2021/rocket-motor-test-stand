# ARROW Safety Guide: ESP32 DevKit

> **SAFETY:** Treat both pyro channels as live energy hardware at all times.

## Fail-safe design (as implemented in `esp32_firmware/`)

- **Gates default LOW.** `Ignition::begin()` is the first call in `setup()`. It writes LOW before `pinMode(OUTPUT)` on both gates (GPIO12 and GPIO13), then writes LOW again. External 10 kΩ pull-downs hold the gates LOW through boot, reset, and any watchdog reset.
- **Hardware pulse cutoff.** `Ignition::fire()` arms a one-shot `esp_timer` for `DEFAULT_FIRE_PULSE_MS` (2000 ms) **before** energising the gates. If the timer cannot be armed, it refuses to fire.
  - `Ignition::update()`, run on every 2 ms state tick, is a redundant millis()-based backup.
  - The ADC task priority is `static_assert`ed below the esp_timer task, so a busy ADC loop cannot starve the cutoff.
- **No re-entrant fire.** A second `fire()` call during a pulse is ignored; the pulse cannot be extended.
- **Watchdog.** The ADC and state tasks are subscribed to the IDF task watchdog (8 s, panic → reset). The SD task is deliberately not subscribed, so a wedged card costs data but never resets the stand mid-burn. After any reset the pull-downs hold the gates LOW.
- **Fatal init halts.** If the ADC does not respond, any ADS1262 register fails its boot read-back, or the frame ring cannot be allocated, the firmware forces the gates safe and blinks red forever. The state machine never starts, so the button cannot begin a countdown.
- **Abort.** A second button press during COUNTDOWN (first 25 s) or WARNING (last 5 s) cancels back to IDLE. Once FIRING starts it cannot be cancelled from the button.
- **No continuity sensing.** No sense circuit is fitted; the firmware always reports `CONT_GOOD`. Check igniter continuity by hand with a meter **before** connecting the firing supply.

## Hardware requirements

1. **GPIO12 (pyro ch1) is the MTDI strapping pin.** It must be LOW at reset or the ESP32 selects 1.8 V flash and will not boot. The gate pull-down must be populated. Never fit a pull-up on this gate.
2. **GPIO15 (button) is MTDO.** Holding the button through boot only silences the ROM boot log, which is harmless.
3. **The LED and buzzer pins in `config.h` are placeholders** (`TODO: confirm`). Verify them against your wiring before relying on the red-LED/buzzer warning phase.
4. Separate the igniter power path from logic power. Use a single-point ground, with the igniter return kept off the ADC/bridge ground.
5. Keep the igniter disconnected during all bench work and flashing.

## Operational checklist

**Before power**
1. Confirm the gate pull-downs are populated.
2. Igniter disconnected; firing supply off.

**Before pressing the button**
1. Check the serial boot log:
   - `[ADC] verifyId... OK`
   - tare converged
   - `[ADC] register check OK (9 registers)`
   - SD logger `OK`
   - ring allocated
2. Confirm the stand is IDLE (green solid, blue heartbeat).
3. Clear the area. Only the operator remains, at a safe distance with a clear line of sight.
4. Connect the igniter last, then enable the firing supply.

**During the countdown**
- To abort, press the button again before FIRING. The last 5 s are red solid plus buzzer.

**After the test**
1. Wait for POSTBURN (20 s) to end and IDLE to return. That is 32 s after T-0: 12 s FIRING plus 20 s POSTBURN.
2. **If no ignition was seen, treat it as a hang-fire.** The motor can still light. Static fire 2 lit 2.3 s after the igniter current had stopped (4.3 s after T-0). Keep clear for at least 60 s after T-0 before approaching.
3. Disable the firing supply and disconnect the igniter before approaching.
4. Recover the SD card (`ARROW_nnnn.csv`, `BURST_nnnn.bin/.json`) and log any anomalies.

## Change control

Any change touching ignition, the watchdog, the state machine or (later) comms safety semantics must include:
1. A short rationale.
2. Validation notes: what was checked and how.
3. Confirmation that the gates still default LOW and the hardware cutoff is still armed before the gates energise.
