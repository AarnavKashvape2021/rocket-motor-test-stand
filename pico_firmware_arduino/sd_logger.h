#pragma once
// sd_logger.h — SD card buffered logger for ARROW.
// Buffers SampleRecords in RAM, flushes to SD every SD_FLUSH_INTERVAL samples.
// Event rows (IGNITION etc.) are written and flushed immediately.
//
// Requires: SD library (standard Arduino), SPI1 on SD_SCK/MOSI/MISO/CS pins.
// SD card must be FAT32 formatted.

#include <Arduino.h>
#include <SD.h>
#include "config.h"
#include "sampler.h"

class SDLogger {
public:
    SDLogger();

    // Mount SD, open log file. Returns false if SD init fails.
    bool begin();

    // Append record to RAM buffer. Auto-flushes when buffer reaches SD_FLUSH_INTERVAL.
    void logSample(const SampleRecord& rec);

    // Write EVENT row immediately (flushes buffer first).
    void logEvent(const char* label, uint32_t timestamp_us);

    // Write buffer to SD and clear it.
    void flush();

    // Final flush + close file.
    void close();

    bool isReady() const { return _ready; }

private:
    File   _file;
    bool   _ready;
    SampleRecord _buf[SD_FLUSH_INTERVAL];
    uint16_t     _bufCount;
};
