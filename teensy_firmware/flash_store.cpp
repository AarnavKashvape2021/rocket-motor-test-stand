#include "flash_store.h"

LittleFS_QSPIFlash FlashFS;
static bool _mounted = false;

bool flashBegin() {
    if (_mounted) return true;
    if (FlashFS.begin()) {
        _mounted = true;
        return true;
    }
    // Mount failed — chip present but unformatted. Format once and retry.
    Serial.println("[FLASH] formatting QSPI flash (first boot)...");
    FlashFS.quickFormat();
    _mounted = FlashFS.begin();
    return _mounted;
}
