#pragma once
// fields.h — protocol v3 helpers beyond the generated layouts: stand file names, the
// packed continuity byte and init-mask bits. Portable C++ (no Arduino, no ESP-IDF), so
// the host tests run exactly this code. The Python twin is
// desktop_app/core/protocol_v3/fields.py; both are checked against the same vectors.

#include <cstddef>
#include <cstdint>

namespace arrow {
namespace v3 {

constexpr uint32_t MAX_FILE_NUMBER = 0xFFFF;

// Writes the NUL-terminated name of a stand file ("BURST_0055.bin", "ARROW_10000.csv")
// into out and returns its length. Returns 0 for an unknown kind, a number above
// MAX_FILE_NUMBER, or a buffer too small for the name and its terminator.
size_t fileName(uint8_t kind, uint32_t number, char* out, size_t cap);

// True only for an exact stand file name: BURST_<4-5 digits>.bin|.json or
// ARROW_<4-5 digits>.csv, number at most MAX_FILE_NUMBER. Anything else, including any
// path, is refused and leaves kind and number untouched.
bool parseFileName(const char* name, uint8_t& kind, uint16_t& number);

// Two ContState values in one byte: J9 in bits 0-1, J10 in bits 2-3.
inline uint8_t packContState(uint8_t j9, uint8_t j10) {
    return (uint8_t)((j9 & 0x3u) | ((j10 & 0x3u) << 2));
}
inline void unpackContState(uint8_t v, uint8_t& j9, uint8_t& j10) {
    j9 = (uint8_t)(v & 0x3u);
    j10 = (uint8_t)((v >> 2) & 0x3u);
}

// Bit for an InitStep in STATUS.init_pass_mask / init_fail_mask.
constexpr uint8_t initBit(uint8_t step) { return (uint8_t)(1u << (step - 1u)); }

}  // namespace v3
}  // namespace arrow
