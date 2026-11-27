#pragma once
// state_machine.h — Standalone button-triggered ignition state machine.
//
// No wireless comms. One button press starts a 30 s countdown; a second press during
// countdown or warning cancels it.
//
//   IDLE --press--> COUNTDOWN (25 s, red 2 Hz) --> WARNING (5 s, red solid + buzzer)
//        --> FIRING (12 s full-rate capture, MOSFET pulse 2 s) --> POSTBURN (20 s) --> IDLE
//
// Runs on its own task at STATE_TASK_PRIO, above the SD task. That priority ordering
// is a safety property, not a tuning choice: it guarantees a multi-hundred-millisecond
// SD card stall can never delay the button scan or the ignition timing.
//
// This class owns no logging. It publishes g_state and the burst window to
// shared_state.h; the SD task reacts to those.

#include <Arduino.h>
#include "config.h"
#include "ignition.h"
#include "leds.h"

class StateMachine {
public:
    StateMachine(Ignition& ignition, LEDs& leds);

    // Call every STATE_TICK_MS from the state task.
    void update();

    uint8_t state() const { return _state; }

    // Emergency path: gates LOW, back to IDLE. Safe from any state.
    void forceSafe();

private:
    Ignition& _ignition;
    LEDs&     _leds;

    uint8_t   _state;
    uint32_t  _countdownStartMs;
    uint32_t  _fireCaptureStartMs;
    uint32_t  _postburnStartMs;

    // Button debounce: 50 ms stability window + 300 ms inter-press lockout.
    bool      _rawPrev;        // last raw level (true = pressed / LOW)
    bool      _buttonPressed;  // debounced state
    uint32_t  _debounceEndMs;  // raw must stay stable until this time
    uint32_t  _lockoutEndMs;   // earliest time the next press is accepted

    void _setState(uint8_t s);
    bool _pollButton(uint32_t now);
};
