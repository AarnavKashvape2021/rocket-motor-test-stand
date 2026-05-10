# ORBIT Motor Test Stand - Agent Instructions

## Scope
- This workspace is currently specification-first. There is no implementation code yet.
- Use this file to guide code generation and edits once the planned files are created.

## Primary References
- Read [plan.md](plan.md) first. It is the authoritative implementation spec.
- Read [Hardware Ref.md](Hardware%20Ref.md) before any hardware-facing firmware changes.
- Read [PIN_REFERENCE.md](PIN_REFERENCE.md) for GPIO pin mappings and constraints.

## Pin Configuration
- **All GPIO pins are centralized:** `pico_firmware/config.py` and `pico_firmware_arduino/config.h`
- **Never hardcode pin numbers** in module code. Always import from config.
- **When changing pins:** update both config files, verify safety constraints, rebuild both targets
- See [PIN_REFERENCE.md](PIN_REFERENCE.md) for the complete pin map and change procedures

## What To Build
- Follow the exact structure and module boundaries defined in [plan.md](plan.md):
  - `pico_firmware/` for MicroPython on Pico 2W.
  - `desktop_app/` for Python 3.11 desktop tooling.

## Safety-Critical Rules (Do Not Violate)
- Never allow ignition output to float at boot/reset. MOSFET gate must default LOW.
- Preserve explicit emergency-safe behavior (`force_safe`) in watchdog, disconnect, timeout, and exception paths.
- Do not weaken arm/fire/disarm state-gating logic.
- Keep continuity checks passive and threshold-based as specified.

## Protocol And Data Rules
- Keep packet framing, packet types, and CRC behavior identical across firmware and desktop sides.
- Keep all multi-byte payload fields little-endian unless the spec explicitly says otherwise.
- If changing protocol-related constants, update both sides in the same change.

## Firmware Concurrency Rules
- Core 1 reads ADC and appends samples only.
- Core 0 handles state machine, comms, and safety actions.
- Keep SPI clock at or below the limit defined in [plan.md](plan.md).

## Desktop App Rules
- Use Qt signals for cross-thread communication; do not update UI widgets from worker threads.
- Keep units consistent end-to-end: force in N, time in s, raw ADC in counts.

## Working Conventions For Agents
- Prefer small, reviewable commits grouped by subsystem (`ads1262`, `ignition`, `comms`, `ui`, etc.).
- When implementing from [plan.md](plan.md), preserve signatures, constants, and packet formats exactly.
- When a safety behavior is changed, include a short rationale and a validation note in the commit/PR.

## Ambiguities And Conflict Handling
- If [plan.md](plan.md) and [Hardware Ref.md](Hardware%20Ref.md) disagree, treat [plan.md](plan.md) as the implementation source of truth and flag the conflict in your response.
- If a requested change would violate any safety-critical rule above, stop and ask for explicit confirmation before proceeding.

## Current Workspace Status
- There are no runnable build/test commands yet because implementation files are not present.
- After code scaffolding exists, add concrete run/test commands here.