// calibration.cpp — NVS-backed calibration and session counter.

#include "calibration.h"
#include <Preferences.h>

Calibration loadCalibration() {
    Calibration cal = {0, DEFAULT_N_PER_COUNT};

    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, /*readOnly=*/true)) {
        // Namespace does not exist yet (first ever boot) — defaults are correct.
        return cal;
    }
    cal.offset = prefs.getInt(NVS_KEY_OFFSET, 0);
    cal.scale  = prefs.getFloat(NVS_KEY_SCALE, DEFAULT_N_PER_COUNT);
    prefs.end();

    // A zero or non-finite scale would silently flatten every force reading to 0,
    // which reads as "the motor produced no thrust" rather than as a fault.
    if (!isfinite(cal.scale) || cal.scale == 0.0f) {
        cal.scale = DEFAULT_N_PER_COUNT;
    }
    return cal;
}

void saveCalibration(const Calibration& cal) {
    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, /*readOnly=*/false)) return;
    prefs.putInt(NVS_KEY_OFFSET, cal.offset);
    prefs.putFloat(NVS_KEY_SCALE, cal.scale);
    prefs.end();
}

uint32_t nextSessionId() {
    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, /*readOnly=*/false)) return 0;
    uint32_t id = prefs.getUInt(NVS_KEY_SESSION, 0) + 1;
    prefs.putUInt(NVS_KEY_SESSION, id);
    prefs.end();
    return id;
}
