#pragma once
// CRC-32/ISO-HDLC, identical to Python zlib.crc32: reflected poly 0xEDB88320,
// init and xorout 0xFFFFFFFF. Pass a previous return value as `crc` to continue.
// Portable C++17: no Arduino or ESP-IDF dependencies (host-tested).
#include <cstddef>
#include <cstdint>

namespace arrow {
namespace v3 {

uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0);

}  // namespace v3
}  // namespace arrow
