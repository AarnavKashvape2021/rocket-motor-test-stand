#include "sampler.h"
#include "watchdog.h"
#include <math.h>

// IIR alpha = 2π·fc / (2π·fc + fs_per_channel)
// fs_per_channel ≈ 3600 SPS (7200 / 2 channels)
static constexpr float IIR_ALPHA[2] = {
    2.0f * 3.14159265f * LOADCELL_LPF_HZ / (2.0f * 3.14159265f * LOADCELL_LPF_HZ + 3600.0f),
    2.0f * 3.14159265f * STRAIN_LPF_HZ   / (2.0f * 3.14159265f * STRAIN_LPF_HZ   + 3600.0f),
};

Sampler::Sampler(ADS1262& adc) : _adc(adc) {
    for (int ch = 0; ch < 2; ch++) {
        _offset[ch]    = 0;
        _iirState[ch]  = 0.0f;
        _medianIdx[ch] = 0;
        for (int i = 0; i < MEDIAN_WINDOW; i++) _medianBuf[ch][i] = 0.0f;
    }
}

void Sampler::begin() {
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
    Serial.println("[ADC] ready at 7200 SPS");
}

void Sampler::_collectZeroSamples() {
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

    // Switch MUX immediately for maximum settling time
    _adc.setChannel(ch == CH_LOADCELL ? CH_STRAIN : CH_LOADCELL);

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

    float corrected = (float)(s.raw - _offset[ch]);
    float medOut    = _medianFilter(ch, corrected);
    float iirOut    = _iirFilter(ch, medOut);

    if (ch == CH_STRAIN) {
        // Convert filtered ADC counts → chamber pressure in Pa (full Wheatstone bridge)
        rec.filtered  = iirOut * STRAIN_COUNTS_TO_PA;
        rec.clip_flag = false;
    } else {
        bool clipped  = false;
        rec.filtered  = _clip(ch, iirOut, clipped);
        rec.clip_flag = clipped;
    }
    return rec;
}

float Sampler::_medianFilter(uint8_t ch, float value) {
    _medianBuf[ch][_medianIdx[ch]] = value;
    _medianIdx[ch] = (_medianIdx[ch] + 1) % MEDIAN_WINDOW;
    // Selection sort the window (MEDIAN_WINDOW=5 — cheap enough)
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
