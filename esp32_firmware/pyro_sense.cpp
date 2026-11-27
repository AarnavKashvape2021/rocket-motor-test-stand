// pyro_sense.cpp — Arm key, pyro bus, battery and continuity sensing implementation.

#include "pyro_sense.h"

static constexpr uint8_t kContPins[PYRO_CHANNEL_COUNT] = {PYRO1_CONT_PIN, PYRO2_CONT_PIN};

void PyroSense::begin() {
    analogReadResolution(12);
    analogSetPinAttenuation(ARM_SENSE_PIN,  ADC_6db);
    analogSetPinAttenuation(VBAT_SENSE_PIN, ADC_6db);
    analogSetPinAttenuation(PYRO1_CONT_PIN, ADC_6db);
    analogSetPinAttenuation(PYRO2_CONT_PIN, ADC_6db);
    _sample();
    _lastSampleMs = millis();
}

uint16_t PyroSense::_readScaledMv(uint8_t pin) {
    // analogReadMilliVolts() applies the chip's eFuse ADC calibration. The divider ratio
    // turns pin millivolts back into node millivolts; clamp so a fault cannot wrap uint16.
    const float mv = (float)analogReadMilliVolts(pin) * SENSE_DIVIDER_RATIO;
    return (uint16_t)(mv > 65535.0f ? 65535.0f : mv);
}

void PyroSense::update(uint32_t nowMs) {
    if ((uint32_t)(nowMs - _lastSampleMs) < SENSE_PERIOD_MS) return;
    _lastSampleMs = nowMs;
    _sample();
}

void PyroSense::_sample() {
    const uint16_t bus = _readScaledMv(ARM_SENSE_PIN);
    _busMv.store(bus, std::memory_order_relaxed);
    _batMv.store(_readScaledMv(VBAT_SENSE_PIN), std::memory_order_relaxed);

    // Key: hysteresis band between KEY_OFF_MV and KEY_ON_MV, asymmetric debounce.
    if (bus >= KEY_ON_MV) {
        _offRun = 0;
        if (_onRun < KEY_ON_SAMPLES) _onRun++;
        if (_onRun >= KEY_ON_SAMPLES) _keyOn.store(true, std::memory_order_relaxed);
    } else if (bus < KEY_OFF_MV) {
        _onRun = 0;
        if (_offRun < KEY_OFF_SAMPLES) _offRun++;
        if (_offRun >= KEY_OFF_SAMPLES) _keyOn.store(false, std::memory_order_relaxed);
    } else {
        _onRun = 0;   // a dip into the band restarts the ON qualification
        _offRun = 0;
    }
    const bool key = _keyOn.load(std::memory_order_relaxed);

    for (uint8_t ch = 0; ch < PYRO_CHANNEL_COUNT; ch++) {
        const uint16_t mv = _readScaledMv(kContPins[ch]);
        _contMv[ch].store(mv, std::memory_order_relaxed);

        uint8_t reading = CONT_UNKNOWN;
        if (key && bus >= KEY_ON_MV) {
            const float ratio = (float)mv / (float)bus;
            if (ratio >= CONT_GOOD_RATIO)      reading = CONT_GOOD;
            else if (ratio < CONT_OPEN_RATIO)  reading = CONT_OPEN;
        }
        // Key OFF drops straight to UNKNOWN; any other change must repeat CONT_SAMPLES times.
        if (!key) {
            _contCandidate[ch] = CONT_UNKNOWN;
            _contRun[ch] = 0;
            _cont[ch].store(CONT_UNKNOWN, std::memory_order_relaxed);
            continue;
        }
        if (reading != _contCandidate[ch]) {
            _contCandidate[ch] = reading;
            _contRun[ch] = 1;
        } else if (_contRun[ch] < CONT_SAMPLES) {
            _contRun[ch]++;
        }
        if (_contRun[ch] >= CONT_SAMPLES) _cont[ch].store(reading, std::memory_order_relaxed);
    }
}

uint8_t PyroSense::goodChannelMask() const {
    uint8_t mask = 0;
    if (continuity(0) == CONT_GOOD) mask |= PYRO_CH1;
    if (continuity(1) == CONT_GOOD) mask |= PYRO_CH2;
    return mask;
}

const char* PyroSense::contName(uint8_t c) {
    switch (c) {
        case CONT_GOOD:  return "GOOD";
        case CONT_OPEN:  return "OPEN";
        case CONT_SHORT: return "SHORT";
        default:         return "UNKNOWN";
    }
}
