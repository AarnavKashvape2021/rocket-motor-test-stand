#pragma once
// SHA-256 (FIPS 180-4) and HMAC-SHA256 (RFC 2104). Portable C++17, host-tested.
// Used for protocol v3 command MACs; at a few commands per second the software
// implementation costs nothing measurable on the ESP32.
#include <cstddef>
#include <cstdint>

namespace arrow {
namespace v3 {

constexpr size_t SHA256_LEN = 32;

class Sha256 {
public:
    Sha256() { reset(); }
    void reset();
    void update(const uint8_t* data, size_t len);
    void finish(uint8_t out[SHA256_LEN]);   // call reset() before reusing the object

private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t bufLen_;
    uint64_t total_;
};

void sha256(const uint8_t* data, size_t len, uint8_t out[SHA256_LEN]);

class HmacSha256 {
public:
    HmacSha256(const uint8_t* key, size_t keyLen);
    void update(const uint8_t* data, size_t len) { inner_.update(data, len); }
    void finish(uint8_t out[SHA256_LEN]);

private:
    Sha256 inner_;
    Sha256 outer_;
};

void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen,
                uint8_t out[SHA256_LEN]);

// Compares all `len` bytes regardless of where they differ.
bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len);

}  // namespace v3
}  // namespace arrow
