#pragma once
// ignition.h — MOSFET gate control for the two pyro channels.
//
// SAFETY INVARIANTS (must never be violated):
//   - Both gates are driven OUTPUT LOW in begin(), which runs as the very first
//     statement of setup(). The external 10k pull-downs hold them LOW during boot
//     and reset, before any firmware runs at all.
//   - forceSafe() pulls both gates LOW immediately, regardless of firing state, and
//     is safe to call from any context including a timer callback.
//   - fire() is a no-op if already firing (no re-entrant/extended pulse).
//
// PULSE CUTOFF IS HARDWARE-TIMED
// ------------------------------
// The Teensy ended the pulse from a millis() check inside loop(). On the ESP32 the
// same loop shares core 1 with SD writes, and a card garbage-collection stall can
// block for 100-250 ms — which would have silently extended a live ignition pulse by
// that much. So the authoritative cutoff is a one-shot esp_timer whose callback runs
// in the esp_timer task at priority 22, above every task in this firmware and on
// whichever core is free. update() still polls as a redundant backup path.

#include <Arduino.h>
#include "esp_timer.h"
#include "config.h"

class Ignition {
public:
    Ignition() : _isFiring(false), _fireEndMs(0), _timer(nullptr) {}

    // Call as the first statement of setup(). Drives both gates OUTPUT LOW and
    // creates the cutoff timer. Safety-critical.
    void begin();

    // No continuity sense circuit is fitted on this build — always CONT_GOOD.
    uint8_t checkContinuity() const { return CONT_GOOD; }

    // Drive both gates HIGH for pulseMs, then cut off automatically.
    // No-op if already firing.
    void fire(uint16_t pulseMs);

    // Redundant backup for the esp_timer cutoff. Call from the state task tick.
    void update();

    // Emergency safe: both gates LOW immediately, timer cancelled, state cleared.
    void forceSafe();

    bool isFiring() const { return _isFiring; }

private:
    volatile bool     _isFiring;
    uint32_t          _fireEndMs;
    esp_timer_handle_t _timer;

    static void _onTimeout(void* arg);
    void _stopFire();
};
