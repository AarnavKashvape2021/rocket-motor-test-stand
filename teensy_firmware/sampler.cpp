#include "sampler.h"
#include "watchdog.h"
#include <math.h>

// IIR alpha = 2π·fc / (2π·fc + fs_per_channel)
// fs_per_channel ≈ 2400 SPS (7200 / 3 channels)
static constexpr float IIR_ALPHA[3] = {
    2.0f * 3.14159265f * LOADCELL_LPF_HZ / (2.0f * 3.14159265f * LOADCELL_LPF_HZ + 2400.0f),
    2.0f * 3.14159265f * STRAIN_LPF_HZ   / (2.0f * 3.14159265f * STRAIN_LPF_HZ   + 2400.0f),
    0.0f,  // CH_THERMISTOR: no IIR — temperature computed directly in tick()
};

Sampler::Sampler(ADS1262& adc)
    : _adc(adc), _locked(false),
      _lockedChannels{CH_LOADCELL, CH_STRAIN}, _numLockedChannels(1),
      _lockedCh(CH_LOADCELL)
{
    for (int ch = 0; ch < 3; ch++) {
        _offset[ch]    = 0;
        _iirState[ch]  = 0.0f;
        _medianIdx[ch] = 0;
        for (int i = 0; i < MEDIAN_WINDOW; i++) _medianBuf[ch][i] = 0.0f;
    }
}

void Sampler::begin() {
    _adc.begin();  // init SPI bus, pin directions, hardware reset, register config

    Serial.print("[ADC] verifyId... ");
    if (!_adc.verifyId()) {
        Serial.println("FAIL — red blink (check SPI wiring)");
        pinMode(LED_RED_PIN, OUTPUT);
        while (true) {
            digitalWrite(LED_RED_PIN, HIGH); delay(100);
            digitalWrite(LED_RED_PIN, LOW);  delay(100);
            feedWatchdog();
        }
    }
    Serial.println("OK");

    Serial.print("[ADC] SFOCAL... ");
    _adc.sfocal();
    Serial.println("done");

    Serial.println("[ADC] startContinuous");
    _adc.startContinuous();

    Serial.println("[ADC] collecting zero samples (ch0 + ch1)...");
    _collectZeroSamples();
    Serial.print("[ADC] offsets: ch0="); Serial.print(_offset[0]);
    Serial.print("  ch1="); Serial.println(_offset[1]);

    _adc.setChannel(CH_LOADCELL);
    _adc.setDataRate(2);
    Serial.println("[ADC] ready at 7200 SPS, 3 channels (~2400 SPS each)");
}

void Sampler::_collectZeroSamples() {
    // Only zero-calibrate force/pressure channels; thermistor is ratiometric
    for (uint8_t ch = 0; ch < 2; ch++) {
        _adc.setChannel(ch);
        _adc.setDataRate(0);  // 400 SPS
        delay(500);
        int64_t total = 0; int count = 0;
        for (int i = 0; i < ZERO_SAMPLE_COUNT; i++) {
            AdcSample s = _adc.readData();
            if (!s.error) { total += s.raw; count++; }
        }
        _offset[ch] = (count > 0) ? (int32_t)(total / count) : 0;
        // Pre-warm filters
        for (int i = 0; i < ZERO_SAMPLE_COUNT; i++) {
            _medianFilter(ch, 0.0f);
            _iirFilter(ch, 0.0f);
        }
    }
}

