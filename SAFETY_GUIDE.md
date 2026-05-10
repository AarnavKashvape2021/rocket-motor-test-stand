# ORBIT Safety Guide

This guide documents safety-critical behavior for hardware, firmware, and operation.

> **SAFETY:** Treat the igniter channel as live energy hardware at all times.

## Safety Model

The system is designed around fail-safe defaults:

- Ignition output defaults LOW at startup.
- Firing is only allowed from the armed state.
- Timeout, disconnect, watchdog, and exception paths must return to safe state.

## Hardware Safety Requirements

1. MOSFET gate must have a physical pull-down resistor.
2. Logic and igniter power paths must be controlled and clearly separated.
3. Igniter wiring must be disconnected during bench development.
4. Grounding should use a defined single-point strategy per [Hardware Ref.md](Hardware%20Ref.md).

## Firmware Safety Behaviors

### Gate Default

- `pico_firmware/ignition.py` initializes MOSFET gate LOW.

### Force-safe API

- `Ignition.force_safe()` immediately disables firing.
- Force-safe behavior is expected in fault and emergency paths.

### State Gating

- Arm only from `STATE_IDLE`.
- Fire only from `STATE_ARMED`.
- Disarm from armed/cooldown returns to idle.

### Continuity Classification

Continuity input is classified as:
- `CONT_GOOD`
- `CONT_OPEN`
- `CONT_SHORT`
- `CONT_UNKNOWN`

Threshold constants are centralized in `pico_firmware/config.py` and mirrored in `pico_firmware_arduino/config.h`.

### Watchdog

- Hardware watchdog timeout is configured from `WATCHDOG_TIMEOUT_S`.
- Main loops must regularly feed the watchdog.

## Operational Safety Checklist

### Before Power

1. Verify MOSFET gate pull-down exists and is correctly wired.
2. Verify continuity divider wiring and expected ADC ranges.
3. Confirm pin assignments match [PIN_REFERENCE.md](PIN_REFERENCE.md).

### Before Arming

1. Confirm desktop app shows connected state.
2. Confirm continuity is `GOOD`.
3. Confirm arm timeout and fire pulse are expected values.

### During Test

1. Keep only required personnel near the stand.
2. Maintain clear emergency disarm procedure.
3. Do not bypass state-machine guards.

### After Test

1. Verify state returns to `IDLE`.
2. Remove igniter energy source.
3. Save/export data and log any anomalies.

## Change Control for Safety-Critical Edits

Any change touching ignition, watchdog, state machine, or comms safety semantics should include:

1. A short rationale.
2. Validation notes (what was checked and how).
3. Confirmation that force-safe behavior was preserved.

## Source References

- [plan.md](plan.md)
- [Hardware Ref.md](Hardware%20Ref.md)
- `pico_firmware/ignition.py`
- `pico_firmware/state_machine.py`
- `pico_firmware/watchdog.py`
