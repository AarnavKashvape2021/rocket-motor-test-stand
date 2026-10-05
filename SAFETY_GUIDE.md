# ARROW Safety Guide: Teensy 4.1 (frozen archive)

> **SAFETY:** Treat both pyro channels as live energy hardware at all times. This branch is a frozen archive; see README "Known issues" before using it for a real test.

## Fail-safe design

- **Gates default LOW.** `Ignition::begin()` writes LOW before `pinMode(OUTPUT)` on both gates (pins 23 and 22). External 10 kΩ pull-downs hold the gates LOW during boot, reset, and after a watchdog reset.
- **No re-entrant fire.** `Ignition::fire()` returns immediately if a pulse is already active, so a pulse cannot be extended.
- **Pulse end is software-timed.** `Ignition::update()` (called from the state machine every loop) lowers the gates after `DEFAULT_FIRE_PULSE_MS` (2000 ms). There is no hardware-timer backup. A hung loop is caught only by the 8 s hardware watchdog.
- **Abort.** A second button press during COUNTDOWN or WARNING cancels the sequence. Once FIRING starts it cannot be cancelled from the button.
- **No continuity sensing.** No sense circuit is fitted; the firmware always reports `CONT_GOOD`. Check igniter continuity by hand with a meter **before** connecting the firing supply.

## Hardware requirements

1. A physical pull-down resistor on every MOSFET gate.
2. Separate the igniter power path from logic power. Use a single-point ground, with the igniter return kept off the ADC ground.
3. Keep the igniter disconnected during all bench work and firmware flashing.

## Operational checklist

**Before power**
1. Confirm the gate pull-downs are populated.
2. Igniter disconnected; firing supply off.

**Before pressing the button**
1. Confirm the boot log shows ADC OK, SD OK and the expected MODE2 read-back.
2. Confirm the stand is in IDLE (green solid, blue heartbeat).
3. Clear the area. Only the operator remains, at a safe distance with a clear line of sight.
4. Connect the igniter last, then enable the firing supply.

**During the countdown**
- To abort, press the button again before FIRING (red solid + buzzer is the last 5 s).

**After the test**
1. Wait for POSTBURN to finish and IDLE to return.
2. Disable the firing supply and disconnect the igniter before approaching.
3. Recover the SD card and log any anomalies.

## Change control

Any change touching ignition, the watchdog or the state machine needs a short rationale, validation notes, and confirmation that the gates still default LOW.
