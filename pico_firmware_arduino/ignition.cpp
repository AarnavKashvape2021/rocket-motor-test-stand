// ignition.cpp — MOSFET gate control and continuity checking implementation.

#include "ignition.h"

void Ignition::begin() {
    // SAFETY: set gate LOW before declaring pin as output, then set OUTPUT.
    // The external 10kΩ pull-down provides a hardware safety net during boot.
    digitalWrite(MOSFET_GATE_PIN, LOW);
    pinMode(MOSFET_GATE_PIN, OUTPUT);
    digitalWrite(MOSFET_GATE_PIN, LOW);  // Redundant — belt-and-suspenders.

    _isFiring    = false;
    _fireEndTime = 0;
}

uint8_t Ignition::checkContinuity() {
    // Average 10 readings for noise rejection.
    // analogReadResolution(12) must be set in setup() for 12-bit range.
    uint32_t sum = 0;
    for (int i = 0; i < 10; i++) {
        sum += (uint32_t)analogRead(CONTINUITY_PIN);
    }
    uint16_t avg12 = (uint16_t)(sum / 10);

    if (avg12 > CONTINUITY_OPEN_MIN) {
        return CONT_OPEN;
    } else if (avg12 < CONTINUITY_SHORT_MAX) {
        return CONT_SHORT;
    } else if (avg12 >= CONTINUITY_GOOD_MIN && avg12 <= CONTINUITY_GOOD_MAX) {
        return CONT_GOOD;
    } else {
        return CONT_UNKNOWN;
    }
}

void Ignition::fire(uint16_t pulseMs) {
    if (_isFiring) return;  // Guard: no re-entrant fire

    _isFiring    = true;
    _fireEndTime = millis() + (uint32_t)pulseMs;
    digitalWrite(MOSFET_GATE_PIN, HIGH);
}

void Ignition::update() {
    if (_isFiring && (millis() >= _fireEndTime)) {
        _stopFire();
    }
}

void Ignition::_stopFire() {
    digitalWrite(MOSFET_GATE_PIN, LOW);
    _isFiring    = false;
    _fireEndTime = 0;
}

void Ignition::forceSafe() {
    // Unconditional gate LOW — called from any safety/exception path.
    digitalWrite(MOSFET_GATE_PIN, LOW);
    _isFiring    = false;
    _fireEndTime = 0;
}
