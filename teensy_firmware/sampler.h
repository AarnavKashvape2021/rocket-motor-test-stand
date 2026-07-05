#pragma once
// sampler.h — Three-channel ADS1262 orchestration + filter pipeline.
// Channels: CH_LOADCELL (0), CH_STRAIN (1), CH_THERMISTOR (2).
// tick() is called from loop() when drdy_ready is set.

#include <Arduino.h>
#include "config.h"
#include "ads1262.h"

struct SampleRecord {
    uint8_t  channel;
    uint32_t timestamp_us;
    int32_t  raw;
    float    filtered;
    uint8_t  status;
    bool     clip_flag;
    bool     pga_clip;
};

class Sampler {
public:
    explicit Sampler(ADS1262& adc);

    // Boot sequence: verifyId, sfocal, zero-sample collection, filter pre-warm.
    // Call from setup() before startContinuous().
    void begin();

    // Process one sample for the current channel, switch MUX to next channel.
    // Call when drdy_ready flag is set. Returns populated SampleRecord.
    SampleRecord tick();

    // Lock to a single channel (e.g. CH_LOADCELL) for maximum sample rate.
    // While locked: MUX does not advance, IIR is bypassed (full bandwidth).
    // Use during STATE_FIRING for burst data capture at 7200 SPS load-cell-only.
    void lockChannel(uint8_t ch);

    // Resume 3-channel rotation (LOADCELL → STRAIN → THERMISTOR).
    void unlockChannel();

    bool isLocked() const { return _locked; }

private:
    ADS1262& _adc;
    int32_t  _offset[3];
    float    _iirState[3];
    float    _medianBuf[3][MEDIAN_WINDOW];
    uint8_t  _medianIdx[3];
    bool     _locked;
    uint8_t  _lockedCh;

    void  _collectZeroSamples();
    float _medianFilter(uint8_t ch, float value);
    float _iirFilter(uint8_t ch, float value);
    float _clip(uint8_t ch, float value, bool& clipped);
};
