#pragma once
// sd_logger.h — SD card logging for the ESP32 build.
//
// Runs entirely on the SD task (core 1). Consumes 4096-byte frames produced by the
// ADC task and routes them one of two ways:
//
//   STATE_FIRING  -> the whole frame is written verbatim to BURST_nnnn.bin. Every
//                    sample is kept (19 kB/s at 4800 SPS), sector-aligned, no
//                    formatting cost.
//   every other   -> the frame is decimated into ARROW_nnnn.csv as human-readable
//   state            rows, so an idle stand doesn't log full rate into the card forever.
//
// Files (ARROW_ number = persistent session counter from NVS; BURST_ number = the next
// free burst number on the card, so several burns in one session never overwrite):
//   ARROW_nnnn.csv   t_us,raw_counts,force_n,event   — decimated samples + events
//   BURST_nnnn.bin   raw BurstFrame records          — full-rate burn capture
//   BURST_nnnn.json  capture metadata                — rate, gain, tare, scale, CRC-32
//
// The .bin has no self-describing header on purpose: keeping it a pure array of
// fixed-size frames means a capture interrupted by power loss is still decodable
// right up to the last complete frame. The sidecar .json carries everything the
// decoder needs and is written when the burst ENDS, so a truncated capture is
// still recoverable using the defaults baked into the decoder.

#include <Arduino.h>
#include <FS.h>
#include "config.h"
#include "burst_format.h"
#include "calibration.h"

// What endBurst() reports, for the FILE_INFO the stand sends once the burst is closed.
struct BurstInfo {
    bool     ok;
    uint16_t number;
    uint32_t binSize, binCrc;
    uint32_t jsonSize, jsonCrc;
};

class SDLogger {
public:
    SDLogger();

    // Mount the card on HSPI. Idempotent. setup() calls it before WiFi starts: the FAT
    // layer takes ~25 KB in one block (a 4 KB cache per volume and per file slot), and
    // taken later, mid-traffic, that block broke the heap up (bench, 2026-12-12).
    bool mount();
    bool isMounted() const { return _mounted; }

    // Mount the card if needed and open the CSV. Returns false on mount/open failure;
    // the firmware continues without logging rather than refusing to run.
    bool begin(uint32_t sessionId, const Calibration& cal);

    // Replace the calibration used for the CSV force column and the BURST sidecar.
    // begin() runs before the boot tare, so setup() must call this once the tare is
    // known — without it every log recorded tare 0 (static fire 2's sidecar did).
    // No locking: call only from setup() before the tasks exist. A runtime TARE /
    // SET_CALIB must pause the SD task around it.
    void setCalibration(const Calibration& cal) { _cal = cal; }

    // Route one frame. decimate = keep 1 sample in N for the CSV (ignored in burst mode).
    void consumeFrame(const BurstFrame& f, uint16_t decimate);

    // Append an event row and sync the CSV immediately.
    void logEvent(const char* label, uint32_t t_us);

    // Open BURST_nnnn.bin and switch frame routing to full-rate binary. fireStartUs is
    // micros() at gate-on (g_fireStartUs); the sidecar records it so the decoder knows
    // where in the burst the gates switched, instead of only "somewhere in frame 0".
    void beginBurst(uint32_t fireStartUs);

    // Close the burst file, write the metadata sidecar (with the .bin's CRC-32), resume CSV
    // routing. captureStartUs is the pre-trigger start; unixAtBoot the app's clock (0 = unknown).
    BurstInfo endBurst(uint32_t captureStartUs = 0, uint32_t unixAtBoot = 0);
    uint16_t lastBurst() const { return _burstNumber; }

    // Push the pending CSV text to the card.
    void flushCsv();

    void close();

    bool     isReady()     const { return _ready; }
    bool     isBurstMode() const { return _burst; }
    uint32_t burstSamples() const { return _burstSamples; }
    uint32_t burstFrames()  const { return _burstFrames; }
    uint32_t writeErrors()  const { return _writeErrors; }

    // Bytes pushed to the card since the last call. Clears on read.
    uint32_t consumeBytesWritten() { uint32_t n = _bytesWritten; _bytesWritten = 0; return n; }

    // Longest single write() call since the last call, in microseconds. Clears on read.
    // This is the number that tells you whether the ring is big enough: it is the
    // worst SD stall the ring had to absorb.
    uint32_t consumeMaxWriteUs() { uint32_t n = _maxWriteUs; _maxWriteUs = 0; return n; }

private:
    File     _csv;
    File     _bin;
    bool     _ready;
    bool     _burst;
    bool     _mounted = false;
    uint32_t _sessionId;
    Calibration _cal;

    uint16_t _decimCounter;   // runs across frame boundaries, not reset per frame
    uint32_t _burstSamples;
    uint32_t _burstFrames;
    uint32_t _burstFirstUs;
    uint32_t _burstFireUs;
    uint32_t _writeErrors;
    uint16_t _burstNumber;
    uint16_t _nextBurst;
    uint32_t _binCrc;
    uint32_t _binBytes;
    uint32_t _bytesWritten;
    uint32_t _maxWriteUs;

    // Text staging for the CSV. Flushed when it can no longer fit a maximum-length row.
    static constexpr size_t CSV_BUF_BYTES = 2048;
    static constexpr size_t CSV_ROW_MAX   = 96;
    char     _csvBuf[CSV_BUF_BYTES];
    size_t   _csvLen;

    void _csvAppend(const char* text, size_t len);
    void _writeSidecar(BurstInfo& info, uint32_t captureStartUs, uint32_t unixAtBoot);
    uint16_t _scanNextBurst();
};
