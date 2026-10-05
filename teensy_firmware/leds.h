#pragma once
// leds.h — LED and buzzer status indicator management.
// All patterns are non-blocking: use millis(), never delay().
// Buzzer is passive piezo driven by tone()/noTone().

#include <Arduino.h>
#include "config.h"

class LEDs {
public:
    LEDs() : _state(STATE_IDLE), _continuity(CONT_UNKNOWN), _batteryMv(0) {}

    // Set pin modes and turn everything off. Call once from setup().
    void begin();

    // Update internal state and refresh LEDs + buzzer.
    // Call every Core 0 loop iteration.
    void updateStatus(uint8_t state, uint8_t continuity, uint16_t batteryMv);

    // Turn off all LEDs and stop the buzzer.
    void allOff();

    // Blocking boot self-test: cycles R→G→B→all+beep→off. ~900 ms total.
    void selfTest();

private:
    uint8_t  _state;
    uint8_t  _continuity;
    uint16_t _batteryMv;

    void _updateLeds();

    // Non-blocking blink helper: returns true during the ON half of the period.
    // period_ms: full on+off cycle. duty_ms: how long the ON portion lasts.
    static bool _blinkOn(uint32_t periodMs, uint32_t dutyMs) {
        return (millis() % periodMs) < dutyMs;
    }

    void _beepSlow();        // 1 Hz beep (armed)
    void _beepFast();        // 4 Hz beep (armed fast)
    void _beepContinuous();  // Continuous tone (firing)
    void _beepRapid();       // Rapid 10 Hz (fault)
    void _stopBuzzer();
};
