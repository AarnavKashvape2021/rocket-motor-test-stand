// sd_logger.cpp — SD card logging implementation.

#include "sd_logger.h"
#include "shared_state.h"
#include <SPI.h>
#include <SD.h>

// Dedicated SPI bus for the card (HSPI / SPI2). Keeping it off the ADS1262's VSPI
// means a multi-hundred-millisecond card stall can never delay an ADC read.
static SPIClass s_sdSpi(HSPI);

SDLogger::SDLogger()
    : _ready(false), _burst(false), _sessionId(0),
      _cal{0, DEFAULT_N_PER_COUNT},
      _decimCounter(0), _burstSamples(0), _burstFrames(0), _burstFirstUs(0), _burstFireUs(0),
      _writeErrors(0), _bytesWritten(0), _maxWriteUs(0), _csvLen(0)
{
}

bool SDLogger::begin(uint32_t sessionId, const Calibration& cal) {
    _sessionId = sessionId;
    _cal       = cal;

    // Bring the bus up on our pins FIRST. SD.begin() calls spi.begin() with no
    // arguments, and SPIClass::begin() returns early when the bus is already
    // initialised — so pre-initialising here is what makes the custom pin map stick.
    s_sdSpi.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);

    if (!SD.begin(SD_CS_PIN, s_sdSpi, SD_SPI_FREQ_HZ)) {
        Serial.println("[SD] mount failed — no card, bad wiring, or unsupported format");
        return false;
    }

    if (SD.cardType() == CARD_NONE) {
        Serial.println("[SD] no card detected");
        return false;
    }

    char path[32];
    snprintf(path, sizeof(path), "/ARROW_%04lu.csv", (unsigned long)_sessionId);
    _csv = SD.open(path, FILE_WRITE);
    if (!_csv) {
        Serial.print("[SD] could not create "); Serial.println(path);
        return false;
    }

    _csv.print("t_us,raw_counts,force_n,event\n");
    _csv.flush();
    _ready = true;

    Serial.print("[SD] logging to "); Serial.println(path);
    Serial.print("[SD] card size: ");
    Serial.print((unsigned long)(SD.cardSize() / (1024ULL * 1024ULL)));
    Serial.println(" MB");
    return true;
}

void SDLogger::_csvAppend(const char* text, size_t len) {
    if (_csvLen + len > CSV_BUF_BYTES) {
        flushCsv();
    }
    if (len > CSV_BUF_BYTES) return;  // pathological row, drop it rather than overflow
    memcpy(_csvBuf + _csvLen, text, len);
    _csvLen += len;
}

void SDLogger::flushCsv() {
    if (!_ready || _csvLen == 0) return;

    const uint32_t t0 = micros();
    const size_t written = _csv.write((const uint8_t*)_csvBuf, _csvLen);
    const uint32_t dt = micros() - t0;
    if (dt > _maxWriteUs) _maxWriteUs = dt;

    if (written != _csvLen) _writeErrors++;
    _bytesWritten += written;
    _csvLen = 0;
    _csv.flush();
}

void SDLogger::consumeFrame(const BurstFrame& f, uint16_t decimate) {
    if (!_ready) return;

    if (_burst) {
        // Full-rate path: the frame is already in its on-disk form, so this is a
        // straight 4096-byte sector-aligned write with no per-sample work at all.
        if (_burstFrames == 0) _burstFirstUs = f.t_us;

        const uint32_t t0 = micros();
        const size_t written = _bin.write((const uint8_t*)&f, BURST_FRAME_BYTES);
        const uint32_t dt = micros() - t0;
        if (dt > _maxWriteUs) _maxWriteUs = dt;

        if (written != BURST_FRAME_BYTES) _writeErrors++;
        _bytesWritten += written;
        _burstFrames++;
        _burstSamples += f.count;
        return;
    }

    // Decimated path. _decimCounter deliberately persists across frame boundaries:
    // SAMPLES_PER_FRAME (1020) is not a multiple of either decimation factor, so
    // resetting per frame would bunch the kept samples against the frame edges.
    if (decimate == 0) decimate = 1;
    const float usPerSample = 1000000.0f / (float)ADS_DATA_RATE_SPS;

    for (uint16_t i = 0; i < f.count; i++) {
        if (++_decimCounter < decimate) continue;
        _decimCounter = 0;

        const int32_t raw   = f.samples[i];
        const float   force = applyCalibration(raw, _cal);
        // Sample timestamps are reconstructed from the frame stamp plus the index —
        // see burst_format.h for why they are not stored per sample.
        const uint32_t t_us = f.t_us + (uint32_t)((float)i * usPerSample);

        char row[CSV_ROW_MAX];
        const int n = snprintf(row, sizeof(row), "%lu,%ld,%.4f,\n",
                               (unsigned long)t_us, (long)raw, force);
        if (n > 0) _csvAppend(row, (size_t)n);
    }
}

