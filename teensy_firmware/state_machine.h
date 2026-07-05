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

    uint32_t   _countdownStartMs;   // millis() when countdown began
    bool       _lastButtonReading;  // raw digitalRead result (for debounce edge detection)
    uint32_t   _debounceEndMs;      // suppress further state changes until this time
    bool       _buttonState;        // current debounced button level

    void _forceSafe();  // Emergency path: gate LOW, logger closed
};
