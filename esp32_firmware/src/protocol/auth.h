#pragma once
// Protocol v3 command authentication.
//   mac = HMAC-SHA256(K, type || seq_le16 || payload_without_mac)[0:16]
// ABORT is checked by constant-time nonce echo, not a MAC.
#include <cstddef>
#include <cstdint>

#include "protocol_v3_defs.h"

namespace arrow {
namespace v3 {

constexpr size_t KEY_LEN = KDF_DKLEN;

void computeMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payloadNoMac,
                size_t len, uint8_t mac[MAC_LEN]);

// `payload` includes the trailing MAC. False (never a read past the buffer) if len < MAC_LEN.
bool verifyMac(const uint8_t key[KEY_LEN], uint8_t type, uint16_t seq, const uint8_t* payload, size_t len);

// False if no session nonce is held (expected == nullptr).
bool nonceMatches(const uint8_t* expected, const uint8_t* received);

}  // namespace v3
}  // namespace arrow
