// sd_logger.cpp — SD card logging implementation.

#include "sd_logger.h"
#include "shared_state.h"
#include "src/protocol/crc32.h"
#include "src/protocol/fields.h"
#include <SPI.h>
#include <SD.h>

// Dedicated SPI bus for the card (HSPI / SPI2). Keeping it off the ADS1262's VSPI
// means a multi-hundred-millisecond card stall can never delay an ADC read.
static SPIClass s_sdSpi(HSPI);

SDLogger::SDLogger()
    : _ready(false), _burst(false), _sessionId(0),
      _cal{0, DEFAULT_N_PER_COUNT},
      _decimCounter(0), _burstSamples(0), _burstFrames(0), _burstFirstUs(0), _burstFireUs(0),
      _writeErrors(0), _burstNumber(0), _nextBurst(1), _binCrc(0), _binBytes(0),
      _bytesWritten(0), _maxWriteUs(0), _csvLen(0)
{
}

bool SDLogger::mount() {
    if (_mounted) return true;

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
    _mounted = true;
    return true;
}

bool SDLogger::begin(uint32_t sessionId, const Calibration& cal) {
    _sessionId = sessionId;
    _cal       = cal;

    if (!mount()) return false;

    char path[32];
    snprintf(path, sizeof(path), "/ARROW_%04lu.csv", (unsigned long)_sessionId);
    _csv = SD.open(path, FILE_WRITE);
    if (!_csv) {
        Serial.print("[SD] could not create "); Serial.println(path);
        return false;
    }

    _nextBurst = _scanNextBurst();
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
        _binCrc = arrow::v3::crc32((const uint8_t*)&f, written, _binCrc);
        _binBytes += written;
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

    _burstNumber = _nextBurst++;
    char path[32];
    snprintf(path, sizeof(path), "/BURST_%04u.bin", (unsigned)_burstNumber);
    _bin = SD.open(path, FILE_WRITE);
    if (!_bin) {
        Serial.print("[SD] could not create "); Serial.println(path);
        _writeErrors++;
        return;  // stay in CSV mode — degraded, but still capturing something
    }

    _burstSamples = 0;
    _burstFrames  = 0;
    _burstFirstUs = 0;
    _binCrc       = 0;
    _binBytes     = 0;
    _burstFireUs  = fireStartUs;
    _burst        = true;
    Serial.print("[SD] burst capture -> "); Serial.println(path);
}

BurstInfo SDLogger::endBurst(uint32_t captureStartUs, uint32_t unixAtBoot) {
    BurstInfo info{};
    if (!_burst) return info;
    _burst = false;

    if (_bin) {
        _bin.flush();
        _bin.close();
    }
    info.number = _burstNumber;
    info.binSize = _binBytes;
    info.binCrc = _binCrc;
    _writeSidecar(info, captureStartUs, unixAtBoot);
    return info;
}

uint16_t SDLogger::_scanNextBurst() {
    // One past the highest BURST_nnnn.bin on the card, so a new burn never overwrites.
    uint16_t highest = 0;
    File root = SD.open("/");
    if (!root) return 1;
    for (File f = root.openNextFile(); f; f = root.openNextFile()) {
        uint8_t kind = 0;
        uint16_t number = 0;
        const char* name = f.name();
        if (name[0] == '/') name++;
        if (arrow::v3::parseFileName(name, kind, number) && kind == arrow::v3::FileKind::BURST_BIN &&
            number > highest) {
            highest = number;
        }
        f.close();
    }
    root.close();
    return highest < 0xFFFF ? (uint16_t)(highest + 1) : 0xFFFF;
}

void SDLogger::_writeSidecar(BurstInfo& info, uint32_t captureStartUs, uint32_t unixAtBoot) {
    char path[32];
    snprintf(path, sizeof(path), "/BURST_%04u.json", (unsigned)_burstNumber);
    File j = SD.open(path, FILE_WRITE);
    if (!j) { _writeErrors++; return; }

    // Everything the decoder needs to turn raw counts into a timestamped thrust curve.
    char buf[1024];
    const int n = snprintf(
        buf, sizeof(buf),
        "{\n"
        "  \"session\": %lu,\n"
        "  \"burst\": %u,\n"
        "  \"capture_start_t_us\": %lu,\n"   // pre-trigger start, micros()
        "  \"bin_crc32\": %lu,\n"            // CRC-32 of the .bin (FILE_INFO)
        "  \"unix_time_s\": %lu,\n"
        "  \"sample_rate_sps\": %lu,\n"
        "  \"pga_gain\": %u,\n"
        "  \"ads_interface\": %u,\n"   // marks captures made after the framing fix
        "  \"ads_inpmux\": %u,\n"      // 0x23 AIN2+/AIN3-, 0x32 inverted (PCB rev A); 0x01 harness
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
        (unsigned)_burstNumber,
        (unsigned long)captureStartUs,
        (unsigned long)_binCrc,
        (unsigned long)(unixAtBoot ? unixAtBoot + millis() / 1000UL : 0UL),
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

    if (n > 0 && n < (int)sizeof(buf)) {
        j.write((const uint8_t*)buf, (size_t)n);
        info.jsonSize = (uint32_t)n;
        info.jsonCrc = arrow::v3::crc32((const uint8_t*)buf, (size_t)n);
        info.ok = true;
    }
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
