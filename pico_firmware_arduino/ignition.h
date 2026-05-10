#pragma once
// ignition.h — MOSFET gate control and continuity checking.
//
// Safety invariants (must never be violated):
//   - MOSFET_GATE_PIN is set OUTPUT LOW in begin(). The external 10kΩ pull-down
//     holds it LOW during Pico boot/reset even before begin() runs.
//   - forceSafe() pulls the gate LOW immediately, regardless of firing state.
//   - fire() is a no-op if already firing.

#include <Arduino.h>
#include "config.h"

class Ignition {
public:
    Ignition() : _isFiring(false), _fireEndTime(0) {}

    // Call from setup(). Sets MOSFET_GATE_PIN OUTPUT LOW (safety-critical).
    void begin();

    // Read continuity ADC 10x, average, classify against 12-bit thresholds.
    // Returns CONT_GOOD, CONT_OPEN, CONT_SHORT, or CONT_UNKNOWN.
    // Requires analogReadResolution(12) called in setup().
    uint8_t checkContinuity();

    // Activate MOSFET gate HIGH for pulseMs milliseconds.
    // Records fireEndTime = millis() + pulseMs; gate is lowered by update().
    // No-op if already firing.
    void fire(uint16_t pulseMs);

    // Must be called every Core 0 loop iteration.
    // Checks if fire pulse has elapsed and lowers the gate if so.
    void update();

    // Emergency safe: gate LOW immediately, clear firing state.
    // Called on watchdog timeout, BT disconnect, disarm, or any exception path.
    void forceSafe();

    bool isFiring() const { return _isFiring; }

private:
    bool     _isFiring;
    uint32_t _fireEndTime;  // millis() timestamp when gate should go LOW

    void _stopFire();
};
