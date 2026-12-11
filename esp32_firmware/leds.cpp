// leds.cpp — LED and buzzer status indicator implementation.
// Patterns mirror the Teensy build. On PCB rev A every LED and the buzzer sit behind a
// low-side IRLML6244 with a gate pull-down, so HIGH = on and an unpowered pin = off.

#include "leds.h"

void LEDs::begin() {
    pinMode(LED_RED_PIN,   OUTPUT);
    pinMode(LED_GREEN_PIN, OUTPUT);
    pinMode(LED_BLUE_PIN,  OUTPUT);
    // BUZZER_PIN is GPIO12, the MTDI strap: R60 already holds it LOW through reset.
    digitalWrite(BUZZER_PIN, LOW);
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
            _buzz();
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

        case STATE_WAIT_LINK:
            // Blue blink every 2 s: self-test done, waiting for the app to take control
            digitalWrite(LED_RED_PIN,   LOW);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  _blinkOn(2000, 150) ? HIGH : LOW);
            _stopBuzzer();
            break;

        case STATE_INIT:
            // Blue 4 Hz: start-up checks running (ADC, tare, SD)
            digitalWrite(LED_RED_PIN,   LOW);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  _blinkOn(250, 125) ? HIGH : LOW);
            _stopBuzzer();
            break;

        case STATE_ARMED:
            // Red 1 Hz: armed, waiting for FIRE from the app
            digitalWrite(LED_RED_PIN,   _blinkOn(1000, 500) ? HIGH : LOW);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  LOW);
            _stopBuzzer();
            break;

        case STATE_FAULT:
            // Red 4 Hz: fault. Gates are LOW; the app shows the reason.
            digitalWrite(LED_RED_PIN,   _blinkOn(250, 125) ? HIGH : LOW);
            digitalWrite(LED_GREEN_PIN, LOW);
            digitalWrite(LED_BLUE_PIN,  LOW);
            _stopBuzzer();
            break;

        default:
            break;
    }
}

void LEDs::_buzz() {
    if (_buzzing) return;
    if (BUZZER_IS_ACTIVE) digitalWrite(BUZZER_PIN, HIGH);
    else                  tone(BUZZER_PIN, BUZZER_FREQ_HZ);
    _buzzing = true;
}

void LEDs::_stopBuzzer() {
    if (!_buzzing) return;
    if (!BUZZER_IS_ACTIVE) noTone(BUZZER_PIN);
    digitalWrite(BUZZER_PIN, LOW);
    _buzzing = false;
}

void LEDs::selfTest() {
    digitalWrite(LED_RED_PIN, HIGH);   delay(1000); digitalWrite(LED_RED_PIN,   LOW);
    digitalWrite(LED_GREEN_PIN, HIGH); delay(1000); digitalWrite(LED_GREEN_PIN, LOW);
    digitalWrite(LED_BLUE_PIN, HIGH);  delay(1000); digitalWrite(LED_BLUE_PIN,  LOW);

    digitalWrite(LED_RED_PIN,   HIGH);
    digitalWrite(LED_GREEN_PIN, HIGH);
    digitalWrite(LED_BLUE_PIN,  HIGH);
    _buzz();
    delay(2000);
    allOff();
}

void LEDs::allOff() {
    digitalWrite(LED_RED_PIN,   LOW);
    digitalWrite(LED_GREEN_PIN, LOW);
    digitalWrite(LED_BLUE_PIN,  LOW);
    _stopBuzzer();
}
