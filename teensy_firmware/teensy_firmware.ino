// teensy_firmware.ino — ARROW Motor Test Stand firmware for Teensy 4.1 (standalone mode).
// Target: Teensy 4.1 (iMXRT1062, 600 MHz Cortex-M7), Teensyduino >= 1.57
//
// Standalone button-triggered ignition sequence (no wireless comms):
//   Press BUTTON_PIN (pin 7) → 30 s countdown begins (red LED 2 Hz blink)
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
static volatile bool     drdy_ready = false;
static volatile uint32_t isr_count  = 0;  // diagnostic: raw ISR fires, independent of loop() processing
static void drdy_isr() { drdy_ready = true; isr_count++; }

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

    // Blue LED on during remaining init (SD, ADC zero-cal, etc.) to show system is alive
    digitalWrite(LED_BLUE_PIN, HIGH);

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
    static uint8_t  prevState           = STATE_IDLE;
    static uint32_t lastDebugMs         = 0;
    static uint32_t drdyCount           = 0;
    static uint32_t lastThermalMs       = 0;
    static uint32_t lastThermistorMs    = 0;
    static uint16_t postburnDecimate    = 0;
    static uint32_t lcErrCount          = 0;  // diagnostic: LC reads that came back zeroed (readData() timeout)
    static uint32_t drainUs             = 0;  // diagnostic: time spent draining the sample queue (mostly SD I/O)
    static uint32_t tickUs              = 0;  // diagnostic: time spent in the drdy_ready-triggered tick() block
    static uint32_t extClkCount         = 0;  // diagnostic: valid samples where STATUS.EXTCLK bit was set

    // Service DRDY — time-critical, handled first
    if (drdy_ready) {
        drdy_ready = false;
        drdyCount++;
        uint32_t t0 = micros();
        SampleRecord rec = sampler.tick();
        pushSample(rec);
        tickUs += micros() - t0;
    }

    uint32_t drainT0 = micros();
    SampleRecord rec;
    while (popSample(rec)) {
        // Heuristic: on a readData() timeout, tick() zeroes raw/status/filtered together —
        // real LC data essentially never lands on that exact combination.
        bool looksLikeError = (rec.channel == CH_LOADCELL && rec.raw == 0 && rec.status == 0);
        if (looksLikeError) {
            lcErrCount++;
        } else if (rec.status & 0x20) {
            // STATUS bit 5 (EXTCLK): 1 = ADC thinks it's running on an external clock.
            // If this is ever set on a board with no external clock wired, the ADC may
            // be misdetecting noise on XTAL1 as a clock source, silently changing its timebase.
            extClkCount++;
        }
        if (sm->state == STATE_POSTBURN) {
            // Decimate post-burn to ~200 SPS/channel — still detailed enough for graphs
            if (++postburnDecimate >= POSTBURN_DECIMATE) {
                postburnDecimate = 0;
                logger.logSample(rec);
            }
        } else {
            logger.logSample(rec);
        }
    }
    drainUs += micros() - drainT0;

    uint32_t now = millis();

    // MLX90614 at 4 Hz — runs in all states including FIRING.
    // I2C read (~1-2 ms) causes ~14 missed DRDY pulses at 7200 SPS (0.2% loss); acceptable.
    if (now - lastThermalMs >= THERMAL_INTERVAL_MS) {
        thermals.read();
        lastThermalMs = now;
    }

    // NTC thermistor at 1 Hz — never during FIRING (readThermistorOnce() blocks
    // and fully pauses LC sampling while switching MUX/gain, which would
    // corrupt the burst capture). lastThermistorMs is set AFTER the call
    // returns, not before, so THERMISTOR_POLL_INTERVAL_MS is the guaranteed
    // LC-only gap between polls rather than being absorbed by the call itself.
    if (sm->state != STATE_FIRING && now - lastThermistorMs >= THERMISTOR_POLL_INTERVAL_MS) {
        ThermistorSample ts = sampler.readThermistorOnce();
        lastThermistorMs = millis();
        if (ts.ok) {
            thermals.updateThermistor(ts.tempC);
            SampleRecord trec;
            trec.channel      = CH_THERMISTOR;
            trec.timestamp_us = micros();
            trec.raw          = ts.raw;
            trec.filtered     = ts.tempC;
            trec.status       = 0;
            trec.clip_flag    = false;
            trec.pga_clip     = false;
            logger.logSample(trec);
        }
    }

    if (sm->state == STATE_FIRING && prevState != STATE_FIRING) {
        // Entry: LC-only burst at 7200 SPS for 7 s (SG bypassed — broken wires)
        sampler.lockChannel(CH_LOADCELL);
        logger.logEvent("IGNITION", micros());
        logger.beginBurst();
        postburnDecimate = 0;
        Serial.println("[ARROW] STATE → FIRING — LC burst (7200 SPS, 7 s)");
    }
    if (prevState == STATE_FIRING && sm->state == STATE_POSTBURN) {
        // Burst capture done: resume continuous LC sampling, flush 7 s of burst data to SD
        sampler.unlockChannel();
        logger.endBurst();  // ~200-400 ms blocking SD write — some post-burn samples may queue
        logger.logEvent("POSTBURN_START", micros());
        postburnDecimate = 0;
        Serial.println("[ARROW] burst flushed — post-burn monitoring started (20 s, ~200 SPS LC)");
    }
    if (prevState == STATE_POSTBURN && sm->state == STATE_IDLE) {
        logger.logEvent("POSTBURN_END", micros());
        Serial.println("[ARROW] post-burn complete — idle");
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
        Serial.print("  lcErr/5s=");
        Serial.print(lcErrCount);
        Serial.print("  fullReset/5s=");
        Serial.print(adc.consumeResetCount());
        Serial.print("  tickMs/5s=");
        Serial.print(tickUs / 1000);
        Serial.print("  drainMs/5s=");
        Serial.print(drainUs / 1000);
        Serial.print("  isr/5s=");
        Serial.print(isr_count);
        Serial.print("  extClk/5s=");
        Serial.println(extClkCount);
        drdyCount   = 0;
        lcErrCount  = 0;
        tickUs      = 0;
        drainUs     = 0;
        isr_count   = 0;
        extClkCount = 0;
        lastDebugMs = now;
    }

    feedWatchdog();
}
