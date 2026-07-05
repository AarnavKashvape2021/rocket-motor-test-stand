#pragma once
// state_machine.h — Top-level state machine for ARROW test stand.
// Runs on Core 0. Processes BT commands, drives all subsystems, enforces safety rules.
// Mirrors state_machine.py exactly in state transitions and command handling.

#include <Arduino.h>
#include "config.h"
#include "comms.h"
#include "ignition.h"
#include "leds.h"
#include "calibration.h"

class StateMachine {
public:
    StateMachine(BTComms& bt, Ignition& ignition, LEDs& leds);

    // Main update — call every Core 0 loop iteration.
    // latestRaw: most recent raw ADC count from the ring buffer (used for tare peek);
    //            pass 0 and hasRaw=false when the queue was empty this iteration.
    void update(bool hasRaw, int32_t latestRaw);

    // Current state byte (STATE_IDLE / STATE_ARMED / STATE_FIRING / STATE_COOLDOWN / STATE_FAULT)
    uint8_t state;

    // Send a PKT_STATUS heartbeat immediately (exposed so main loop can call at interval)
    void sendStatus();

private:
    BTComms&     _bt;
    Ignition&    _ignition;
    LEDs&        _leds;

    uint8_t      _continuity;
    uint16_t     _batteryMv;

    Calibration  _cal;

    uint32_t     _armTime;       // millis() when armed
    uint16_t     _armWindowS;    // auto-disarm timeout
    uint16_t     _firePulseMs;   // fire duration

    uint32_t     _lastBtActivity; // millis() of last confirmed BT activity

    uint8_t _handleCommand(const InPacket& pkt);
    void _forceSafe();
};
