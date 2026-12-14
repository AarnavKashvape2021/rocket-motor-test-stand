#include <cstring>
#include <vector>

#include "auth.h"
#include "frame.h"
#include "test_util.h"
#include "vectors_frames.h"

using namespace arrow::v3;

static const size_t kFrameCount = sizeof kFrameVectors / sizeof kFrameVectors[0];

void runFrameTests() {
    for (const auto& v : kFrameVectors) {
        const auto frame = unhex(v.frame_hex);
        const auto payload = unhex(v.payload_hex);
        FrameView view{};
        CHECK(decodeFrame(frame.data(), frame.size(), view) == FrameStatus::OK);
        CHECK(view.type == v.type && view.seq == v.seq && view.len == payload.size());
        CHECK(view.len == 0 || std::memcmp(view.payload, payload.data(), view.len) == 0);
        CHECK(v.check(payload.data(), payload.size()));
        if (!payload.empty()) CHECK(!v.check(payload.data(), payload.size() - 1));
        uint8_t out[MAX_FRAME_LEN];
        const size_t n = encodeFrame(v.type, v.seq, payload.data(), payload.size(), out, sizeof out);
        CHECK(n == frame.size() && std::memcmp(out, frame.data(), n) == 0);
        CHECK(encodeFrame(v.type, v.seq, payload.data(), payload.size(), out, frame.size() - 1) == 0);
    }
    for (const auto& v : kRejectVectors) {
        const auto frame = unhex(v.frame_hex);
        FrameView view{};
        CHECK(decodeFrame(frame.data(), frame.size(), view) == v.status);
    }
    for (const auto& v : kAuthVectors) {
        const auto key = unhex(v.key_hex);
        auto payload = unhex(v.payload_hex);
        CHECK(verifyMac(key.data(), v.type, v.seq, payload.data(), payload.size()));
        CHECK(!verifyMac(key.data(), v.type, (uint16_t)(v.seq + 1), payload.data(), payload.size()));
        CHECK(!verifyMac(key.data(), (uint8_t)(v.type ^ 1), v.seq, payload.data(), payload.size()));
        payload[0] ^= 0x01;
        CHECK(!verifyMac(key.data(), v.type, v.seq, payload.data(), payload.size()));
        payload[0] ^= 0x01;
        CHECK(!verifyMac(key.data(), v.type, v.seq, payload.data(), MAC_LEN - 1));
        CHECK(!verifyMac(key.data(), v.type, v.seq, payload.data(), 0));
    }
    const uint8_t n1[16] = {1};
    const uint8_t n2[16] = {2};
    CHECK(nonceMatches(n1, n1));
    CHECK(!nonceMatches(n1, n2));
    CHECK(!nonceMatches(nullptr, n1));

    // Stream: garbage, stream-meaningful rejects, then every valid frame, byte by byte.
    std::vector<uint8_t> stream = {0x00, 0xAA, 0x13, 0x55, 0xAA};
    for (const auto& v : kRejectVectors) {
        if (v.status == FrameStatus::TRUNCATED || v.status == FrameStatus::TRAILING) continue;
        const auto f = unhex(v.frame_hex);
        stream.insert(stream.end(), f.begin(), f.end());
    }
    for (const auto& v : kFrameVectors) {
        const auto f = unhex(v.frame_hex);
        stream.insert(stream.end(), f.begin(), f.end());
    }
    stream.insert(stream.end(), 16, 0x00);   // flush: feed() also drains leftover buffered bytes
    FrameParser parser;
    FrameView view{};
    size_t got = 0;
    for (uint8_t b : stream) {
        if (parser.feed(b, view)) {
            CHECK(got < kFrameCount);
            if (got < kFrameCount) CHECK(view.type == kFrameVectors[got].type && view.seq == kFrameVectors[got].seq);
            ++got;
        }
    }
    CHECK(got == kFrameCount);
    CHECK(parser.stats().crcErrors >= 1);
    CHECK(parser.stats().versionErrors >= 1);
    CHECK(parser.stats().lengthErrors >= 1);
}
