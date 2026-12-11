#pragma once
// pyro_sense.h — Arm key, pyro bus, battery and igniter continuity sensing (PCB rev A).
//
// Four ESP32 ADC1 inputs, each behind a 100k/10k divider with 100 nF (config.h):
//   ARM_SENSE   the pyro bus after the 10 A fuse and the arm key (J8). Key OFF = no bus.
//   VBAT_SENSE  the main 3S battery, which also feeds the pyro bus through the key.
//   PYx_CONT    each igniter's low side (MOSFET drain). Through an intact igniter it sits
//               at the bus voltage while the gate is off; an open igniter reads ~0 V.
//
// update() runs on the state task only (single writer). The readings are published as
// atomics so loop()'s heartbeat on the same core can print them without a lock.
//
// What the key sense means for safety: the key physically removes ignition energy, so it
// works whatever the firmware does. The firmware's job is only to refuse FIRE with the key
// OFF, and to abort the countdown (or cut a live pulse) when the key goes OFF.

#include <Arduino.h>
#include <atomic>
#include "config.h"

class PyroSense {
public:
    // Set the attenuation on the four pins and take one reading, so the first values the
    // heartbeat prints are real. The key starts OFF and must be seen ON for
    // KEY_ON_SAMPLES consecutive reads before keyOn() is true.
    void begin();

    // Call every state-task tick. Reads all four pins every SENSE_PERIOD_MS.
    void update(uint32_t nowMs);

    bool     keyOn()      const { return _keyOn.load(std::memory_order_relaxed); }
    uint16_t busMv()      const { return _busMv.load(std::memory_order_relaxed); }
    uint16_t batteryMv()  const { return _batMv.load(std::memory_order_relaxed); }

    // CONT_GOOD / CONT_OPEN / CONT_UNKNOWN for channel index 0 (J9) or 1 (J10).
    // UNKNOWN whenever the key is OFF: with no bus there is nothing to measure.
    uint8_t  continuity(uint8_t ch) const {
        return ch < PYRO_CHANNEL_COUNT ? _cont[ch].load(std::memory_order_relaxed) : CONT_UNKNOWN;
    }
    // The igniter's low side, scaled to bus volts (mV).
    uint16_t contMv(uint8_t ch) const {
        return ch < PYRO_CHANNEL_COUNT ? _contMv[ch].load(std::memory_order_relaxed) : 0;
    }

    // PYRO_CH1 | PYRO_CH2 bits of the channels that currently read CONT_GOOD.
    uint8_t  goodChannelMask() const;

    static const char* contName(uint8_t c);

private:
    uint32_t _lastSampleMs = 0;
    uint8_t  _onRun  = 0;   // consecutive reads above KEY_ON_MV
    uint8_t  _offRun = 0;   // consecutive reads below KEY_OFF_MV

    uint8_t  _contCandidate[PYRO_CHANNEL_COUNT] = {CONT_UNKNOWN, CONT_UNKNOWN};
    uint8_t  _contRun[PYRO_CHANNEL_COUNT]       = {0, 0};

    std::atomic<bool>     _keyOn{false};
    std::atomic<uint16_t> _busMv{0};
    std::atomic<uint16_t> _batMv{0};
    std::atomic<uint8_t>  _cont[PYRO_CHANNEL_COUNT]   = {{CONT_UNKNOWN}, {CONT_UNKNOWN}};
    std::atomic<uint16_t> _contMv[PYRO_CHANNEL_COUNT] = {{0}, {0}};

    void _sample();
    static uint16_t _readScaledMv(uint8_t pin);
};
