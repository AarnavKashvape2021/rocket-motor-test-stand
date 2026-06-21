// watchdog.cpp — Hardware watchdog for Teensy 4.1 via WDT_T4 library.
// Uses WDOG1 (iMXRT1062). Timeout configured from WATCHDOG_TIMEOUT_S in config.h.

#include "watchdog.h"

static WDT_T4<WDT1> WDT;

void initWatchdog() {
    WDT_timings_t cfg;
    cfg.timeout = (float)WATCHDOG_TIMEOUT_S;  // seconds
    WDT.begin(cfg);
}

void feedWatchdog() {
    WDT.feed();
}
