#pragma once
// sd_logger.h — SD card logger for ARROW (Teensy 4.1).
// Buffers SampleRecords in RAM, flushes to SD every SD_FLUSH_INTERVAL samples.
// Event rows (IGNITION etc.) are written and flushed immediately.
//
// Uses the shared SdFs instance from flash_store.h (Teensy 4.1 built-in SDIO slot).

#include <Arduino.h>
#include <SdFat.h>
#include "config.h"
#include "sampler.h"

class SDLogger {
public:
    SDLogger();

    // Mount SD card, open log file. Returns false if SD init fails.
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
    FsFile       _file;
    bool         _ready;
    SampleRecord _buf[SD_FLUSH_INTERVAL];
    uint16_t     _bufCount;
};
