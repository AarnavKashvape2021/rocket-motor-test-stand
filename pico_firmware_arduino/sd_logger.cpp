#include "sd_logger.h"
#include <SPI.h>

// SPI1 instance for SD card (Earle Philhower RP2350 core SPIClassRP2040)
static SPIClassRP2040 sdSpi(spi1, SD_MISO_PIN, SD_CS_PIN, SD_SCK_PIN, SD_MOSI_PIN);

SDLogger::SDLogger() : _ready(false), _bufCount(0) {}

bool SDLogger::begin() {
    sdSpi.begin();
    if (!SD.begin(SD_CS_PIN, sdSpi)) {
        return false;
    }
    char filename[32];
    snprintf(filename, sizeof(filename), "/ARROW_%lu.csv", millis());
    _file = SD.open(filename, FILE_WRITE);
    if (!_file) return false;
    _file.println("channel,timestamp_us,raw_counts,filtered,status,clip_flag,pga_clip");
    _file.flush();
    _ready = true;
    return true;
}

void SDLogger::logSample(const SampleRecord& rec) {
    if (!_ready) return;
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
        const SampleRecord& r = _buf[i];
        _file.print(r.channel);           _file.print(',');
        _file.print(r.timestamp_us);      _file.print(',');
        _file.print(r.raw);               _file.print(',');
        _file.print(r.filtered, 4);       _file.print(',');
        _file.print(r.status);            _file.print(',');
        _file.print(r.clip_flag ? 1 : 0); _file.print(',');
        _file.println(r.pga_clip  ? 1 : 0);
    }
    _file.flush();
    _bufCount = 0;
}

void SDLogger::close() {
    flush();
    if (_file) _file.close();
    _ready = false;
}
