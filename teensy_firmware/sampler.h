#pragma once
// sampler.h — ADS1262 orchestration + filter pipeline.
// Continuous channel: CH_LOADCELL (0), sampled every tick() at full rate.
// CH_STRAIN (1) is bypassed (broken wires). CH_THERMISTOR (2) is polled
// explicitly and slowly via readThermistorOnce() — see config.h note on
// THERMISTOR_POLL_INTERVAL_MS for why it isn't rotated in with LOADCELL.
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

struct ThermistorSample {
    float   tempC;  // NaN if not ok
    int32_t raw;    // averaged raw counts
    bool    ok;     // false if all reads timed out, or a burst was in progress
};

class Sampler {
public:
    explicit Sampler(ADS1262& adc);

    // Boot sequence: verifyId, sfocal, zero-sample collection, filter pre-warm.
    // Call from setup() before startContinuous().
    void begin();

    // Process one sample. Stays on CH_LOADCELL continuously when unlocked
    // (see readThermistorOnce() for the thermistor path). Call when drdy_ready
    // flag is set. Returns populated SampleRecord.
    SampleRecord tick();

    // Lock to a single channel at 7200 SPS (IIR bypassed). Used for STATE_FIRING
    // burst capture: lockChannel(CH_LOADCELL).
    void lockChannel(uint8_t ch);

    // Lock to two channels alternating at 3600 SPS each (IIR bypassed).
    void lockTwoChannels(uint8_t ch1, uint8_t ch2);

    // Resume continuous CH_LOADCELL sampling.
    void unlockChannel();

    bool isLocked() const { return _locked; }

    // Blocking, one-shot thermistor read: stops the ADC, switches to
    // CH_THERMISTOR (also changes PGA gain 32→1), averages 5 samples with a
    // generous DRDY timeout, switches back to CH_LOADCELL, settles briefly,
    // and resumes. No settle delay before reading — trades a little accuracy
    // (first sample(s) may land mid-settle) for speed; takes ~10-15 ms typical.
    // Do NOT call during STATE_FIRING — returns ok=false if locked.
    // Call at THERMISTOR_POLL_INTERVAL_MS cadence (measured from completion) from loop().
    ThermistorSample readThermistorOnce();

private:
    ADS1262& _adc;
    int32_t  _offset[3];
    float    _iirState[3];
    float    _medianBuf[3][MEDIAN_WINDOW];
    uint8_t  _medianIdx[3];
    bool     _locked;
    uint8_t  _lockedChannels[2];  // [0]=primary, [1]=secondary (for 2-ch lock)
    uint8_t  _numLockedChannels;  // 1 or 2
    uint8_t  _lockedCh;           // kept for isLocked() compat

    void  _collectZeroSamples();
    float _medianFilter(uint8_t ch, float value);
    float _iirFilter(uint8_t ch, float value);
    float _clip(uint8_t ch, float value, bool& clipped);
};
