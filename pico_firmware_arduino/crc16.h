#pragma once
// crc16.h — CRC-16/CCITT-FALSE (poly=0x1021, init=0xFFFF, refin=False, refout=False).
// Identical algorithm used on both Pico firmware and desktop_app sides.
// Keep this byte-for-byte identical to the Python crc16() in comms.py / ads1262.py.

#include <stdint.h>
#include <stddef.h>

inline uint16_t crc16(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 0x8000) {
                crc = (crc << 1) ^ 0x1021;
            } else {
                crc <<= 1;
            }
            crc &= 0xFFFF;
        }
    }
    return crc;
}
