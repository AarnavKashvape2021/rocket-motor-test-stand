// ignition.cpp — MOSFET gate control and continuity checking implementation.

#include "ignition.h"

void Ignition::begin() {
    // SAFETY: set both gates LOW before declaring as output.
    // External 10kΩ pull-downs hold both LOW during boot/reset.
    digitalWrite(MOSFET_GATE_PIN,   LOW); pinMode(MOSFET_GATE_PIN,   OUTPUT); digitalWrite(MOSFET_GATE_PIN,   LOW);
    digitalWrite(MOSFET_GATE_PIN_2, LOW); pinMode(MOSFET_GATE_PIN_2, OUTPUT); digitalWrite(MOSFET_GATE_PIN_2, LOW);

    _isFiring    = false;
    _fireEndTime = 0;
}

uint8_t Ignition::checkContinuity() {
    // Continuity sensing bypassed — homemade charges, no sense circuit fitted.
    return CONT_GOOD;
}

void Ignition::fire(uint16_t pulseMs) {
    if (_isFiring) return;  // Guard: no re-entrant fire

    _isFiring    = true;
    _fireEndTime = millis() + (uint32_t)pulseMs;
    digitalWrite(MOSFET_GATE_PIN,   HIGH);
    digitalWrite(MOSFET_GATE_PIN_2, HIGH);
}

void Ignition::update() {
    if (_isFiring && (millis() >= _fireEndTime)) {
        _stopFire();
    }
}

void Ignition::_stopFire() {
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    _isFiring    = false;
    _fireEndTime = 0;
}

void Ignition::forceSafe() {
    // Unconditional gate LOW on both channels — called from any safety/exception path.
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    _isFiring    = false;
    _fireEndTime = 0;
}
