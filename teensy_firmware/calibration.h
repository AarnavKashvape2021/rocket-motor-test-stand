#pragma once
// calibration.h — Two-point linear load cell calibration stored to SD card.
// File path: /cal.json  (same path as MicroPython version)
// JSON schema: { "offset": <int32>, "scale_x1e9": <int32> }
// scale is stored multiplied by 1e9 to avoid float serialization loss,
// identical to the CMD_SET_CALIB / CMD_GET_CALIB wire protocol.
//
// Requires: SdFat (Teensy 4.1 built-in SDIO slot via flash_store.h).

#include <Arduino.h>
#include "config.h"

constexpr uint16_t CAL_SAMPLE_COUNT = 400;  // Samples averaged for tare/span

struct Calibration {
    int32_t offset;          // Raw ADC counts at zero load (tare result)
    float   scale;           // Newtons per ADC count (span result)
    int32_t pressureOffset;  // Raw ADC counts at zero pressure (channel 2 tare)
};

// Load calibration from /cal.json. Mounts LittleFS if not already mounted.
// Returns default (offset=0, scale=1.0) on missing or corrupt file.
Calibration loadCalibration();

// Write calibration to /cal.json. Overwrites existing file.
void saveCalibration(const Calibration& cal);

// Update tare offsets for both channels without touching scale.
void saveZeroOffsets(int32_t loadcellOffset, int32_t pressureOffset);

// Convert raw ADC counts to force in Newtons using calibration values.
inline float applyCalibration(int32_t rawCounts, const Calibration& cal) {
    return (float)(rawCounts - cal.offset) * cal.scale;
}
