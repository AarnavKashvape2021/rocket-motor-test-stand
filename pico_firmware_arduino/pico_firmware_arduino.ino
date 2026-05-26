// pico_firmware_arduino.ino — ORBIT Motor Test Stand firmware entry point.
// Target: Raspberry Pi Pico 2W (RP2350), Earle Philhower arduino-pico core >= 4.x
//
// Dual-core architecture:
//   Core 0 (setup/loop):  state machine, BT comms, SD logging, PKT_DATA send
//   Core 1 (setup1/loop1): ADS1262 DRDY interrupt, Sampler.tick()

#include <Arduino.h>
#include <pico/mutex.h>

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

// ── Inter-core ring buffer ────────────────────────────────────────────────
static SampleRecord s_buf[QUEUE_DEPTH];
static uint16_t     s_head = 0, s_tail = 0;
static mutex_t      s_mutex;

static bool pushSample(const SampleRecord& r) {
    mutex_enter_blocking(&s_mutex);
    uint16_t next = (s_head + 1) % QUEUE_DEPTH;
    bool ok = false;
    if (next != s_tail) { s_buf[s_head] = r; s_head = next; ok = true; }
    mutex_exit(&s_mutex);
    return ok;
}

static bool popSample(SampleRecord& out) {
    mutex_enter_blocking(&s_mutex);
    bool ok = false;
    if (s_head != s_tail) { out = s_buf[s_tail]; s_tail = (s_tail+1)%QUEUE_DEPTH; ok = true; }
    mutex_exit(&s_mutex);
    return ok;
}

static bool peekLatest(SampleRecord& out) {
    mutex_enter_blocking(&s_mutex);
    bool ok = false;
    if (s_head != s_tail) {
        uint16_t latest = (s_head == 0) ? QUEUE_DEPTH-1 : s_head-1;
        out = s_buf[latest]; ok = true;
    }
    mutex_exit(&s_mutex);
    return ok;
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

// ── Core 0 ────────────────────────────────────────────────────────────────
void setup() {
    initWatchdog();
    ignition.begin();
    leds.begin();
    analogReadResolution(12);
    bt.begin();
    mutex_init(&s_mutex);
    sm = new StateMachine(bt, ignition, leds);
    if (!logger.begin()) {
        // SD init failed — continue without logging; LEDs already show SAFE/status
        leds.allOff();
        leds.begin();
    }
}

void loop() {
    static uint32_t lastStatusMs = 0;
    static uint8_t  prevState    = STATE_IDLE;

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
    delay(10);
}

// ── Core 1 ────────────────────────────────────────────────────────────────
void setup1() {
    delay(200);  // let Core 0 finish setup() first
    sampler.begin();
    adc.enableDrdyIrq(drdy_isr);
}

void loop1() {
    if (drdy_ready) {
        drdy_ready = false;
        SampleRecord rec = sampler.tick();
        pushSample(rec);
    }
}
