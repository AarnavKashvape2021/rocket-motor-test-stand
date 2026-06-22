
#pragma once
// watchdog.h — Hardware watchdog wrapper for Teensy 4.1 via WDT_T4 library.
// Must be fed every < WATCHDOG_TIMEOUT_S seconds, or the Teensy hard-resets.
// On reset, the external 10kΩ gate pull-down ensures MOSFET gate stays LOW.
//
// Requires: WDT_T4 library (tonton81/WDT_T4) — install via Arduino Library Manager.

#include <Arduino.h>
#include <Watchdog_t4.h>
#include "config.h"

// Initialise the hardware WDT with WATCHDOG_TIMEOUT_S seconds timeout.
// Call once, early in setup(), before any other subsystem.
void initWatchdog();

// Feed (reset) the watchdog counter. Call regularly from the main loop.
// Must be called more often than WATCHDOG_TIMEOUT_S seconds.
void feedWatchdog();
