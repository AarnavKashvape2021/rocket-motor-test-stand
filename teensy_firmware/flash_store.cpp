#include "flash_store.h"

SdFs SD_FS;
static bool _mounted = false;

bool sdBegin() {
    if (_mounted) return true;
    _mounted = SD_FS.begin(SdioConfig(FIFO_SDIO));
    if (!_mounted) Serial.println("[SD] init failed — no card or format error");
    return _mounted;
}
