// calibration.cpp — NVS-backed calibration and session counter.

#include "calibration.h"
#include <Preferences.h>

Calibration loadCalibration(CalSource* source) {
    Calibration cal = {0, DEFAULT_N_PER_COUNT};
    CalSource   src = CalSource::Theoretical;

    if (CALIBRATED_N_PER_COUNT > 0.0f) {
        cal.scale = CALIBRATED_N_PER_COUNT;
        src       = CalSource::Config;
    }

    Preferences prefs;
    // A missing namespace (first ever boot) leaves the defaults above in place.
    if (prefs.begin(NVS_NAMESPACE, /*readOnly=*/true)) {
        cal.offset = prefs.getInt(NVS_KEY_OFFSET, 0);
        if (prefs.isKey(NVS_KEY_SCALE)) {
            const float stored = prefs.getFloat(NVS_KEY_SCALE, 0.0f);
            // A zero or non-finite scale would silently flatten every force reading to
            // 0, which reads as "the motor produced no thrust" rather than as a fault.
            if (isfinite(stored) && stored != 0.0f) {
                cal.scale = stored;
                src       = CalSource::Nvs;
            }
        }
        prefs.end();
    }

    if (source != nullptr) *source = src;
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