SampleRecord Sampler::tick() {
    AdcSample s = _adc.readData();
    uint8_t ch  = _adc.currentChannel();

    if (_locked) {
        if (_numLockedChannels == 2) {
            // Alternate MUX between the two locked channels (3600 SPS each)
            uint8_t other = (ch == _lockedChannels[0]) ? _lockedChannels[1] : _lockedChannels[0];
            _adc.setChannel(other);
        }
        // else: single-channel lock — MUX stays put
    } else {
        // Advance MUX: LOADCELL → STRAIN → THERMISTOR → LOADCELL
        if      (ch == CH_LOADCELL)   _adc.setChannel(CH_STRAIN);
        else if (ch == CH_STRAIN)     _adc.setChannel(CH_THERMISTOR);
        else                          _adc.setChannel(CH_LOADCELL);
    }

    SampleRecord rec;
    rec.channel      = ch;
    rec.timestamp_us = micros();
    rec.raw          = s.raw;
    rec.status       = s.status;
    rec.pga_clip     = (s.status & 0x30) != 0;

    if (s.error) {
        rec.filtered  = 0.0f;
        rec.clip_flag = false;
        return rec;
    }

    // CH_THERMISTOR: ratiometric counts → °C via Beta equation; no offset or filter
    if (!_locked && ch == CH_THERMISTOR) {
        float fraction = (float)s.raw / 2147483648.0f;
        if (fraction > 0.001f && fraction < 0.999f) {
            float r     = THERM_R_FIXED * fraction / (1.0f - fraction);
            float inv_T = (1.0f / THERM_T0_K) + (1.0f / THERM_BETA) * logf(r / THERM_R0);
            rec.filtered = (1.0f / inv_T) - 273.15f;
        } else {
            rec.filtered = NAN;
        }
        rec.clip_flag = false;
        return rec;
    }

    float corrected = (float)(s.raw - _offset[ch]);
    float medOut    = _medianFilter(ch, corrected);

    if (_locked) {
        // Burst mode: median only, IIR bypassed, no clip — preserve full dynamic range
        rec.filtered  = medOut;
        rec.clip_flag = false;
        return rec;
    }

    float iirOut = _iirFilter(ch, medOut);

    if (ch == CH_STRAIN) {
        rec.filtered  = iirOut * STRAIN_COUNTS_TO_PA;
        rec.clip_flag = false;
    } else {
        bool clipped  = false;
        rec.filtered  = _clip(ch, iirOut, clipped);
        rec.clip_flag = clipped;
    }
    return rec;
}

void Sampler::lockChannel(uint8_t ch) {
    _lockedChannels[0]  = ch;
    _numLockedChannels  = 1;
    _lockedCh           = ch;
    _adc.setChannel(ch);
    _locked = true;
}

void Sampler::lockTwoChannels(uint8_t ch1, uint8_t ch2) {
    _lockedChannels[0]  = ch1;
    _lockedChannels[1]  = ch2;
    _numLockedChannels  = 2;
    _lockedCh           = ch1;
    _adc.setChannel(ch1);
    _locked = true;
}

void Sampler::unlockChannel() {
    _locked = false;
    _adc.setChannel(CH_LOADCELL);  // Resume rotation from load cell
}

float Sampler::_medianFilter(uint8_t ch, float value) {
    _medianBuf[ch][_medianIdx[ch]] = value;
    _medianIdx[ch] = (_medianIdx[ch] + 1) % MEDIAN_WINDOW;
    float tmp[MEDIAN_WINDOW];
    memcpy(tmp, _medianBuf[ch], sizeof(tmp));
    for (int i = 0; i < MEDIAN_WINDOW - 1; i++)
        for (int j = i + 1; j < MEDIAN_WINDOW; j++)
            if (tmp[j] < tmp[i]) { float t = tmp[i]; tmp[i] = tmp[j]; tmp[j] = t; }
    return tmp[MEDIAN_WINDOW / 2];
}

float Sampler::_iirFilter(uint8_t ch, float value) {
    _iirState[ch] = IIR_ALPHA[ch] * value + (1.0f - IIR_ALPHA[ch]) * _iirState[ch];
    return _iirState[ch];
}

float Sampler::_clip(uint8_t ch, float value, bool& clipped) {
    float lo = (float)(ch == CH_LOADCELL ? LOADCELL_CLIP_MIN : STRAIN_CLIP_MIN);
    float hi = (float)(ch == CH_LOADCELL ? LOADCELL_CLIP_MAX : STRAIN_CLIP_MAX);
    float c  = (value < lo) ? lo : (value > hi) ? hi : value;
    clipped  = (c != value);
    return c;
}
