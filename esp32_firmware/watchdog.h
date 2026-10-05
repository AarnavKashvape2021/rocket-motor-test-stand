#pragma once
// watchdog.h — Task watchdog wrapper (ESP32, IDF 5.x task WDT).
//
// The Teensy used a hardware WDT fed from one loop. The ESP32 build has three tasks
// that all must stay alive, so it uses the IDF Task Watchdog instead: each critical
// task subscribes itself and must call feedWatchdog() within WATCHDOG_TIMEOUT_S or
// the chip panics and resets.
//
// On reset the GPIOs revert to inputs and the external 10k gate pull-downs hold both
// pyro channels LOW, so a watchdog reset is a safe state by construction.
//
// Idle-task monitoring is deliberately DISABLED (idle_core_mask = 0). The ADC task
// busy-polls DRDY at priority 24 and never yields core 0, so core 0's idle task is
// starved by design; leaving it subscribed would trip the watchdog every time.

#include <Arduino.h>
#include "config.h"

// Configure the task WDT. Call once from setup(), after the scheduler is running.
// Arduino-ESP32 has usually already initialised the TWDT at boot, so this reconfigures
// rather than failing.
void initWatchdog();

// Subscribe the CALLING task to the watchdog. Each task calls this once, itself.
void watchdogAddCurrentTask();

// Feed the watchdog for the calling task. Must be called more often than
// WATCHDOG_TIMEOUT_S by every subscribed task.
void feedWatchdog();
