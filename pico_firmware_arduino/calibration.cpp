// calibration.cpp — LittleFS-backed calibration load/save.
// Requires ArduinoJson v7 (JsonDocument API) and LittleFS.

#include "calibration.h"
#include <LittleFS.h>
#include <Arduino_JSON.h>

static constexpr char CAL_FILE[] = "/cal.json";
static bool _fsMounted = false;

static bool _ensureMount() {
    if (_fsMounted) return true;
    // LittleFS.begin(formatOnFail): format if partition is blank on first use.
    _fsMounted = LittleFS.begin(true);
    return _fsMounted;
}

Calibration loadCalibration() {
    Calibration cal = {0, 1.0f};  // Safe defaults: no offset, unit scale

    if (!_ensureMount()) return cal;

    File f = LittleFS.open(CAL_FILE, "r");
    if (!f) return cal;  // File doesn't exist yet

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();

    if (err) return cal;  // Corrupt JSON → return defaults

    cal.offset = doc["offset"]     | (int32_t)0;
    int32_t sx = doc["scale_x1e9"] | (int32_t)1000000000;  // default 1.0 * 1e9
    cal.scale  = (float)sx / 1e9f;

    return cal;
}

void saveCalibration(const Calibration& cal) {
    if (!_ensureMount()) return;

    File f = LittleFS.open(CAL_FILE, "w");
    if (!f) return;

    JsonDocument doc;
    doc["offset"]     = cal.offset;
    doc["scale_x1e9"] = (int32_t)(cal.scale * 1e9f);

    serializeJson(doc, f);
    f.close();
}
