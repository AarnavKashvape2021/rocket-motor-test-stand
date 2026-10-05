#include "sd_logger.h"
#include "flash_store.h"

// DMAMEM places the buffer in OCRAM (separate 512 KB bank) on Teensy 4.x.
// Falls back to DTCM if Teensyduino hasn't defined it (e.g. wrong board selected).
#ifndef DMAMEM
#define DMAMEM
#endif

DMAMEM static BurstRecord s_burstBuf[BURST_DEPTH];

SDLogger::SDLogger() : _ready(false), _burst(false), _bufCount(0), _burstCount(0) {}

bool SDLogger::begin() {
    if (!sdBegin()) return false;

    char filename[32];
    snprintf(filename, sizeof(filename), "/ARROW_%lu.csv", millis());
    _file = SD_FS.open(filename, O_WRONLY | O_CREAT | O_TRUNC);
    if (!_file) return false;

    _file.println("channel,timestamp_us,raw_counts,filtered,status,clip_flag,pga_clip");
    _file.flush();
    _ready = true;
    return true;
}

void SDLogger::_writeSample(const SampleRecord& r) {
    _file.print(r.channel);           _file.print(',');
    _file.print(r.timestamp_us);      _file.print(',');
    _file.print(r.raw);               _file.print(',');
    _file.print(r.filtered, 4);       _file.print(',');
    _file.print(r.status);            _file.print(',');
    _file.print(r.clip_flag ? 1 : 0); _file.print(',');
    _file.println(r.pga_clip  ? 1 : 0);
}

void SDLogger::logSample(const SampleRecord& rec) {
    if (!_ready) return;

    if (_burst) {
        if (_burstCount < BURST_DEPTH) {
            s_burstBuf[_burstCount++] = {rec.channel, rec.timestamp_us, rec.raw};
        }
        // Silently drop on overflow — no blocking ever during burst
        return;
    }

    // Normal mode: RAM buffer + periodic flush
    if (_bufCount < SD_FLUSH_INTERVAL) {
        _buf[_bufCount++] = rec;
    }
    if (_bufCount >= SD_FLUSH_INTERVAL) {
        flush();
    }
}

void SDLogger::logEvent(const char* label, uint32_t timestamp_us) {
    if (!_ready) return;
    flush();
    _file.print("EVENT,");
    _file.print(label);
    _file.print(",");
    _file.println(timestamp_us);
    _file.flush();
}

void SDLogger::flush() {
    if (!_ready || _bufCount == 0) return;
    for (uint16_t i = 0; i < _bufCount; i++) {
        _writeSample(_buf[i]);
    }
    _file.flush();
    _bufCount = 0;
}

void SDLogger::beginBurst() {
    if (!_ready) return;
    flush();  // Commit any pending normal-mode data before switching
    _burstCount = 0;
    _burst      = true;
}

void SDLogger::endBurst() {
    if (!_burst) return;
    _burst = false;
    // Write all burst records to SD in one sequential pass.
    // IIR was bypassed so filtered≈raw; write raw as both raw_counts and filtered
    // columns to keep CSV schema consistent with normal-mode rows.
    for (uint32_t i = 0; i < _burstCount; i++) {
        const BurstRecord& r = s_burstBuf[i];
        _file.print(r.channel);           _file.print(',');
        _file.print(r.timestamp_us);      _file.print(',');
        _file.print(r.raw);               _file.print(',');
        _file.print((float)r.raw, 1);     _file.print(',');  // filtered = raw (IIR off)
        _file.print(0);                   _file.print(',');  // status
        _file.print(0);                   _file.print(',');  // clip_flag
        _file.println(0);                                     // pga_clip
    }
    if (_burstCount > 0) _file.flush();
    _burstCount = 0;
}

void SDLogger::close() {
    flush();
    if (_burst) endBurst();
    if (_file) _file.close();
    _ready = false;
}
