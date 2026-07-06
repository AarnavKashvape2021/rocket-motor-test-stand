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

// Compact burst record: channel + timestamp + raw only (9 bytes packed).
// IIR is bypassed during burst so filtered≈raw; full SampleRecord (16 B) would
// overflow OCRAM for a 7-second, 2-channel capture.
struct __attribute__((packed)) BurstRecord {
    uint8_t  channel;
    uint32_t timestamp_us;
    int32_t  raw;
};

// 7 s × 7200 SPS (2 channels: LC + Strain, 3600 SPS each) = 50400 samples.
// Memory: 50400 × 9 B = 453 KB in OCRAM (Teensy 4.1 has 512 KB OCRAM).
static constexpr uint32_t BURST_DEPTH = 7UL * 7200UL;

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

    uint32_t     _burstCount;  // index into DMAMEM BurstRecord array

    void _writeSample(const SampleRecord& r);
};
