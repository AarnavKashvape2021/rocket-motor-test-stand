// teensy_firmware.ino — ARROW Motor Test Stand firmware for Teensy 4.1.
// Target: Teensy 4.1 (iMXRT1062, 600 MHz Cortex-M7), Teensyduino >= 1.57
//
// Single-core ISR-driven architecture:
//   ISR: ADS1262 DRDY falling edge sets drdy_ready flag (< 1 µs)
//   loop(): checks flag, calls sampler.tick() (~50 µs SPI read), queues sample,
//           drains queue to send PKT_DATA over Serial3 → ESP32-CAM WiFi bridge,
//           runs state machine, logs to QSPI flash, feeds watchdog.
//
// WiFi comms: Serial3 (pins 14/15) at 921600 baud to ESP32-CAM.
// ESP32-CAM bridges packets transparently to desktop via WiFi TCP (port 8888).
// BT_CONN_PIN (pin 16) driven by ESP32-CAM: HIGH=TCP client connected, LOW=disconnected.
//
// Debug: connect USB to Teensy; open serial monitor at any baud rate.
//   [ARROW] = Teensy log lines
//   [ADC]   = ADS1262 init log lines (from sampler.cpp)
//   [ESP]   = ESP32 debug lines forwarded over UART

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
static BTComms       bt;
static StateMachine* sm = nullptr;
static ThermalSensors thermals;

void setup() {
    ignition.begin();  // Drive MOSFET gate LOW immediately — must be first

    Serial.begin(115200);
    // USB Serial on Teensy is always full-speed regardless of baud; give it a moment
    delay(200);
    Serial.println("\n[ARROW] ===== firmware start =====");

    Serial.println("[ARROW] leds begin");
    leds.begin();

    Serial.println("[ARROW] self-test (R→G→B→all+beep)...");
    leds.selfTest();
    Serial.println("[ARROW] self-test done");

    analogReadResolution(12);

    Serial.println("[ARROW] comms begin (Serial3 @ 921600)");
    bt.begin();

    Serial.println("[ARROW] state machine init");
    sm = new StateMachine(bt, ignition, leds);

    Serial.print("[ARROW] flash logger begin... ");
    if (!logger.begin()) {
        Serial.println("FAIL (no QSPI flash or mount error)");
        // Non-fatal: continue without logging
    } else {
        Serial.println("OK");
    }

    Serial.println("[ARROW] thermal sensors begin...");
    thermals.begin();  // prints [THERM] lines; non-fatal on MLX absence

    Serial.println("[ARROW] sampler begin...");
    sampler.begin();  // prints [ADC] lines itself

    Serial.println("[ARROW] enabling DRDY IRQ");
    adc.enableDrdyIrq(drdy_isr);

    Serial.println("[ARROW] arming watchdog (last step)");
    initWatchdog();

    Serial.println("[ARROW] entering loop()");
}

void loop() {
    // Forward any ESP32 debug lines regardless of connection state
    bt.tick();

    static uint32_t lastStatusMs  = 0;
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
            // Temperature (°C) already in rec.filtered — feed into thermal snapshot
            thermals.updateThermistor(rec.filtered);
        } else {
            uint8_t payload[15];
            memcpy(payload + 0, &rec.timestamp_us, 4);
            memcpy(payload + 4, &rec.raw,          4);
            memcpy(payload + 8, &rec.filtered,     4);
            payload[12] = sm->state;
            payload[13] = rec.channel;
            payload[14] = rec.status;
            bt.sendPacket(PKT_DATA, payload, 15);
        }
        logger.logSample(rec);
    }

    uint32_t now = millis();

    if (now - lastStatusMs >= 500) {
        sm->sendStatus();
        lastStatusMs = now;
    }

    // Read thermal sensors at 4 Hz and send PKT_THERMAL
    if (now - lastThermalMs >= THERMAL_INTERVAL_MS) {
        ThermalRecord t = thermals.read();
        uint8_t tpayload[12];
        memcpy(tpayload + 0, &t.mlx_object_c,  4);
        memcpy(tpayload + 4, &t.mlx_ambient_c, 4);
        memcpy(tpayload + 8, &t.thermistor_c,  4);
        bt.sendPacket(PKT_THERMAL, tpayload, 12);
        lastThermalMs = now;
    }

    if (sm->state == STATE_FIRING && prevState != STATE_FIRING) {
        logger.logEvent("IGNITION", micros());
        Serial.println("[ARROW] STATE → FIRING");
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
        Serial.print(drdyCount);
        Serial.print("  connected=");
        Serial.println(bt.isConnected() ? "yes" : "no");
        drdyCount    = 0;
        lastDebugMs  = now;
    }

    feedWatchdog();
}
