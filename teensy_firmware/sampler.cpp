#include "sampler.h"
#include "watchdog.h"
#include <math.h>

// IIR alpha = 2π·fc / (2π·fc + fs_per_channel)
// fs_per_channel ≈ 3600 SPS (7200 / 2 active channels: LC + THERM)
static constexpr float IIR_ALPHA[3] = {
    2.0f * 3.14159265f * LOADCELL_LPF_HZ / (2.0f * 3.14159265f * LOADCELL_LPF_HZ + 3600.0f),
    0.0f,  // CH_STRAIN: bypassed (broken wires)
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

    Serial.println("[ADC] taring load cell (iterative — zeroes whatever load is present)...");
    _collectZeroSamples();
    Serial.print("[ADC] LC zero offset: "); Serial.println(_offset[CH_LOADCELL]);

    _adc.setChannel(CH_LOADCELL);
    _adc.setDataRate(2);

    uint8_t mode1 = _adc.readReg(REG_MODE1);
    Serial.print("[ADC] MODE1 readback: 0x"); Serial.print(mode1, HEX);
    Serial.println(" (expect 0x0 — sinc1 filter, was previously stuck at FIR-mode default 0x80)");

    uint8_t mode2 = _adc.readReg(REG_MODE2);
    uint8_t expectMode2 = (uint8_t)((GAIN_32 << 4) | DR_7200);  // BYPASS=0, GAIN=32, DR=7200 SPS
    Serial.print("[ADC] MODE2 readback: 0x"); Serial.print(mode2, HEX);
    Serial.print(" (expect 0x"); Serial.print(expectMode2, HEX); Serial.println(")");

    Serial.println("[ADC] ready at 7200 SPS, 2 channels: LC + THERM (~3600 SPS each)");
}

void Sampler::_collectZeroSamples() {
    // Iterative LC tare: repeat until two consecutive readings agree within ±0.1%.
    // Tares whatever is on the load cell — no need to remove mass first.
    // CH_STRAIN skipped (wires broken).
    const float   STABLE_PERCENT = 0.1f;  // convergence threshold: ±0.1%
    const uint8_t MAX_ITER       = 10;

    _adc.stopContinuous();
    delay(100);
    _adc.setChannel(CH_LOADCELL);
    _adc.setDataRate(0);  // 400 SPS — slower, more stable for zero calibration
    delay(100);
    _adc.startContinuous();
    delay(2000);  // Full settle time per ADS1262 datasheet + channel switch transient

    // Chop mode (MODE0=0x02) roughly halves the effective DRDY rate, so the true
    // period at 400 SPS is longer than the naive ~5 ms estimate — 20 ms margin still
    // left ~33% of reads timing out empirically. Boot-time taring isn't latency-critical,
    // so use a large explicit timeout here instead of the tight burst-mode default.
    const uint32_t TARE_DRDY_TIMEOUT_MS = 50;

    int32_t prev = 0;
    for (uint8_t iter = 0; iter < MAX_ITER; iter++) {
        int64_t  total = 0;
        uint16_t ok = 0, err = 0;
        for (uint16_t i = 0; i < ZERO_SAMPLE_COUNT; i++) {
            AdcSample s = _adc.readData(TARE_DRDY_TIMEOUT_MS);
            if (!s.error) { total += s.raw; ok++; }
            else err++;
        }
        int32_t z     = (ok > 0) ? (int32_t)(total / (int64_t)ok) : 0;
        int32_t delta = (z > prev) ? (z - prev) : (prev - z);

        Serial.print("[ADC] tare "); Serial.print(iter + 1);
        Serial.print("/"); Serial.print(MAX_ITER);
        Serial.print(": zero="); Serial.print(z);
        Serial.print("  delta="); Serial.print(delta);
        Serial.print("  ok="); Serial.print(ok);
        Serial.print("  err="); Serial.println(err);

        _offset[CH_LOADCELL] = z;

        if (iter > 0) {
            int32_t threshold = (int32_t)(abs(z) * STABLE_PERCENT / 100.0f);
            if (delta <= threshold) {
                Serial.print("[ADC] tare stable (");
                Serial.print(STABLE_PERCENT, 1);
                Serial.println("% convergence)");
                break;
            }
        }
        prev = z;
        delay(100);
    }

    // Pre-warm LC filters
    for (int i = 0; i < ZERO_SAMPLE_COUNT; i++) {
        _medianFilter(CH_LOADCELL, 0.0f);
        _iirFilter(CH_LOADCELL, 0.0f);
    }

    // Restore to 7200 SPS for normal operation
    _adc.setDataRate(2);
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
    }
    // else: unlocked — stays on CH_LOADCELL continuously.
    // Thermistor is polled separately via readThermistorOnce() (see sampler.h);
    // rotating it in here would switch gain (32→1) on every sample and needs
    // more settling than the 5 ms burst-mode DRDY timeout allows.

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

    if (_locked) {
        // Burst mode: median only, IIR bypassed, no clip — preserve full dynamic range
        rec.filtered  = medOut;
        rec.clip_flag = false;
        return rec;
    }

    float iirOut = _iirFilter(ch, medOut);

    bool clipped  = false;
    rec.filtered  = _clip(ch, iirOut, clipped);
    rec.clip_flag = clipped;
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
    _adc.setChannel(CH_LOADCELL);  // Resume continuous LC sampling
}

ThermistorSample Sampler::readThermistorOnce() {
    ThermistorSample result = {NAN, 0, false};
    if (_locked) return result;  // never interrupt burst capture during FIRING

    // No settle delay before reading — first read(s) below may land mid-settle
    // after the GAIN_32→GAIN_1 switch and be slightly inaccurate (accepted
    // tradeoff for speed; averaging over 5 reads dilutes a single bad sample).
    _adc.stopContinuous();
    delay(2);
    _adc.setChannel(CH_THERMISTOR);  // also switches PGA gain 32→1 for correct full-scale range
    delay(2);
    _adc.startContinuous();

    const uint16_t  N          = 5;
    const uint32_t  TIMEOUT_MS = 50;  // proven DRDY margin from taring, not an accuracy settle
    int64_t  total = 0;
    uint16_t ok    = 0;
    for (uint16_t i = 0; i < N; i++) {
        AdcSample s = _adc.readData(TIMEOUT_MS);
        if (!s.error) { total += s.raw; ok++; }
    }

    _adc.stopContinuous();
    delay(2);
    _adc.setChannel(CH_LOADCELL);  // switches PGA gain back 1→32
    delay(2);
    _adc.startContinuous();
    delay(30);  // settle before resuming continuous LC sampling — LC data integrity matters more than speed here

    if (ok == 0) return result;
    int32_t raw = (int32_t)(total / (int64_t)ok);

    float fraction = (float)raw / 2147483648.0f;
    if (fraction > 0.001f && fraction < 0.999f) {
        float r     = THERM_R_FIXED * fraction / (1.0f - fraction);
        float inv_T = (1.0f / THERM_T0_K) + (1.0f / THERM_BETA) * logf(r / THERM_R0);
        result.tempC = (1.0f / inv_T) - 273.15f;
    }
    result.raw = raw;
    result.ok  = true;
    return result;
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
