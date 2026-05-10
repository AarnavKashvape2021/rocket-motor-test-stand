// pico_firmware_arduino.ino — ORBIT Motor Test Stand firmware entry point.
// Target: Raspberry Pi Pico 2W (RP2350), Earle Philhower arduino-pico core ≥ 4.x
//
// Dual-core architecture (mirrors main.py):
//   Core 0 (setup/loop):  state machine, BT comms, safety, PKT_DATA send
//   Core 1 (setup1/loop1): ADS1262 continuous read, pushes samples to ring buffer
//
// Required Arduino libraries (install via Library Manager):
//   - ArduinoJson  v7.x  (Benoit Blanchon)
//   - LittleFS     (built-in to Earle Philhower arduino-pico core)
//   - SerialBT     (built-in to Earle Philhower arduino-pico core — Pico 2W only)
//
// Board: "Raspberry Pi Pico 2W" (Tools → Board)
// Flash filesystem: LittleFS (Tools → Flash Size → "2MB (Sketch: 1MB, FS: 1MB)")

#include <Arduino.h>
#include <pico/mutex.h>

#include "config.h"
#include "crc16.h"
#include "ads1262.h"
#include "ignition.h"
#include "leds.h"
#include "watchdog.h"
#include "comms.h"
#include "calibration.h"
#include "state_machine.h"

// ── Inter-core ring buffer ─────────────────────────────────────────────────
// Core 1 appends; Core 0 drains. Protected by a pico-sdk mutex.
// Hardware FIFO (8 entries) is far too shallow for QUEUE_DEPTH=512.

struct Sample {
    uint32_t timestamp_us;
    int32_t  raw_counts;
};

static Sample     s_buf[QUEUE_DEPTH];
static uint16_t   s_head  = 0;   // Core 1 writes here
static uint16_t   s_tail  = 0;   // Core 0 reads here
static mutex_t    s_mutex;

static bool pushSample(uint32_t ts, int32_t raw) {
    mutex_enter_blocking(&s_mutex);
    uint16_t next = (s_head + 1) % QUEUE_DEPTH;
    bool ok = false;
    if (next != s_tail) {
        s_buf[s_head] = {ts, raw};
        s_head = next;
        ok = true;
    }
    mutex_exit(&s_mutex);
    return ok;
}

static bool popSample(Sample& out) {
    mutex_enter_blocking(&s_mutex);
    bool ok = false;
    if (s_head != s_tail) {
        out    = s_buf[s_tail];
        s_tail = (s_tail + 1) % QUEUE_DEPTH;
        ok     = true;
    }
    mutex_exit(&s_mutex);
    return ok;
}

// Peek at the newest sample without removing it (used to pass latest raw to SM)
static bool peekLatestSample(Sample& out) {
    mutex_enter_blocking(&s_mutex);
    bool ok = false;
    if (s_head != s_tail) {
        uint16_t latest = (s_head == 0) ? (QUEUE_DEPTH - 1) : (s_head - 1);
        out = s_buf[latest];
        ok  = true;
    }
    mutex_exit(&s_mutex);
    return ok;
}

// ── Subsystem instances (Core 0 owns all except the ADS instance) ──────────
static Ignition    ignition;
static LEDs        leds;
static BTComms     bt;
static StateMachine* sm = nullptr;

// ADS1262 declared globally so Core 1 can use it from setup1()/loop1().
// begin() is called from setup1() to ensure SPI is configured on Core 1's context.
static ADS1262 adc(0, SPI_CS_PIN, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN);

// ── Core 0 ────────────────────────────────────────────────────────────────

void setup() {
    // Hardware watchdog first — if anything hangs, the MCU resets safely.
    // Gate pull-down ensures MOSFET stays LOW on reset.
    initWatchdog();

    // Ignition MUST be the first peripheral init — sets gate LOW.
    ignition.begin();

    leds.begin();

    // 12-bit ADC resolution for continuity thresholds (no >>4 shift needed)
    analogReadResolution(12);

    bt.begin();

    // State machine is heap-allocated to avoid static-init order issues
    sm = new StateMachine(bt, ignition, leds);

    // Initialise inter-core mutex before Core 1 starts
    mutex_init(&s_mutex);
}

void loop() {
    static uint32_t lastStatusMs   = 0;
    constexpr uint32_t STATUS_INTERVAL_MS = 500;

    // ── Drain sample queue and send PKT_DATA for each sample ──────────────
    // Wire format: [timestamp_us:uint32 LE][raw_adc:int32 LE][state:uint8]
    Sample s;
    while (popSample(s)) {
        uint8_t payload[9];
        // timestamp_us — uint32 LE
        payload[0] = (uint8_t)(s.timestamp_us & 0xFF);
        payload[1] = (uint8_t)((s.timestamp_us >> 8)  & 0xFF);
        payload[2] = (uint8_t)((s.timestamp_us >> 16) & 0xFF);
        payload[3] = (uint8_t)((s.timestamp_us >> 24) & 0xFF);
        // raw_adc — int32 LE
        uint32_t raw = (uint32_t)s.raw_counts;
        payload[4] = (uint8_t)(raw & 0xFF);
        payload[5] = (uint8_t)((raw >> 8)  & 0xFF);
        payload[6] = (uint8_t)((raw >> 16) & 0xFF);
        payload[7] = (uint8_t)((raw >> 24) & 0xFF);
        // state byte
        payload[8] = sm->state;
        bt.sendPacket(PKT_DATA, payload, 9);
    }

    // ── Send PKT_STATUS heartbeat every 500 ms ─────────────────────────────
    uint32_t now = millis();
    if (now - lastStatusMs >= STATUS_INTERVAL_MS) {
        sm->sendStatus();
        lastStatusMs = now;
    }

    // ── Update state machine (peek latest raw for tare in future) ─────────
    Sample latest;
    bool hasLatest = peekLatestSample(latest);
    sm->update(hasLatest, hasLatest ? latest.raw_counts : 0);

    // ── Feed watchdog (also called inside sm->update(), but belt-and-suspenders)
    feedWatchdog();

    delay(10);  // 10 ms idle — matches MicroPython time.sleep_ms(10)
}

// ── Core 1 ────────────────────────────────────────────────────────────────
// Core 1 runs independently. It initialises the ADS1262 and continuously
// reads samples, pushing them into the ring buffer. It never touches BT/state.

void setup1() {
    // Small delay to let Core 0 finish its setup (mutex_init) first
    delay(200);
    adc.begin();
    adc.startContinuous();
}

void loop1() {
    int32_t raw = adc.readData();
    if (adc.hasError()) {
        adc.clearError();
        return;  // CRC mismatch or DRDY timeout — discard and retry
    }
    pushSample(micros(), raw);
    // No delay needed: readData() blocks on DRDY, which paces at the configured SPS
}
