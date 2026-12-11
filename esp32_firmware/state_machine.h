#pragma once
// state_machine.h — Standalone ignition state machine, started over USB serial.
//
// PCB rev A has no push-button. Until the protocol-v3 remote link exists, the operator
// types commands in a serial monitor at 115200 (line ending: Newline or Both NL & CR):
//
//   FIRE    IDLE only. Starts the 30 s countdown if ALL of these hold, else says why not:
//             - the arm key (J8) is ON, i.e. the pyro bus is live (debounced)
//             - the pyro bus is at least PYRO_MIN_MV (9.0 V)
//             - at least one igniter shows continuity. The channels with continuity
//               at this moment are latched and are the ones fired at T-0.
//   STATUS  Key, bus and battery voltage, and continuity per channel.
//   ABORT   Accepted anywhere, but see the next rule.
//   HELP
//
//   During COUNTDOWN, WARNING and FIRING, ANY input byte aborts. An empty Enter works.
//   (The second half of a CR+LF pair that ended the FIRE line does not count.)
//
//   IDLE --FIRE--> COUNTDOWN (25 s, red 2 Hz) --> WARNING (5 s, red solid + buzzer)
//        --> FIRING (12 s full-rate capture, MOSFET pulse 2 s) --> POSTBURN (20 s) --> IDLE
//
//   COUNTDOWN / WARNING abort to IDLE (forceSafe) on: any serial input, arm key OFF, or
//   loss of continuity on a latched channel.
//   FIRING: any serial input or arm key OFF while the pulse is live cuts the gates at once.
//   The capture window keeps running, so the burn is still recorded.
//
// Pulling the USB cable does NOT abort: a UART cannot tell that the host went away.
// The arm key is the abort that always works, because it removes the ignition energy.
//
// Runs on its own task at STATE_TASK_PRIO, above the SD task. That priority ordering
// is a safety property, not a tuning choice: it guarantees a multi-hundred-millisecond
// SD card stall can never delay the abort checks or the ignition timing.
//
// This class owns no logging. It publishes g_state and the burst window to
// shared_state.h; the SD task reacts to those.

#include <Arduino.h>
#include "config.h"
#include "ignition.h"
#include "leds.h"
#include "pyro_sense.h"

class StateMachine {
public:
    StateMachine(Ignition& ignition, LEDs& leds, PyroSense& sense);

    // Call every STATE_TICK_MS from the state task.
    void update();

    uint8_t state() const { return _state; }

    // Emergency path: gates LOW, back to IDLE. Safe from any state.
    void forceSafe();

    // One line: key, bus, battery, continuity per channel.
    void printSenseStatus() const;

private:
    Ignition&  _ignition;
    LEDs&      _leds;
    PyroSense& _sense;

    uint8_t   _state;
    uint8_t   _fireMask;          // channels latched when FIRE was accepted
    uint32_t  _countdownStartMs;
    uint32_t  _fireCaptureStartMs;
    uint32_t  _postburnStartMs;
    bool      _cutNoticePrinted;  // FIRING: "pulse already over" said once

    // Serial line assembly.
    char      _line[SERIAL_CMD_MAX_LEN + 1];
    uint8_t   _lineLen;
    bool      _lineOverflow;
    char      _prevTerm;          // terminator that ended the last line, until a non-terminator
    bool      _discardToEol;      // drop the rest of a line whose first byte was an abort
    uint32_t  _lastByteMs;

    void _setState(uint8_t s);
    // Drains Serial. Complete lines are executed in IDLE/POSTBURN. Returns true if any
    // byte arrived while a countdown or pulse was in progress (= abort).
    bool _pollSerial(uint32_t now);
    void _handleLine(uint32_t now);
    void _tryStartCountdown(uint32_t now);
    void _abortCountdown(const char* reason);
    void _cutPulse(const char* reason);
    static void _printHelp();
};
