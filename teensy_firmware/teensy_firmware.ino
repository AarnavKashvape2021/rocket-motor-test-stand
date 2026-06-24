// teensy_firmware.ino — ORBIT Motor Test Stand firmware for Teensy 4.1.
// Target: Teensy 4.1 (iMXRT1062, 600 MHz Cortex-M7), Teensyduino >= 1.57
//
// Single-core ISR-driven architecture:
//   ISR: ADS1262 DRDY falling edge sets drdy_ready flag (< 1 µs)
//   loop(): checks flag, calls sampler.tick() (~50 µs SPI read), queues sample,
//           drains queue to send PKT_DATA over Serial3 → ESP32-CAM WiFi bridge,
//           runs state machine, logs to SD, feeds watchdog.
//
// WiFi comms: Serial3 (pins 14/15) at 921600 baud to ESP32-CAM.
// ESP32-CAM bridges packets transparently to desktop via WiFi TCP (port 8888).
// BT_CONN_PIN (pin 20) driven by ESP32-CAM: HIGH=TCP client connected, LOW=disconnected.

#include <Arduino.h>

#include "config.h"
#include "crc16.h"
#include "ads1262.h"
#include "sampler.h"
#include "sd_logger.h"
#include "ignition.h"
#include "leds.h"
#include "watchdog.h"
#include "comms.h"
#include "calibration.h"
#include "state_machine.h"

// ── Sample ring buffer (single-core; no mutex needed) ─────────────────────
// ISR only sets drdy_ready flag. All pushSample/popSample calls happen in loop().
static SampleRecord s_buf[QUEUE_DEPTH];
static uint16_t     s_head = 0, s_tail = 0;

static bool pushSample(const SampleRecord& r) {
    uint16_t next = (s_head + 1) % QUEUE_DEPTH;
    if (next == s_tail) return false;  // Buffer full — drop oldest implicitly
    s_buf[s_head] = r;
    s_head = next;
    return true;
}

static bool popSample(SampleRecord& out) {
    if (s_head == s_tail) return false;
    out = s_buf[s_tail];
    s_tail = (s_tail + 1) % QUEUE_DEPTH;
    return true;
}

static bool peekLatest(SampleRecord& out) {
    if (s_head == s_tail) return false;
    uint16_t latest = (s_head == 0) ? QUEUE_DEPTH - 1 : s_head - 1;
    out = s_buf[latest];
    return true;
}

// ── DRDY interrupt flag ───────────────────────────────────────────────────
static volatile bool drdy_ready = false;
static void drdy_isr() { drdy_ready = true; }

// ── Subsystems ────────────────────────────────────────────────────────────
static ADS1262  adc(0, SPI_CS_PIN, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN);
static Sampler  sampler(adc);
SDLogger        logger;   // non-static: extern'd by state_machine.cpp
static Ignition ignition;
static LEDs     leds;
static BTComms  bt;
static StateMachine* sm = nullptr;

void setup() {
    initWatchdog();
    ignition.begin();
    leds.begin();
    leds.selfTest();  // R→G→B→all+beep; confirms wiring before ADS init
    analogReadResolution(12);
    bt.begin();
    sm = new StateMachine(bt, ignition, leds);
    if (!logger.begin()) {
        leds.allOff();
        leds.begin();
    }
    // Sampler init here (was in setup1() on RP2040 dual-core)
    sampler.begin();
    adc.enableDrdyIrq(drdy_isr);
}

void loop() {
    static uint32_t lastStatusMs = 0;
    static uint8_t  prevState    = STATE_IDLE;

    // Service any pending DRDY — time-critical, handled first
    if (drdy_ready) {
        drdy_ready = false;
        SampleRecord rec = sampler.tick();
        pushSample(rec);
    }

    SampleRecord rec;
    while (popSample(rec)) {
        // PKT_DATA v2: [ts:uint32 LE][raw:int32 LE][filtered:float32 LE][state:uint8][ch:uint8][status:uint8]
        uint8_t payload[15];
        memcpy(payload + 0, &rec.timestamp_us, 4);
        memcpy(payload + 4, &rec.raw,          4);
        memcpy(payload + 8, &rec.filtered,     4);
        payload[12] = sm->state;
        payload[13] = rec.channel;
        payload[14] = rec.status;
        bt.sendPacket(PKT_DATA, payload, 15);
        logger.logSample(rec);
    }

    uint32_t now = millis();
    if (now - lastStatusMs >= 500) {
        sm->sendStatus();
        lastStatusMs = now;
    }

    if (sm->state == STATE_FIRING && prevState != STATE_FIRING) {
        logger.logEvent("IGNITION", micros());
    }
    prevState = sm->state;

    SampleRecord latest;
    bool hasLatest = peekLatest(latest);
    sm->update(hasLatest, hasLatest ? latest.raw : 0);

    feedWatchdog();
    // No delay() — loop runs as fast as possible so DRDY events are serviced promptly
}
