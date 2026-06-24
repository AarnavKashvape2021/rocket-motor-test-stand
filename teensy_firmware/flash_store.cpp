#include "flash_store.h"

LittleFS_QSPIFlash FlashFS;
static bool _mounted = false;

bool flashBegin() {
    if (_mounted) return true;
    _mounted = FlashFS.begin();
    return _mounted;
}
