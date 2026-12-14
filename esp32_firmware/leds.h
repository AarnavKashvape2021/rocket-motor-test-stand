#pragma once
// leds.h — LED and buzzer status indicators.
// All patterns are non-blocking (millis()-derived), except the boot self-test.
// Buzzer BZ1 hangs off a low-side FET (PCB rev A). A magnetic transducer is driven with
// tone()/noTone(); an active buzzer (config.h BUZZER_IS_ACTIVE) is switched DC.

#include <Arduino.h>
#include "config.h"

class LEDs {
public:
    LEDs() : _state(STATE_WAIT_LINK), _buzzing(false) {}

    // Set pin modes and turn everything off. Call once from setup().
    void begin();

    // Refresh LEDs + buzzer for the given state. Call every state-task tick.
    void updateStatus(uint8_t state);

    void allOff();

    // Blocking boot self-test: R -> G -> B -> all + beep -> off. ~5 s total.
    void selfTest();

private:
    uint8_t  _state;
    bool     _buzzing;

    void _updateLeds();

    // Non-blocking blink helper: true during the ON portion of the period.
    static bool _blinkOn(uint32_t periodMs, uint32_t dutyMs) {
        return (millis() % periodMs) < dutyMs;
    }

    // tone() reprograms an LEDC channel on every call, so re-issuing it on each 2 ms
    // tick would be pure churn (and audibly restarts the waveform). These latch on
    // _buzzing and only touch the hardware when the buzzer turns on or off.
    void _buzz();
    void _stopBuzzer();
};
