// leds.cpp — LED and buzzer status indicator implementation.
// Patterns mirror leds.py exactly, with ticks_ms() replaced by millis().

#include "leds.h"

void LEDs::begin() {
    pinMode(LED_RED_PIN,   OUTPUT);
    pinMode(LED_GREEN_PIN, OUTPUT);
    pinMode(LED_BLUE_PIN,  OUTPUT);
    pinMode(BUZZER_PIN,    OUTPUT);
    allOff();
}

void LEDs::updateStatus(uint8_t state, uint8_t continuity, uint16_t batteryMv) {
    _state       = state;
    _continuity  = continuity;
    _batteryMv   = batteryMv;
    _updateLeds();
}

void LEDs::_updateLeds() {
    if (_state == STATE_IDLE) {
        if (_continuity == CONT_GOOD) {
            // Solid green + blue: ready to arm
            digitalWrite(LED_RED_PIN,   LOW);
            digitalWrite(LED_GREEN_PIN, HIGH);
            digitalWrite(LED_BLUE_PIN,  HIGH);
            _stopBuzzer();
        } else {
            // Green slow-blink: waiting for continuity
            digitalWrite(LED_RED_PIN,   LOW);
            digitalWrite(LED_GREEN_PIN, _blinkOn(1000, 500) ? HIGH : LOW);
            digitalWrite(LED_BLUE_PIN,  LOW);
            if (_continuity == CONT_SHORT) {
                _beepRapid();  // Warn: short circuit
            } else {
                _stopBuzzer();
            }
        }

    } else if (_state == STATE_ARMED) {
        // Red fast-blink 4 Hz, blue on, slow beep
        digitalWrite(LED_RED_PIN,   _blinkOn(250, 125) ? HIGH : LOW);
        digitalWrite(LED_GREEN_PIN, LOW);
        digitalWrite(LED_BLUE_PIN,  HIGH);
        _beepSlow();

    } else if (_state == STATE_FIRING) {
        // Red solid, blue on, continuous tone
        digitalWrite(LED_RED_PIN,   HIGH);
        digitalWrite(LED_GREEN_PIN, LOW);
        digitalWrite(LED_BLUE_PIN,  HIGH);
        _beepContinuous();

    } else if (_state == STATE_COOLDOWN) {
        // Green slow-blink, blue on
        digitalWrite(LED_RED_PIN,   LOW);
        digitalWrite(LED_GREEN_PIN, _blinkOn(1000, 500) ? HIGH : LOW);
        digitalWrite(LED_BLUE_PIN,  HIGH);
        _stopBuzzer();

    } else if (_state == STATE_FAULT) {
        // Red/green alternating fast-blink, rapid beep
        bool redOn = _blinkOn(200, 100);
        digitalWrite(LED_RED_PIN,   redOn ? HIGH : LOW);
        digitalWrite(LED_GREEN_PIN, redOn ? LOW  : HIGH);
        digitalWrite(LED_BLUE_PIN,  LOW);
        _beepRapid();
    }
}

// ── Buzzer helpers ─────────────────────────────────────────────────────────

void LEDs::_beepSlow() {
    // 1 Hz: on for 500 ms, off for 500 ms
    if (_blinkOn(1000, 500)) {
        tone(BUZZER_PIN, 2000);
    } else {
        noTone(BUZZER_PIN);
    }
}

void LEDs::_beepFast() {
    // 4 Hz: on for 125 ms, off for 125 ms
    if (_blinkOn(250, 125)) {
        tone(BUZZER_PIN, 2000);
    } else {
        noTone(BUZZER_PIN);
    }
}

void LEDs::_beepContinuous() {
    tone(BUZZER_PIN, 2000);
}

void LEDs::_beepRapid() {
    // 10 Hz: on for 50 ms, off for 50 ms, lower pitch
    if (_blinkOn(100, 50)) {
        tone(BUZZER_PIN, 1500);
    } else {
        noTone(BUZZER_PIN);
    }
}

void LEDs::_stopBuzzer() {
    noTone(BUZZER_PIN);
}

void LEDs::selfTest() {
    // R
    digitalWrite(LED_RED_PIN, HIGH); delay(1000);
    digitalWrite(LED_RED_PIN, LOW);
    // G
    digitalWrite(LED_GREEN_PIN, HIGH); delay(1000);
    digitalWrite(LED_GREEN_PIN, LOW);
    // B
    digitalWrite(LED_BLUE_PIN, HIGH); delay(1000);
    digitalWrite(LED_BLUE_PIN, LOW);
    // All on + beep (2 s)
    digitalWrite(LED_RED_PIN,   HIGH);
    digitalWrite(LED_GREEN_PIN, HIGH);
    digitalWrite(LED_BLUE_PIN,  HIGH);
    tone(BUZZER_PIN, 2000); delay(2000); noTone(BUZZER_PIN);
    allOff();
}

void LEDs::allOff() {
    digitalWrite(LED_RED_PIN,   LOW);
    digitalWrite(LED_GREEN_PIN, LOW);
    digitalWrite(LED_BLUE_PIN,  LOW);
    noTone(BUZZER_PIN);
}
