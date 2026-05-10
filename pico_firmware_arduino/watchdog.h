#pragma once
// watchdog.h — Hardware watchdog wrapper for RP2350 via arduino-pico.
// Must be fed every < WATCHDOG_TIMEOUT_S seconds, or the Pico hard-resets.
// On reset, the external 10kΩ gate pull-down ensures MOSFET gate stays LOW.

#include <Arduino.h>
#include "config.h"

// Initialise the hardware WDT with WATCHDOG_TIMEOUT_S * 1000 ms timeout.
// Call once, early in setup(), before any other subsystem.
void initWatchdog();

// Feed (reset) the watchdog counter. Call regularly from the Core 0 main loop.
// Must be called more often than WATCHDOG_TIMEOUT_S seconds.
void feedWatchdog();
