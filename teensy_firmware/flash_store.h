#pragma once
#include <LittleFS.h>

// Shared LittleFS_QSPIFlash instance — mount once, used by both calibration
// and the flash logger. flashBegin() is idempotent after first success.
extern LittleFS_QSPIFlash FlashFS;
bool flashBegin();
