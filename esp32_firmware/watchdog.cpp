// watchdog.cpp — IDF task watchdog wrapper.

#include "watchdog.h"
#include "esp_task_wdt.h"
#include "esp_err.h"

void initWatchdog() {
#if ESP_IDF_VERSION_MAJOR >= 5
    const esp_task_wdt_config_t cfg = {
        .timeout_ms     = (uint32_t)WATCHDOG_TIMEOUT_S * 1000U,
        .idle_core_mask = 0,      // see watchdog.h — core 0's idle task never runs
        .trigger_panic  = true,   // panic -> reset, rather than just logging
    };
    // Arduino-ESP32 initialises the TWDT during startup, so a second init returns
    // ESP_ERR_INVALID_STATE. Reconfigure in that case instead of leaving the
    // Arduino defaults (5 s, panic off) silently in place.
    esp_err_t err = esp_task_wdt_init(&cfg);
    if (err == ESP_ERR_INVALID_STATE) {
        err = esp_task_wdt_reconfigure(&cfg);
    }
    if (err != ESP_OK) {
        Serial.print("[WDT] init failed: ");
        Serial.println(esp_err_to_name(err));
    }
#else
    esp_task_wdt_init(WATCHDOG_TIMEOUT_S, true);
#endif
}

void watchdogAddCurrentTask() {
    esp_err_t err = esp_task_wdt_add(NULL);
    if (err != ESP_OK && err != ESP_ERR_INVALID_ARG) {
        Serial.print("[WDT] subscribe failed: ");
        Serial.println(esp_err_to_name(err));
    }
}

void feedWatchdog() {
    esp_task_wdt_reset();
}
