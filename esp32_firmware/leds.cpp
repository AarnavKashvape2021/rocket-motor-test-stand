// leds.cpp — LED and buzzer status indicator implementation.
// Patterns mirror the Teensy build exactly.

#include "leds.h"

void LEDs::begin() {
    pinMode(LED_RED_PIN,   OUTPUT);
    pinMode(LED_GREEN_PIN, OUTPUT);
    pinMode(LED_BLUE_PIN,  OUTPUT);
    pinMode(BUZZER_PIN,    OUTPUT);
    allOff();
}

void LEDs::updateStatus(uint8_t state) {
    _state = state;
    _updateLeds();
}

void LEDs::_updateLeds() {
    switch (_state) {
        case STATE_IDLE:
            // Green solid + blue 1 Hz heartbeat: safe, system alive
            digitalWrite(LED_RED_PIN,   LOW);
            digitalWrite(LED_GREEN_PIN, HIGH);
            digitalWrite(LED_BLUE_PIN,  _blinkOn(1000, 500) ? HIGH : LOW);
            _stopBuzzer();
            break;

        case STATE_COUNTDOWN:
            // Red 2 Hz blink: countdown running
            digitalWrite(LED_RED_PIN,   _blinkOn(500, 250) ? HIGH : LOW);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  LOW);
            _stopBuzzer();
            break;

        case STATE_WARNING:
            // Red solid + continuous buzzer: final 5 s
            digitalWrite(LED_RED_PIN,   HIGH);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  LOW);
            _buzz(2000);
            break;

        case STATE_FIRING:
            // All off during burst capture
            digitalWrite(LED_RED_PIN,   LOW);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  LOW);
            _stopBuzzer();
            break;

        case STATE_POSTBURN:
            // Blue solid: post-burn monitoring in progress
            digitalWrite(LED_RED_PIN,   LOW);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  HIGH);
            _stopBuzzer();
            break;

        default:
            break;
    }
}

void LEDs::_buzz(uint16_t freq) {
    if (_buzzerFreq == freq) return;  // already sounding at this pitch
    tone(BUZZER_PIN, freq);
    _buzzerFreq = freq;
}

void LEDs::_stopBuzzer() {
    if (_buzzerFreq == 0) return;
    noTone(BUZZER_PIN);
    digitalWrite(BUZZER_PIN, LOW);
    _buzzerFreq = 0;
}

void LEDs::selfTest() {
    digitalWrite(LED_RED_PIN, HIGH);   delay(1000); digitalWrite(LED_RED_PIN,   LOW);
    digitalWrite(LED_GREEN_PIN, HIGH); delay(1000); digitalWrite(LED_GREEN_PIN, LOW);
    digitalWrite(LED_BLUE_PIN, HIGH);  delay(1000); digitalWrite(LED_BLUE_PIN,  LOW);

    digitalWrite(LED_RED_PIN,   HIGH);
    digitalWrite(LED_GREEN_PIN, HIGH);
    digitalWrite(LED_BLUE_PIN,  HIGH);
    _buzz(2000);
    delay(2000);
    allOff();
}

void LEDs::allOff() {
    digitalWrite(LED_RED_PIN,   LOW);
    digitalWrite(LED_GREEN_PIN, LOW);
    digitalWrite(LED_BLUE_PIN,  LOW);
    _stopBuzzer();
}
