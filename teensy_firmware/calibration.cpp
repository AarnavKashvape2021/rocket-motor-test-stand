// calibration.cpp — LittleFS-backed calibration load/save for Teensy 4.1.
// Uses LittleFS_t4 on the Teensy's 8 MB QSPI flash (1 MB partition).
// Stores a tiny JSON document without external JSON dependencies.

#include "calibration.h"
#include <LittleFS_t4.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static constexpr char CAL_FILE[] = "/cal.json";
static bool _fsMounted = false;

static bool _ensureMount() {
    if (_fsMounted) return true;
    // LittleFS_t4 requires a size argument (bytes of QSPI flash to allocate).
    // Try 1 MB first; fall back to 512 KB if flash layout doesn't allow 1 MB.
    _fsMounted = LittleFS.begin(1024 * 1024);
    if (!_fsMounted) _fsMounted = LittleFS.begin(512 * 1024);
    return _fsMounted;
}

static bool _parseCalJson(const char* text, int32_t& offset, int32_t& scaleX1e9, int32_t& pressureOffset) {
    // Accepts: {"offset":123,"scale_x1e9":456,"pressure_offset":789} with arbitrary spaces/newlines.
    const char* offKey = strstr(text, "\"offset\"");
    const char* sxKey  = strstr(text, "\"scale_x1e9\"");
    if (!offKey || !sxKey) return false;

    const char* offColon = strchr(offKey, ':');
    const char* sxColon  = strchr(sxKey, ':');
    if (!offColon || !sxColon) return false;

    char* end = nullptr;
    long offVal = strtol(offColon + 1, &end, 10);
    if (end == offColon + 1) return false;
    long sxVal = strtol(sxColon + 1, &end, 10);
    if (end == sxColon + 1) return false;

    offset = (int32_t)offVal;
    scaleX1e9 = (int32_t)sxVal;

    // pressure_offset is optional; default to 0 if absent
    pressureOffset = 0;
    const char* poKey = strstr(text, "\"pressure_offset\"");
    if (poKey) {
        const char* poColon = strchr(poKey, ':');
        if (poColon) {
            long poVal = strtol(poColon + 1, &end, 10);
            if (end != poColon + 1) {
                pressureOffset = (int32_t)poVal;
            }
        }
    }

    return true;
}

Calibration loadCalibration() {
    Calibration cal = {0, 1.0f};  // Safe defaults: no offset, unit scale

    if (!_ensureMount()) return cal;

    File f = LittleFS.open(CAL_FILE, "r");
    if (!f) return cal;  // File doesn't exist yet

    const size_t n = f.size();
    if (n == 0 || n > 255) {
        f.close();
        return cal;
    }

    char buf[256];
    size_t readN = f.readBytes(buf, n);
    f.close();

    if (readN != n) return cal;
    buf[n] = '\0';

    int32_t offset = 0;
    int32_t sx = 1000000000;
    int32_t pressureOffset = 0;
    if (!_parseCalJson(buf, offset, sx, pressureOffset)) return cal;

    cal.offset         = offset;
    cal.scale          = (float)sx / 1e9f;
    cal.pressureOffset = pressureOffset;

    return cal;
}

void saveCalibration(const Calibration& cal) {
    if (!_ensureMount()) return;

    File f = LittleFS.open(CAL_FILE, "w");
    if (!f) return;

    const int32_t sx = (int32_t)(cal.scale * 1e9f);
    char out[128];
    const int len = snprintf(out, sizeof(out),
                             "{\"offset\":%ld,\"scale_x1e9\":%ld,\"pressure_offset\":%ld}\n",
                             (long)cal.offset, (long)sx, (long)cal.pressureOffset);
    if (len > 0) {
        f.write((const uint8_t*)out, (size_t)len);
    }
    f.close();
}

void saveZeroOffsets(int32_t loadcellOffset, int32_t pressureOffset) {
    Calibration cal = loadCalibration();
    cal.offset          = loadcellOffset;
    cal.pressureOffset  = pressureOffset;
    saveCalibration(cal);
}
