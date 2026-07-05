#pragma once
// sd_logger.h — SD card logger for ARROW (Teensy 4.1).
// Normal mode: buffers SampleRecords in RAM, flushes every SD_FLUSH_INTERVAL samples.
// Burst mode: all samples captured to a DMAMEM (OCRAM) RAM buffer with zero SD writes.
//             Activate with beginBurst() when firing; call endBurst() after to flush.
//
// Uses the shared SdFs instance from flash_store.h (Teensy 4.1 built-in SDIO slot).

#include <Arduino.h>
#include <SdFat.h>
#include "config.h"
#include "sampler.h"

// Burst buffer depth: 15000 samples covers 2.08 s at 7200 SPS (load cell only).
// Stored in OCRAM via DMAMEM — does not consume DTCM budget.
static constexpr uint16_t BURST_DEPTH = 15000;

class SDLogger {
public:
    SDLogger();

    // Mount SD card, open log file. Returns false if SD init fails.
    bool begin();

    // Append record to RAM buffer. Auto-flushes when buffer reaches SD_FLUSH_INTERVAL.
    // In burst mode: routes to OCRAM burst buffer, no SD writes.
    void logSample(const SampleRecord& rec);

    // Write EVENT row immediately (flushes normal buffer first).
    void logEvent(const char* label, uint32_t timestamp_us);

    // Write normal buffer to SD and clear it.
    void flush();

    // Final flush + close file.
    void close();

    // Switch to burst (RAM-only) capture mode. Flushes pending normal data first.
    void beginBurst();

    // End burst mode and write all captured samples to SD.
    void endBurst();

    bool isReady()    const { return _ready; }
    bool isBurstMode() const { return _burst; }

private:
    FsFile       _file;
    bool         _ready;
    bool         _burst;
    SampleRecord _buf[SD_FLUSH_INTERVAL];
    uint16_t     _bufCount;

    // Burst buffer pointer — points to DMAMEM global in sd_logger.cpp
    uint16_t     _burstCount;

    void _writeSample(const SampleRecord& r);
};
