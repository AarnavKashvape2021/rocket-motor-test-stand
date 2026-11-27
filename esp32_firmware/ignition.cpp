// ignition.cpp — MOSFET gate control implementation.

#include "ignition.h"

void Ignition::begin() {
    // SAFETY: write the level before switching the pin to an output, so the pin never
    // drives a stale HIGH for the instant between pinMode() and digitalWrite(). Then
    // write LOW again as a belt-and-braces confirmation.
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    pinMode(MOSFET_GATE_PIN,        OUTPUT);
    digitalWrite(MOSFET_GATE_PIN,   LOW);

    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    pinMode(MOSFET_GATE_PIN_2,      OUTPUT);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);

    _isFiring  = false;
    _fireEndMs = 0;

    if (_timer == nullptr) {
        const esp_timer_create_args_t args = {
            .callback        = &Ignition::_onTimeout,
            .arg             = this,
            .dispatch_method = ESP_TIMER_TASK,
            .name            = "pyro_cutoff",
            .skip_unhandled_events = false,
        };
        esp_timer_handle_t t = nullptr;
        // On failure _timer stays nullptr, cutoffReady() is false, and fire() refuses.
        if (esp_timer_create(&args, &t) == ESP_OK) _timer = t;
    }
}

bool Ignition::fire(uint16_t pulseMs, uint8_t channelMask) {
    if (_isFiring) return false;  // Guard: no re-entrant fire, no pulse extension
    channelMask &= (PYRO_CH1 | PYRO_CH2);
    if (channelMask == 0) return false;

    // No hardware cutoff, no fire. Until 2026-11 a missing timer was skipped and the gates
    // went live anyway, leaving only update()'s millis() backup. That backup runs on the
    // state task, which shares core 1 with SD writes, so a card stall could have stretched
    // a live pulse.
    if (_timer == nullptr) return false;

    _isFiring  = true;
    _fireEndMs = millis() + (uint32_t)pulseMs;

    // Arm the cutoff BEFORE energising the gates. If the timer start were to fail,
    // the gates must not already be live with nothing scheduled to lower them.
    esp_timer_stop(_timer);  // no-op if not running; guarantees a clean re-arm
    if (esp_timer_start_once(_timer, (uint64_t)pulseMs * 1000ULL) != ESP_OK) {
        _isFiring  = false;
        _fireEndMs = 0;
        return false;  // refuse to fire without a hardware cutoff armed
    }

    if (channelMask & PYRO_CH1) digitalWrite(MOSFET_GATE_PIN,   HIGH);
    if (channelMask & PYRO_CH2) digitalWrite(MOSFET_GATE_PIN_2, HIGH);
    return true;
}

void Ignition::_onTimeout(void* arg) {
    static_cast<Ignition*>(arg)->_stopFire();
}

void Ignition::update() {
    // Redundant backup for the esp_timer cutoff above. Under normal operation the
    // timer has already fired and cleared _isFiring before this ever comes true.
    if (_isFiring && (int32_t)(millis() - _fireEndMs) >= 0) {
        _stopFire();
    }
}

void Ignition::_stopFire() {
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    _isFiring  = false;
    _fireEndMs = 0;
}

void Ignition::forceSafe() {
    // Unconditional: gates LOW first, then tear down the timer. Ordering matters —
    // the pins go safe before anything that could fail or block.
    digitalWrite(MOSFET_GATE_PIN,   LOW);
    digitalWrite(MOSFET_GATE_PIN_2, LOW);
    if (_timer != nullptr) esp_timer_stop(_timer);
    _isFiring  = false;
    _fireEndMs = 0;
}
