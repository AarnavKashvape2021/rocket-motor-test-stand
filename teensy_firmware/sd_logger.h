#pragma once
// sd_logger.h — QSPI flash logger for ORBIT (Teensy 4.1).
// Buffers SampleRecords in RAM, flushes to LittleFS every SD_FLUSH_INTERVAL samples.
// Event rows (IGNITION etc.) are written and flushed immediately.
//
// Uses the shared FlashFS (LittleFS_QSPIFlash) from flash_store.h.

#include <Arduino.h>
#include <LittleFS.h>
#include "config.h"
#include "sampler.h"

class SDLogger {
public:
    SDLogger();

    // Mount QSPI flash, open log file. Returns false if flash init fails.
    bool begin();

    // Append record to RAM buffer. Auto-flushes when buffer reaches SD_FLUSH_INTERVAL.
    void logSample(const SampleRecord& rec);

    // Write EVENT row immediately (flushes buffer first).
    void logEvent(const char* label, uint32_t timestamp_us);

    // Write buffer to flash and clear it.
    void flush();

    // Final flush + close file.
    void close();

    bool isReady() const { return _ready; }

private:
    File         _file;
    bool         _ready;
    SampleRecord _buf[SD_FLUSH_INTERVAL];
    uint16_t     _bufCount;
};
