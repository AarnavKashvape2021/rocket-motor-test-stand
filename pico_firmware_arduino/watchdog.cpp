// watchdog.cpp — Hardware watchdog implementation for RP2350 (arduino-pico).
// rp2040.wdt_begin() / rp2040.wdt_reset() are provided by the
// Earle Philhower arduino-pico core via the RP2040 class instance.

#include "watchdog.h"

void initWatchdog() {
    // Timeout in milliseconds. WDT will hard-reset the MCU if not fed.
    rp2040.wdt_begin((uint32_t)WATCHDOG_TIMEOUT_S * 1000);
}

void feedWatchdog() {
    rp2040.wdt_reset();
}
