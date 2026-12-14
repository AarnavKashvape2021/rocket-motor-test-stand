#include "auth.h"

#include <cstring>

#include "sha256.h"

namespace arrow {
namespace v3 {

void computeMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payloadNoMac,
                size_t len, uint8_t mac[MAC_LEN]) {
    HmacSha256 h(key, KEY_LEN);
    const uint8_t head[3] = {type, (uint8_t)seq, (uint8_t)(seq >> 8)};
    h.update(head, sizeof head);
    h.update(payloadNoMac, len);
    uint8_t full[SHA256_LEN];
    h.finish(full);
    std::memcpy(mac, full, MAC_LEN);
}

bool verifyMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payload, size_t len) {
    if (len < MAC_LEN) return false;
    uint8_t expect[MAC_LEN];
    computeMac(key, type, seq, payload, len - MAC_LEN, expect);
    return constantTimeEqual(expect, payload + len - MAC_LEN, MAC_LEN);
}

bool nonceMatches(const uint8_t* expected, const uint8_t* received) {
    if (expected == nullptr || received == nullptr) return false;
    return constantTimeEqual(expected, received, NONCE_LEN);
}

}  // namespace v3
}  // namespace arrow
