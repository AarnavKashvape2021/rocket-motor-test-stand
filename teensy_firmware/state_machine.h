#pragma once
// state_machine.h — Standalone button-triggered ignition state machine for ARROW.
// No wireless comms. Button press starts a 20-second countdown.
// A second press during countdown or warning phase cancels the sequence.
// Sequence: IDLE → COUNTDOWN (15 s, red blink) → WARNING (5 s, red solid + buzzer) → FIRING.

#include <Arduino.h>
#include "config.h"
#include "ignition.h"
#include "leds.h"

class StateMachine {
public:
    StateMachine(Ignition& ignition, LEDs& leds);

    // Main update — call every loop iteration.
    void update(bool hasRaw, int32_t latestRaw);

    uint8_t state;

private:
    Ignition&  _ignition;
    LEDs&      _leds;

    uint32_t   _countdownStartMs;    // millis() when countdown began
    uint32_t   _fireCaptureStartMs;  // millis() when STATE_FIRING was entered
    uint32_t   _postburnStartMs;     // millis() when STATE_POSTBURN was entered
    bool       _rawPrev;            // last raw reading (true = pressed / LOW)
    bool       _buttonPressed;      // debounced state (true = currently pressed)
    uint32_t   _debounceEndMs;      // raw must be stable until this time
    uint32_t   _lockoutEndMs;       // earliest time next press is accepted

    void _forceSafe();  // Emergency path: gate LOW, logger closed
};
