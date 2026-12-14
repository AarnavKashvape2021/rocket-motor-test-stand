#pragma once
// Protocol v3 framing: [AA 55][ver][type][seq u16][len u16][payload][crc32 LE],
// CRC-32 over ver..end of payload. Portable C++17 (host-tested).
#include <cstddef>
#include <cstdint>

#include "protocol_v3_defs.h"

namespace arrow {
namespace v3 {

constexpr size_t MAX_FRAME_LEN = HEADER_LEN + MAX_PAYLOAD + CRC_LEN;

// Writes one frame. Returns its length, or 0 if len > MAX_PAYLOAD or cap is too small.
size_t encodeFrame(uint8_t type, uint16_t seq, const uint8_t* payload, size_t len, uint8_t* out, size_t cap);

enum class FrameStatus : uint8_t { OK, TRUNCATED, SYNC, VERSION, LENGTH, TRAILING, CRC };

struct FrameView {
    uint8_t type;
    uint16_t seq;
    const uint8_t* payload;
    uint16_t len;
};

// Strict: buf must hold exactly one frame (one WebSocket message). Checks run in the
// order TRUNCATED, SYNC, VERSION, LENGTH, TRUNCATED, TRAILING, CRC (same as Python/JS).
FrameStatus decodeFrame(const uint8_t* buf, size_t len, FrameView& out);

struct ParserStats {
    uint32_t frames;
    uint32_t crcErrors;
    uint32_t lengthErrors;
    uint32_t versionErrors;
    uint32_t resyncBytes;
};

// Byte-stream parser (Bluetooth SPP). Never discards more than one byte on an error, so
// a valid frame following a corrupt one is always recovered. A returned FrameView points
// into the parser and is valid until the next feed().
class FrameParser {
public:
    bool feed(uint8_t byte, FrameView& out);
    const ParserStats& stats() const { return stats_; }

private:
    void dropOne();
    uint8_t buf_[MAX_FRAME_LEN] = {};
    size_t len_ = 0;
    size_t consume_ = 0;
    ParserStats stats_ = {};
};

}  // namespace v3
}  // namespace arrow
