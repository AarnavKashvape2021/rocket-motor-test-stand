#include "frame.h"

#include <cstring>

#include "crc32.h"

namespace arrow {
namespace v3 {

size_t encodeFrame(uint8_t type, uint16_t seq, const uint8_t* payload, size_t len, uint8_t* out, size_t cap) {
    if (len > MAX_PAYLOAD) return 0;
    const size_t total = HEADER_LEN + len + CRC_LEN;
    if (cap < total) return 0;
    out[0] = SYNC0;
    out[1] = SYNC1;
    out[2] = VERSION;
    out[3] = type;
    put16(out + 4, seq);
    put16(out + 6, (uint16_t)len);
    if (len) std::memcpy(out + HEADER_LEN, payload, len);
    put32(out + HEADER_LEN + len, crc32(out + 2, HEADER_LEN - 2 + len));
    return total;
}

FrameStatus decodeFrame(const uint8_t* buf, size_t len, FrameView& out) {
    if (len < HEADER_LEN + CRC_LEN) return FrameStatus::TRUNCATED;
    if (buf[0] != SYNC0 || buf[1] != SYNC1) return FrameStatus::SYNC;
    if (buf[2] != VERSION) return FrameStatus::VERSION;
    const uint16_t plen = get16(buf + 6);
    if (plen > MAX_PAYLOAD) return FrameStatus::LENGTH;
    const size_t total = HEADER_LEN + plen + CRC_LEN;
    if (len < total) return FrameStatus::TRUNCATED;
    if (len > total) return FrameStatus::TRAILING;
    if (get32(buf + HEADER_LEN + plen) != crc32(buf + 2, HEADER_LEN - 2 + plen)) return FrameStatus::CRC;
    out.type = buf[3];
    out.seq = get16(buf + 4);
    out.payload = buf + HEADER_LEN;
    out.len = plen;
    return FrameStatus::OK;
}

void FrameParser::dropOne() {
    std::memmove(buf_, buf_ + 1, len_ - 1);
    --len_;
    ++stats_.resyncBytes;
}

bool FrameParser::feed(uint8_t byte, FrameView& out) {
    if (consume_) {   // release the frame returned by the previous call
        std::memmove(buf_, buf_ + consume_, len_ - consume_);
        len_ -= consume_;
        consume_ = 0;
    }
    if (len_ == sizeof buf_) dropOne();   // unreachable with valid lengths; defensive
    buf_[len_++] = byte;
    for (;;) {
        size_t s = 0;
        while (s + 1 < len_ && !(buf_[s] == SYNC0 && buf_[s + 1] == SYNC1)) ++s;
        if (s + 1 >= len_) {   // no complete sync pair: keep a trailing 0xAA only
            const size_t keep = (len_ > 0 && buf_[len_ - 1] == SYNC0) ? 1 : 0;
            stats_.resyncBytes += (uint32_t)(len_ - keep);
            if (keep) buf_[0] = SYNC0;
            len_ = keep;
            return false;
        }
        if (s) {
            stats_.resyncBytes += (uint32_t)s;
            std::memmove(buf_, buf_ + s, len_ - s);
            len_ -= s;
        }
        if (len_ < HEADER_LEN) return false;
        if (buf_[2] != VERSION) {
            ++stats_.versionErrors;
            dropOne();
            continue;
        }
        const uint16_t plen = get16(buf_ + 6);
        if (plen > MAX_PAYLOAD) {
            ++stats_.lengthErrors;
            dropOne();
            continue;
        }
        const size_t total = HEADER_LEN + plen + CRC_LEN;
        if (len_ < total) return false;
        if (get32(buf_ + HEADER_LEN + plen) != crc32(buf_ + 2, HEADER_LEN - 2 + plen)) {
            ++stats_.crcErrors;
            dropOne();
            continue;
        }
        out.type = buf_[3];
        out.seq = get16(buf_ + 4);
        out.payload = buf_ + HEADER_LEN;
        out.len = plen;
        ++stats_.frames;
        consume_ = total;
        return true;
    }
}

}  // namespace v3
}  // namespace arrow
