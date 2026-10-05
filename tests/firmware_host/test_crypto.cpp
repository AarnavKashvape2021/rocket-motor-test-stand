#include <cstring>

#include "crc32.h"
#include "sha256.h"
#include "test_util.h"
#include "vectors_crypto.h"

using namespace arrow::v3;

void runCryptoTests() {
    for (const auto& v : kCrcVectors) {
        const auto data = unhex(v.data_hex);
        CHECK(crc32(data.data(), data.size()) == v.crc);
        if (data.size() > 3) {   // chained over a split must equal one-shot
            const uint32_t part = crc32(data.data(), 3);
            CHECK(crc32(data.data() + 3, data.size() - 3, part) == v.crc);
        }
    }
    for (const auto& v : kShaVectors) {
        const auto data = unhex(v.data_hex);
        const auto want = unhex(v.digest_hex);
        uint8_t got[SHA256_LEN];
        sha256(data.data(), data.size(), got);
        CHECK(std::memcmp(got, want.data(), SHA256_LEN) == 0);
        Sha256 s;   // byte-at-a-time must match one-shot
        for (uint8_t b : data) s.update(&b, 1);
        s.finish(got);
        CHECK(std::memcmp(got, want.data(), SHA256_LEN) == 0);
    }
    for (const auto& v : kHmacVectors) {
        const auto key = unhex(v.key_hex);
        const auto data = unhex(v.data_hex);
        const auto want = unhex(v.mac_hex);
        uint8_t got[SHA256_LEN];
        hmacSha256(key.data(), key.size(), data.data(), data.size(), got);
        CHECK(std::memcmp(got, want.data(), SHA256_LEN) == 0);
    }
    const uint8_t a[4] = {1, 2, 3, 4};
    const uint8_t b[4] = {1, 2, 3, 5};
    CHECK(constantTimeEqual(a, a, 4));
    CHECK(!constantTimeEqual(a, b, 4));
}
