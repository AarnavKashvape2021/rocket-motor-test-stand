// teensy_firmware.ino — ARROW Motor Test Stand firmware for Teensy 4.1 (standalone mode).
// Target: Teensy 4.1 (iMXRT1062, 600 MHz Cortex-M7), Teensyduino >= 1.57
//
// Standalone button-triggered ignition sequence (no wireless comms):
//   Press BUTTON_PIN (pin 7) → 20 s countdown begins (red LED 2 Hz blink)
//   Last 5 s → red LED solid + buzzer continuous
//   At t=0 → MOSFET fires for DEFAULT_FIRE_PULSE_MS (2000 ms), then returns to idle
//   Press again during countdown or warning → cancel and return to idle
//
// ADC: ADS1262 DRDY falling edge ISR sets drdy_ready flag.
//   loop(): checks flag, calls sampler.tick(), queues sample, drains queue to SD logger,
//           runs state machine, feeds watchdog.
//
// Debug: connect USB to Teensy; open serial monitor at any baud rate.
//   [ARROW] = Teensy log lines
//   [ADC]   = ADS1262 init log lines (from sampler.cpp)

#include <Arduino.h>

#include "config.h"
#include "crc16.h"
#include "ads1262.h"
#include "sampler.h"
#include "sd_logger.h"
#include "ignition.h"
#include "leds.h"
#include "watchdog.h"
#include "state_machine.h"
#include "sensors.h"

// ── Sample ring buffer ────────────────────────────────────────────────────
static SampleRecord s_buf[QUEUE_DEPTH];
static uint16_t     s_head = 0, s_tail = 0;

static bool pushSample(const SampleRecord& r) {
    uint16_t next = (s_head + 1) % QUEUE_DEPTH;
    if (next == s_tail) return false;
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
static ADS1262       adc(0, SPI_CS_PIN, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN);
static Sampler       sampler(adc);
SDLogger             logger;
static Ignition      ignition;
static LEDs          leds;
static StateMachine* sm = nullptr;
static ThermalSensors thermals;

void setup() {
    ignition.begin();  // Drive MOSFET gate LOW immediately — must be first

    Serial.begin(115200);
    delay(200);
    Serial.println("\n[ARROW] ===== firmware start =====");

    Serial.println("[ARROW] leds begin");
    leds.begin();

    Serial.println("[ARROW] self-test (R→G→B→all+beep)...");
    leds.selfTest();
    Serial.println("[ARROW] self-test done");

    analogReadResolution(12);

    pinMode(BUTTON_PIN, INPUT_PULLUP);
    Serial.println("[ARROW] button input configured (pin 7, INPUT_PULLUP)");

    Serial.println("[ARROW] state machine init");
    sm = new StateMachine(ignition, leds);

    Serial.print("[ARROW] SD logger begin... ");
    if (!logger.begin()) {
        Serial.println("FAIL (no SD card or mount error)");
        // Non-fatal: continue without logging
    } else {
        Serial.println("OK");
    }

    Serial.println("[ARROW] thermal sensors begin...");
    thermals.begin();

    Serial.println("[ARROW] sampler begin...");
    sampler.begin();

    Serial.println("[ARROW] enabling DRDY IRQ");
    adc.enableDrdyIrq(drdy_isr);

    Serial.println("[ARROW] arming watchdog (last step)");
    initWatchdog();

    Serial.println("[ARROW] entering loop()");
    Serial.println("[ARROW] press button on pin 7 to start ignition countdown");
}

void loop() {
    static uint8_t  prevState     = STATE_IDLE;
    static uint32_t lastDebugMs   = 0;
    static uint32_t drdyCount     = 0;
    static uint32_t lastThermalMs = 0;

    // Service DRDY — time-critical, handled first
    if (drdy_ready) {
        drdy_ready = false;
        drdyCount++;
        SampleRecord rec = sampler.tick();
        pushSample(rec);
    }

    SampleRecord rec;
    while (popSample(rec)) {
        if (rec.channel == CH_THERMISTOR) {
            thermals.updateThermistor(rec.filtered);
        }
        logger.logSample(rec);
    }

    uint32_t now = millis();

    // Read thermal sensors at 4 Hz (MLX90614 via I2C) — skipped during firing to avoid I2C latency
    if (sm->state != STATE_FIRING && now - lastThermalMs >= THERMAL_INTERVAL_MS) {
        thermals.read();
        lastThermalMs = now;
    }

    if (sm->state == STATE_FIRING && prevState != STATE_FIRING) {
        // MOSFET just turned on: lock to load cell at 7200 SPS, switch to RAM burst capture
        sampler.lockChannel(CH_LOADCELL);
        logger.logEvent("IGNITION", micros());
        logger.beginBurst();
        Serial.println("[ARROW] STATE → FIRING — burst capture active (7200 SPS, LC only)");
    }
    if (prevState == STATE_FIRING && sm->state != STATE_FIRING) {
        // Fire pulse complete: resume 3-channel rotation, flush burst buffer to SD
        sampler.unlockChannel();
        logger.endBurst();
        Serial.println("[ARROW] burst capture flushed to SD");
    }
    if (sm->state != prevState) {
        Serial.print("[ARROW] state change: ");
        Serial.print(prevState);
        Serial.print(" → ");
        Serial.println(sm->state);
    }
    prevState = sm->state;

    SampleRecord latest;
    bool hasLatest = peekLatest(latest);
    sm->update(hasLatest, hasLatest ? latest.raw : 0);

    // Periodic health report every 5 s
    if (now - lastDebugMs >= 5000) {
        Serial.print("[ARROW] alive — state=");
        Serial.print(sm->state);
        Serial.print("  drdy/5s=");
        Serial.println(drdyCount);
        drdyCount   = 0;
        lastDebugMs = now;
    }

    feedWatchdog();
}
