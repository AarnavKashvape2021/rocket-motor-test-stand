#pragma once
// calibration.h — Load cell calibration + session counter in the ESP32's internal
// flash, via NVS (Preferences).
//
// The Teensy kept these in /cal.json on the SD card. Moving them into the ESP32's own
// flash means the stand keeps its calibration when the card is pulled to fetch data,
// and gives log files a monotonic session number instead of the Teensy's millis()-based
// name (which produced near-identical names on every boot).
//
// !! FLASH TIMING HAZARD — why these are boot-time only:
// An NVS write goes to the SAME internal SPI flash the program executes from. The IDF
// must disable the instruction cache and halt the other core for the duration, roughly
// 8 ms per 4 KB. If that happened mid-burn it would stall the core-0 ADC task and punch
// a hole in the thrust curve. So saveCalibration()/nextSessionId() are only ever called
// from setup(), never from any state where the ADC task is running hot. Do not call
// them from the state machine.

#include <Arduino.h>
#include "config.h"

struct Calibration {
    int32_t offset;  // raw ADC counts at zero load (tare result)
    float   scale;   // newtons per ADC count
};

// Where the scale came from, so the boot log can say so.
enum class CalSource : uint8_t { Theoretical, Config, Nvs };

// Load the calibration. Scale precedence: a valid NVS value (runtime calibration), then
// CALIBRATED_N_PER_COUNT from config.h if > 0, then DEFAULT_N_PER_COUNT, the cell's
// datasheet sensitivity, so an uncalibrated stand still logs plausible newtons. Reporting
// the source means a stale NVS value from an older build can't silently hide a new
// config.h calibration. The offset comes from NVS (0 if none); the boot tare replaces it.
Calibration loadCalibration(CalSource* source = nullptr);

// Persist calibration to NVS. Boot-time only — see the hazard note above.
void saveCalibration(const Calibration& cal);

// Increment and return the persistent session counter. Boot-time only.
// Used to name log files ARROW_0001.csv, ARROW_0002.csv, ...
uint32_t nextSessionId();

// Convert raw ADC counts to force in newtons.
inline float applyCalibration(int32_t rawCounts, const Calibration& cal) {
    return (float)(rawCounts - cal.offset) * cal.scale;
}
