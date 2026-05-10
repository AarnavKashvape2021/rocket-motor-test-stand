// calibration.cpp — LittleFS-backed calibration load/save.
// Stores a tiny JSON document without external JSON dependencies.

#include "calibration.h"
#include <LittleFS.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static constexpr char CAL_FILE[] = "/cal.json";
static bool _fsMounted = false;

static bool _ensureMount() {
    if (_fsMounted) return true;
    // rp2040 LittleFS API is begin() with no arguments.
    _fsMounted = LittleFS.begin();
    return _fsMounted;
}

static bool _parseCalJson(const char* text, int32_t& offset, int32_t& scaleX1e9) {
    // Accepts: {"offset":123,"scale_x1e9":456} with arbitrary spaces/newlines.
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
    if (!_parseCalJson(buf, offset, sx)) return cal;

    cal.offset = offset;
    cal.scale  = (float)sx / 1e9f;

    return cal;
}

void saveCalibration(const Calibration& cal) {
    if (!_ensureMount()) return;

    File f = LittleFS.open(CAL_FILE, "w");
    if (!f) return;

    const int32_t sx = (int32_t)(cal.scale * 1e9f);
    char out[96];
    const int len = snprintf(out, sizeof(out), "{\"offset\":%ld,\"scale_x1e9\":%ld}\n",
                             (long)cal.offset, (long)sx);
    if (len > 0) {
        f.write((const uint8_t*)out, (size_t)len);
    }
    f.close();
}
