#pragma once
#include <SdFat.h>

// Shared SdFat instance — Teensy 4.1 built-in SDIO slot (4-bit FIFO_SDIO).
// Used by both sd_logger and calibration. sdBegin() is idempotent after first success.
extern SdFs SD_FS;
bool sdBegin();
