#pragma once
// burst_format.h — On-disk layout of the binary burst capture.
//
// WHY BINARY FRAMES INSTEAD OF THE TEENSY'S CSV + RAM BUFFER
// ----------------------------------------------------------
// The Teensy held the whole 7 s burst in a 453 KB OCRAM buffer and wrote CSV after
// the fact. The ESP32-WROOM-32 has ~320 KB of DRAM total, so the burst (designed at
// 38400 SPS: 2.15 MB with per-sample timestamps; still ~0.2 MB at today's 4800 SPS)
// cannot be buffered — it has to stream to the card while the motor burns. Two
// choices make that cheap:
//
//   1. No per-sample timestamp. The ADS1262 free-runs off its internal oscillator at a
//      fixed (if not exactly nominal) rate, so the timestamp of sample N inside a frame
//      is recoverable from the frame stamps: decode_burst.py measures the real rate
//      from consecutive t_us deltas (static fire 2 ran 0.41% fast) and spaces samples
//      at it. One timestamp per 1020 samples halves the byte rate (8 B/sample becomes
//      4 B/sample), and the stamps double as the drift/dropout check.
//
//   2. Frames are exactly 4096 B, a multiple of the card's 512 B sector. Every
//      write() lands on the SD controller's fast multi-block path with no
//      read-modify-write of a partial sector.
//
// seq is monotonic across every frame the ADC task PRODUCES, including any it had to
// drop because the ring was full. A gap in seq in the file is therefore an exact,
// self-describing record of lost data — the decoder reports it rather than silently
// splicing the two sides together.

#include <stdint.h>
#include <stddef.h>

// 'ARRF' as a little-endian uint32.
static constexpr uint32_t BURST_MAGIC       = 0x46525241UL;
static constexpr uint16_t BURST_FRAME_BYTES = 4096;
static constexpr uint16_t BURST_FRAME_HDR   = 16;
static constexpr uint16_t SAMPLES_PER_FRAME = (BURST_FRAME_BYTES - BURST_FRAME_HDR) / 4;  // 1020

// -- frame flag bits --------------------------------------------------------
// Set when at least one sample in this frame came back with the ADS1262 STATUS
// PGA alarm bits set: an input driven near a rail. At gain 32 the load cell cannot do
// that (its full output is 6.4% of the ADC range), so this means an open or shorted
// signal wire — a wiring fault, not high thrust. The frame's force values are invalid.
static constexpr uint16_t BURST_FLAG_PGA_CLIP = 0x0001;
// Set when the PREVIOUS frame was dropped for lack of ring space — i.e. there is a
// gap in the data immediately before this frame's first sample.
static constexpr uint16_t BURST_FLAG_GAP_BEFORE = 0x0002;
// Set when at least one DRDY timeout occurred while filling this frame.
static constexpr uint16_t BURST_FLAG_DRDY_MISS = 0x0004;
// Set when the ADS1262 raised its reference alarm (VREF below ~0.4 V). The reference is
// the 5 V analog rail either way (PCB rev A: +5VA/GND on AIN0/AIN1, REFMUX 0x09; the old
// harness: AVDD/AVSS, 0x24), so a working stand never sets it: it means the status byte
// is misaligned (framing), the analog supply collapsed, or (rev A) the REF_P/REF_N traces
// are open. It cannot detect excitation sag at the cell. The frame is invalid.
static constexpr uint16_t BURST_FLAG_REF_ALM = 0x0008;

struct __attribute__((packed)) BurstFrame {
    uint32_t magic;    // BURST_MAGIC — lets the decoder resync on a truncated file
    uint32_t seq;      // monotonic frame counter, gaps == dropped frames
    uint32_t t_us;     // micros() at the first sample of this frame
    uint16_t count;    // valid entries in samples[] (SAMPLES_PER_FRAME except the last)
    uint16_t flags;    // BURST_FLAG_* bitmask
    int32_t  samples[SAMPLES_PER_FRAME];  // raw ADS1262 counts, untared
};

static_assert(sizeof(BurstFrame) == BURST_FRAME_BYTES,
              "BurstFrame must be exactly 4096 bytes so SD writes stay sector-aligned");
static_assert(offsetof(BurstFrame, samples) == BURST_FRAME_HDR,
              "BurstFrame header must be exactly 16 bytes");