void SDLogger::logEvent(const char* label, uint32_t t_us) {
    if (!_ready) return;
    char row[CSV_ROW_MAX];
    const int n = snprintf(row, sizeof(row), "%lu,,,%s\n", (unsigned long)t_us, label);
    if (n > 0) _csvAppend(row, (size_t)n);
    flushCsv();
}

void SDLogger::beginBurst(uint32_t fireStartUs) {
    if (!_ready || _burst) return;

    // Commit everything pending before switching modes, so the CSV is consistent up
    // to the ignition event even if the burst write path later fails.
    flushCsv();

    char path[32];
    snprintf(path, sizeof(path), "/BURST_%04lu.bin", (unsigned long)_sessionId);
    _bin = SD.open(path, FILE_WRITE);
    if (!_bin) {
        Serial.print("[SD] could not create "); Serial.println(path);
        _writeErrors++;
        return;  // stay in CSV mode — degraded, but still capturing something
    }

    _burstSamples = 0;
    _burstFrames  = 0;
    _burstFirstUs = 0;
    _burstFireUs  = fireStartUs;
    _burst        = true;
    Serial.print("[SD] burst capture -> "); Serial.println(path);
}

void SDLogger::endBurst() {
    if (!_burst) return;
    _burst = false;

    if (_bin) {
        _bin.flush();
        _bin.close();
    }
    _writeSidecar();
}

void SDLogger::_writeSidecar() {
    char path[32];
    snprintf(path, sizeof(path), "/BURST_%04lu.json", (unsigned long)_sessionId);
    File j = SD.open(path, FILE_WRITE);
    if (!j) { _writeErrors++; return; }

    // Everything the decoder needs to turn raw counts into a timestamped thrust curve.
    char buf[768];
    const int n = snprintf(
        buf, sizeof(buf),
        "{\n"
        "  \"session\": %lu,\n"
        "  \"sample_rate_sps\": %lu,\n"
        "  \"pga_gain\": %u,\n"
        "  \"ads_interface\": %u,\n"   // marks captures made after the framing fix
        "  \"ads_inpmux\": %u,\n"      // 35 = 0x23 AIN2/AIN3 (PCB rev A); 1 = AIN0/AIN1 (harness)
        "  \"ads_refmux\": %u,\n"      // 9 = 0x09 AIN0/AIN1 external (PCB rev A); 36 = 0x24 AVDD/AVSS
        "  \"vref_v\": %.4f,\n"
        "  \"samples_per_frame\": %u,\n"
        "  \"frame_bytes\": %u,\n"
        "  \"tare_offset_counts\": %ld,\n"
        "  \"scale_n_per_count\": %.10g,\n"
        "  \"frames_written\": %lu,\n"
        "  \"samples_written\": %lu,\n"
        "  \"first_frame_t_us\": %lu,\n"
        "  \"fire_start_t_us\": %lu,\n"   // gate-on, same micros() clock as the frames
        "  \"gate_pulse_ms\": %u,\n"
        "  \"fire_channels\": %u,\n"   // bit 0 = J9, bit 1 = J10
        "  \"pulse_cut_t_us\": %lu,\n" // 0 = the pulse ran its full length
        "  \"write_errors\": %lu\n"
        "}\n",
        (unsigned long)_sessionId,
        (unsigned long)ADS_DATA_RATE_SPS,
        (unsigned)ADS_PGA_GAIN,
        (unsigned)INTERFACE_STATUS_ONLY,
        (unsigned)((LOADCELL_MUXP << 4) | LOADCELL_MUXN),
        (unsigned)LOADCELL_REFMUX,
        ADS_VREF_V,
        (unsigned)SAMPLES_PER_FRAME,
        (unsigned)BURST_FRAME_BYTES,
        (long)_cal.offset,
        _cal.scale,
        (unsigned long)_burstFrames,
        (unsigned long)_burstSamples,
        (unsigned long)_burstFirstUs,
        (unsigned long)_burstFireUs,
        (unsigned)DEFAULT_FIRE_PULSE_MS,
        (unsigned)g_fireChannels.load(std::memory_order_relaxed),
        (unsigned long)g_pulseCutUs.load(std::memory_order_acquire),
        (unsigned long)_writeErrors);

    if (n > 0) j.write((const uint8_t*)buf, (size_t)n);
    j.flush();
    j.close();
    Serial.print("[SD] burst metadata -> "); Serial.println(path);
}

void SDLogger::close() {
    if (_burst) endBurst();
    flushCsv();
    if (_csv) _csv.close();
    _ready = false;
}
