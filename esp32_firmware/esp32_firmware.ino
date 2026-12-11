// esp32_firmware.ino — ARROW Motor Test Stand firmware for ESP32 DevKit v1 (standalone).
// Target: ESP32-WROOM-32, Arduino-ESP32 core 3.x
// FQBN:   esp32:esp32:esp32doit-devkit-v1
//
// Hardware: TEST STAND DAQ (ESP32) PCB rev A. Every pin is in config.h.
//
// Standalone ignition sequence, commanded over USB serial (the PCB has no button):
//   FIRE (arm key ON, bus >= 9 V, continuity) -> 30 s countdown (red LED 2 Hz blink)
//   Last 5 s  -> red LED solid + continuous buzzer
//   At t=0    -> the gates that had continuity fire for DEFAULT_FIRE_PULSE_MS (2 s)
//   Any serial input, or the arm key going OFF, aborts the countdown or cuts the pulse
//   (see state_machine.h).
//
// SENSING: one load cell on the ADS1262 differential pair AIN2(+)/AIN3(-), PGA gain 32,
// 4800 SPS through the sinc4 filter, ratiometric to the external +5VA reference on
// AIN0/AIN1. The PCB also wires a strain bridge, a pressure transducer and an NTC
// (config.h); they are not sampled yet. The ESP32's own ADC reads the arm key / pyro bus,
// the battery and igniter continuity (pyro_sense.h).
//
// ==============================================================================
// WHY THIS IS THREE TASKS ACROSS TWO CORES
// ==============================================================================
// The Teensy did everything in one loop() and buffered the whole 7 s burn in a 453 KB
// OCRAM buffer. Neither is possible here: the WROOM-32 has ~320 KB of DRAM total, so
// the burn has to stream to the card while it happens, and streaming to a card that
// can stall for 250 ms cannot share a thread with ignition timing.
//
//   Core 0  adcTask    prio 24  Busy-polls DRDY, reads the ADS1262, packs samples into
//                               4096 B frames. Owns core 0 outright — nothing else runs
//                               there, so a sample is never late because of other work.
//
//   Core 1  stateTask  prio 5   Serial commands, arm/continuity sense, state machine,
//                               ignition timing, LEDs. 2 ms tick. Deliberately ABOVE the
//                               SD task: a card stall must never delay the fire pulse or
//                               an abort.
//
//   Core 1  sdTask     prio 3   Drains the frame ring to the card. Allowed to block.
//
//   Core 1  loop()     prio 1   5 s serial heartbeat. Lowest priority, purely diagnostic.
//
// A 128 KB lock-free ring (frame_ring.h) sits between adcTask and sdTask and absorbs
// ~0.85 s of SD stall. The ignition pulse cutoff does not depend on any of this — it is
// a hardware esp_timer (see ignition.h).
//
// Debug: USB serial at 115200.
//   [ARROW] firmware   [ADC] ADS1262 init/tare   [SD] card + logging   [WDT] watchdog
// ==============================================================================

#include <Arduino.h>
#include <SPI.h>
#include "esp_bt.h"

#include "config.h"
#include "burst_format.h"
#include "frame_ring.h"
#include "shared_state.h"
#include "ads1262.h"
#include "sd_logger.h"
#include "ignition.h"
#include "leds.h"
#include "watchdog.h"
#include "state_machine.h"
#include "calibration.h"
#include "pyro_sense.h"

// Wall-clock span of one full frame. Used to decide whether a frame overlaps the
// burst window; see shared_state.h for why routing is by timestamp, not by state.
static constexpr uint32_t FRAME_SPAN_US =
    (uint32_t)((uint64_t)SAMPLES_PER_FRAME * 1000000ULL / ADS_DATA_RATE_SPS);

// ── Subsystems ────────────────────────────────────────────────────────────
static SPIClass      adsSpi(VSPI);
static ADS1262       adc(adsSpi, ADS_CS_PIN, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN);
static FrameRing     ring;          // buffer is heap-allocated in setup() — see frame_ring.h
static SDLogger      logger;
static Ignition      ignition;
static LEDs          leds;
static PyroSense     sense;
static StateMachine* sm  = nullptr;
static Calibration   cal = {0, DEFAULT_N_PER_COUNT};

static TaskHandle_t  h_adc   = nullptr;
static TaskHandle_t  h_sd    = nullptr;
static TaskHandle_t  h_state = nullptr;

// ── Boot tare ─────────────────────────────────────────────────────────────
// Iterative zeroing at 400 SPS: repeat until two consecutive averages agree within
// TARE_STABLE_COUNTS, then use their mean. Zeroes whatever load is on the cell, so the stand does
// not need to be unloaded first. Runs entirely before the ADC task exists, so it has
// exclusive use of the SPI bus and cannot disturb a live capture.
static int32_t bootTare() {
    adc.stopContinuous();
    delay(100);
    adc.setDataRate(DR_TARE);
    delay(100);
    adc.startContinuous();
    delay(2000);  // full settle per ADS1262 datasheet + data rate change transient

    int32_t prev = 0;
    int32_t zero = 0;

    for (uint8_t iter = 0; iter < TARE_MAX_ITER; iter++) {
        int64_t  total = 0;
        uint16_t ok = 0, err = 0;

        for (uint16_t i = 0; i < ZERO_SAMPLE_COUNT; i++) {
            AdcSample s = adc.readData(TARE_DRDY_TIMEOUT_US);
            if (!s.error) { total += s.raw; ok++; } else { err++; }
        }

        zero = (ok > 0) ? (int32_t)(total / (int64_t)ok) : 0;
        const int32_t delta = (zero > prev) ? (zero - prev) : (prev - zero);

        Serial.printf("[ADC] tare %u/%u: zero=%ld  delta=%ld  ok=%u  err=%u\n",
                      (unsigned)(iter + 1), (unsigned)TARE_MAX_ITER,
                      (long)zero, (long)delta, ok, err);

        if (ok == 0) {
            // Every read in this pass timed out. Retrying is pointless and expensive:
            // 200 samples at a 50 ms timeout is 10 s per pass, so running the full
            // TARE_MAX_ITER would hang boot for a hundred seconds with nothing to show
            // for it. Bail out with a zero offset and let the heartbeat expose the fault.
            Serial.println("[ADC] !! tare aborted — no conversions completed. "
                           "Check DRDY wiring and that the ADC is converting.");
            break;
        }

        if (iter > 0 && delta <= TARE_STABLE_COUNTS) {
            // Two passes agree, so their mean has twice the samples behind it.
            zero = (int32_t)(((int64_t)zero + (int64_t)prev) / 2);
            Serial.printf("[ADC] tare stable: passes agree within %ld counts, zero=%ld\n",
                          (long)TARE_STABLE_COUNTS, (long)zero);
            break;
        }
        if (iter + 1 == TARE_MAX_ITER) {
            Serial.printf("[ADC] !! tare did not settle in %u passes (last delta %ld counts): "
                          "was the stand touched? Using the last pass.\n",
                          (unsigned)TARE_MAX_ITER, (long)delta);
        }
        prev = zero;
        delay(100);
    }

    adc.setDataRate(DR_OPERATIONAL);
    delay(50);
    return zero;
}

// ── Core 0: ADC acquisition ───────────────────────────────────────────────
static void adcTask(void*) {
    watchdogAddCurrentTask();

    // Take the SPI bus and hold it for the lifetime of the task. Nothing else may
    // touch VSPI from here on — that is what lets every read skip the bus mutex.
    adc.beginStream();

    BurstFrame* f   = ring.writeSlot();
    uint16_t    n   = 0;
    uint32_t    seq = 0;
    // frameFlags accumulates continuously and is only cleared when a frame is
    // published — never when one starts. A DRDY miss that happens between frames
    // therefore carries into the next frame rather than being overwritten by the
    // first sample, which is exactly the window where a miss is most likely.
    uint16_t    frameFlags = 0;
    uint32_t    frameT0   = 0;
    bool        gapBefore = false;
    uint8_t     consecTimeouts = 0;
    uint16_t    clipsThisFrame = 0;
    uint16_t    refAlmsThisFrame = 0;
    uint32_t    feedCounter    = 0;

    for (;;) {
        if (!adc.waitDrdy(ADS_DRDY_TIMEOUT_US)) {
            g_drdyTimeouts.fetch_add(1, std::memory_order_relaxed);
            frameFlags |= BURST_FLAG_DRDY_MISS;
            // A single miss is jitter — the ADC keeps converting on its own in
            // continuous mode, so let the next DRDY recover naturally. Only a run of
            // consecutive misses is a real hang worth the disturbance of a reset.
            if (++consecTimeouts >= RESET_AFTER_N_TIMEOUTS) {
                adc.recover();
                consecTimeouts = 0;
            }
            feedWatchdog();
            continue;
        }
        consecTimeouts = 0;

        // Stamp at DRDY assertion rather than after the transfer, so the frame's
        // timestamp refers to when the conversion completed, not when we read it.
        const uint32_t tNow = micros();

        int32_t raw;
        uint8_t status;
        adc.readStreaming(raw, status);

        if (n == 0) {
            frameT0 = tNow;
            if (gapBefore) {
                frameFlags |= BURST_FLAG_GAP_BEFORE;
                gapBefore = false;
            }
            clipsThisFrame = 0;
            refAlmsThisFrame = 0;
        }

        // PGA alarms (STATUS bits 3:1): an input near a rail. At gain 32 the cell cannot
        // cause that, so it means an open or shorted signal wire (see config.h).
        if (status & STATUS_PGA_ALM_MASK) {
            frameFlags |= BURST_FLAG_PGA_CLIP;
            clipsThisFrame++;
        }
        // Reference alarm (bit 4): VREF below ~0.4 V. With the AVDD/AVSS reference a
        // working stand never sets it, so a count means bad framing or a collapsed analog
        // supply — either way the frame is invalid. Kept as its own counter for that.
        if (status & STATUS_REF_ALM) {
            frameFlags |= BURST_FLAG_REF_ALM;
            refAlmsThisFrame++;
        }

        f->samples[n++] = raw;

        if (n >= SAMPLES_PER_FRAME) {
            f->magic = BURST_MAGIC;
            f->seq   = seq;
            f->t_us  = frameT0;
            f->count = n;
            f->flags = frameFlags;
            frameFlags = 0;

            // publish() never blocks. If the ring is full the frame is discarded and
            // the same slot is refilled; seq still advances, so the gap is visible in
            // the file rather than silently splicing two moments together.
            if (!ring.publish()) gapBefore = true;

            seq++;
            n = 0;
            f = ring.writeSlot();

            // Counters are published per frame, not per sample: at full rate a
            // per-sample atomic RMW would be thousands of bus-locked operations a second for
            // numbers only read once every 5 seconds.
            g_sampleCount.fetch_add(SAMPLES_PER_FRAME, std::memory_order_relaxed);
            if (clipsThisFrame) {
                g_pgaClipCount.fetch_add(clipsThisFrame, std::memory_order_relaxed);
            }
            if (refAlmsThisFrame) {
                g_refAlmCount.fetch_add(refAlmsThisFrame, std::memory_order_relaxed);
            }
        }

        // ~213 ms between feeds at 4800 SPS; the watchdog window is 8 s.
        if (++feedCounter >= 1024) { feedCounter = 0; feedWatchdog(); }
    }
}

// ── Core 1: SD streaming ──────────────────────────────────────────────────
static void sdTask(void*) {
    // Deliberately NOT watchdog-subscribed. A card that wedges mid-burn should cost
    // log data, not reset a live test stand — the gates are owned by stateTask and the
    // esp_timer cutoff, neither of which depends on this task making progress.
    uint8_t  prevState  = g_state.load(std::memory_order_acquire);
    uint32_t lastFlushMs = millis();
    uint32_t lastPulseCutUs = 0;

    for (;;) {
        const uint8_t st = g_state.load(std::memory_order_acquire);

        // An abort that cut the ignition pulse is not a state change (FIRING continues so
        // the capture completes), so it is logged from its own timestamp.
        const uint32_t cutUs = g_pulseCutUs.load(std::memory_order_acquire);
        if (cutUs != 0 && cutUs != lastPulseCutUs) {
            logger.logEvent("PULSE_CUT", cutUs);
            lastPulseCutUs = cutUs;
        }

        if (st != prevState) {
            switch (st) {
                case STATE_COUNTDOWN:
                    logger.logEvent("COUNTDOWN_START", micros());
                    break;
                case STATE_WARNING:
                    logger.logEvent("WARNING", micros());
                    break;
                case STATE_FIRING:
                    // Exact ignition instant, taken by stateTask at the moment the
                    // gates went live — not this task's polling time.
                    logger.logEvent("IGNITION", g_fireStartUs.load(std::memory_order_relaxed));
                    break;
                case STATE_POSTBURN:
                    logger.logEvent("POSTBURN_START", micros());
                    break;
                case STATE_IDLE:
                    logger.logEvent(prevState == STATE_POSTBURN ? "POSTBURN_END" : "CANCELLED",
                                    micros());
                    break;
                default:
                    break;
            }
            prevState = st;
        }

        BurstFrame* f = ring.readSlot();
        if (f == nullptr) {
            // Nothing queued. Strand nothing in the text buffer for long — a power cut
            // between rows should cost at most a couple of seconds of idle data.
            const uint32_t now = millis();
            if (now - lastFlushMs >= 2000) {
                logger.flushCsv();
                lastFlushMs = now;
            }
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }

        // Route by timestamp overlap with the capture window, so the frame containing
        // the ignition transient always lands in the full-rate file.
        if (g_burstPending.load(std::memory_order_acquire)) {
            const uint32_t start = g_fireStartUs.load(std::memory_order_relaxed);
            const uint32_t end   = g_fireEndUs.load(std::memory_order_relaxed);

            // Signed differences so the comparison stays correct across the ~71 minute
            // wrap of micros().
            const bool afterWindow = ((int32_t)(f->t_us - end) > 0);
            const bool reachedStart = ((int32_t)(f->t_us + FRAME_SPAN_US - start) >= 0);

            if (reachedStart && !afterWindow && !logger.isBurstMode()) {
                logger.beginBurst(start);
            }
            if (afterWindow) {
                if (logger.isBurstMode()) {
                    logger.endBurst();
                    Serial.printf("[SD] burst closed — %lu frames, %lu samples\n",
                                  (unsigned long)logger.burstFrames(),
                                  (unsigned long)logger.burstSamples());
                }
                // Cleared whether or not a burst file was ever opened, so a failed
                // beginBurst() (no card) cannot leave the window latched on forever.
                g_burstPending.store(false, std::memory_order_release);
            }
        } else if (logger.isBurstMode()) {
            // Window revoked (forceSafe or cancel) — close the file cleanly.
            logger.endBurst();
        }

        const uint16_t decimate = (st == STATE_POSTBURN) ? POSTBURN_DECIMATE : IDLE_DECIMATE;
        logger.consumeFrame(*f, decimate);

        if (f->count > 0) {
            g_latestRaw.store(f->samples[f->count - 1], std::memory_order_relaxed);
        }
        ring.release();
    }
}

// ── Core 1: state machine ─────────────────────────────────────────────────
static void stateTask(void*) {
    watchdogAddCurrentTask();
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        sm->update();
        feedWatchdog();
        vTaskDelayUntil(&last, pdMS_TO_TICKS(STATE_TICK_MS));
    }
}

// ── Fatal init failure ────────────────────────────────────────────────────
// Gates are already LOW from ignition.begin(); blink red forever and never start the
// state machine, so no FIRE command can arm a stand whose ADC is not talking.
// (The red LED runs from the battery's 5 V buck: on USB power alone it stays dark.)
static void haltWithRedBlink(const char* why) {
    Serial.printf("[ARROW] HALT: %s\n", why);
    ignition.forceSafe();
    pinMode(LED_RED_PIN, OUTPUT);
    for (;;) {
        digitalWrite(LED_RED_PIN, HIGH); delay(100);
        digitalWrite(LED_RED_PIN, LOW);  delay(100);
    }
}

void setup() {
    // SAFETY: gates LOW before anything else can throw, block, or take time.
    ignition.begin();

    Serial.begin(115200);
    delay(200);
    Serial.println("\n[ARROW] ===== ESP32 firmware start =====");

    // ignition.begin() ran before Serial existed, so report its one failure mode here.
    // Without the hardware cutoff timer a pulse would end only by the state task's
    // millis() backup, so a stand that cannot time its pulse must not run at all.
    if (!ignition.cutoffReady()) {
        haltWithRedBlink("pyro cutoff timer could not be created: refusing to run");
    }

    // No Bluetooth in this build. Releasing the BT controller's DRAM before any
    // allocation happens returns ~64 KB to the heap — real headroom for the 128 KB
    // frame ring on a chip that only has ~320 KB. Irreversible until reboot.
    esp_bt_controller_mem_release(ESP_BT_MODE_BTDM);

    // Allocate the frame ring immediately afterwards, while the heap is at its least
    // fragmented and the just-released BT region is still one contiguous block.
    if (!ring.init()) {
        haltWithRedBlink("could not allocate the frame ring — not enough internal DRAM");
    }

    leds.begin();
    Serial.println("[ARROW] self-test (R->G->B->all+beep)...");
    leds.selfTest();

    // Blue LED stays on through the rest of init (SD mount, ADC tare) as a
    // "still working" indicator — the tare alone can take several seconds.
    digitalWrite(LED_BLUE_PIN, HIGH);

    // Arm key, pyro bus, battery and continuity sense (ESP32 ADC1, no SPI involved).
    sense.begin();
    Serial.printf("[ARROW] sense: bus=%.2f V battery=%.2f V\n",
                  sense.busMv() / 1000.0f, sense.batteryMv() / 1000.0f);
    if (sense.batteryMv() < KEY_OFF_MV) {
        Serial.println("[ARROW] !! main battery (J1) reads absent. The ADS1262's analog "
                       "supply, the LEDs and the buzzer all run from it: expect the ADC "
                       "check below to fail on USB power alone.");
    }
    if (sense.busMv() >= KEY_ON_MV) {
        Serial.println("[ARROW] !! the arm key is ON at boot. The gates are held LOW, but "
                       "insert the key only when the stand is ready to fire.");
    }

    // Both of these write NVS, i.e. internal flash. They must happen here, before the
    // ADC task exists — a flash write halts the other core for milliseconds at a time.
    CalSource calSource = CalSource::Theoretical;
    cal = loadCalibration(&calSource);
    const uint32_t sessionId = nextSessionId();
    Serial.printf("[ARROW] session %lu   scale=%.6g N/count (%s)\n",
                  (unsigned long)sessionId, cal.scale,
                  calSource == CalSource::Nvs    ? "NVS" :
                  calSource == CalSource::Config ? "config.h" : "theoretical");

    Serial.print("[ARROW] SD logger begin... ");
    if (!logger.begin(sessionId, cal)) {
        // Non-fatal by design: a stand with no card should still be able to fire.
        Serial.println("FAIL — continuing WITHOUT logging");
    } else {
        Serial.println("OK");
    }

    Serial.println("[ADC] ads1262 begin...");
    adc.begin();

    Serial.print("[ADC] verifyId... ");
    if (!adc.verifyId()) {
        Serial.println("FAIL");
        haltWithRedBlink("ADS1262 not responding — is the main battery connected (it "
                         "powers the ADC's analog side)? Otherwise check U3 and its SPI lines");
    }
    Serial.println("OK");

    // System offset calibration (SYOCAL1): the ADC measures the load cell as it sits now
    // and subtracts that in hardware, so the boot zero lands near 0 counts.
    Serial.print("[ADC] system offset cal (SYOCAL1)... ");
    adc.systemOffsetCal();
    Serial.printf("OFCAL=%ld counts\n", (long)adc.offsetCalCounts());

    Serial.println("[ADC] startContinuous");
    adc.startContinuous();

    Serial.println("[ADC] taring load cell (iterative — zeroes whatever load is present)...");
    cal.offset = bootTare();
    Serial.printf("[ADC] zero offset: %ld counts\n", (long)cal.offset);
    // The logger copied cal in begin(), before the tare existed. Hand it the tared
    // calibration now, or the CSV force column and BURST sidecar record offset 0.
    logger.setCalibration(cal);

    // Register read-back gate. Every register configure() wrote must read back exactly
    // (after bootTare() restored the operational rate), or the stand refuses to run.
    // Static fire 2 fired with INTERFACE wrong — every sample shifted a byte — and only a
    // printed warning; a motor is too expensive to spend on garbage data. Halting here is
    // fail-safe: the gates are LOW, the state machine does not exist yet, so no FIRE
    // command can start a countdown, and the watchdog is not armed, so the halt persists.
    // verifyRegisters() stops conversions to read reliably, so a halt leaves the ADC
    // stopped; on success, restart and let sinc4 settle before the ADC task's first
    // DRDY wait (2 ms timeout), as bootTare() does after its rate change.
    if (adc.verifyRegisters() != 0) {
        haltWithRedBlink("ADS1262 register read-back mismatch: sample data would be invalid");
    }
    adc.startContinuous();
    delay(50);

    sm = new StateMachine(ignition, leds, sense);

    initWatchdog();
    Serial.printf("[WDT] task watchdog armed at %u s\n", (unsigned)WATCHDOG_TIMEOUT_S);

    xTaskCreatePinnedToCore(adcTask,   "adc",   ADC_TASK_STACK,   nullptr,
                            ADC_TASK_PRIO,   &h_adc,   ADC_TASK_CORE);
    xTaskCreatePinnedToCore(stateTask, "state", STATE_TASK_STACK, nullptr,
                            STATE_TASK_PRIO, &h_state, WORKER_TASK_CORE);
    xTaskCreatePinnedToCore(sdTask,    "sd",    SD_TASK_STACK,    nullptr,
                            SD_TASK_PRIO,    &h_sd,    WORKER_TASK_CORE);

    Serial.printf("[ARROW] tasks up — adc(core %d) state/sd(core %d)\n",
                  (int)ADC_TASK_CORE, (int)WORKER_TASK_CORE);
    Serial.printf("[ARROW] ring: %lu frames x %u B = %lu KB (~%lu ms of SD stall)\n",
                  (unsigned long)ring.capacity(), (unsigned)BURST_FRAME_BYTES,
                  (unsigned long)(ring.capacity() * BURST_FRAME_BYTES / 1024),
                  (unsigned long)(ring.capacity() * FRAME_SPAN_US / 1000));
    if (ring.capacity() < BURST_RING_FRAMES) {
        Serial.printf("[ARROW] !! ring fell back from %lu to %lu frames — less stall "
                      "tolerance, watch the drop counter\n",
                      (unsigned long)BURST_RING_FRAMES, (unsigned long)ring.capacity());
    }
    Serial.printf("[ARROW] free heap: %lu B\n", (unsigned long)ESP.getFreeHeap());
    Serial.println("[ARROW] type FIRE (line ending: Newline) to start the 30 s countdown. "
                   "Needs the arm key ON and igniter continuity. Any input aborts. "
                   "HELP lists the commands.");
}

void loop() {
    static uint32_t lastMs = 0;

    const uint32_t now = millis();
    if (now - lastMs >= 5000) {
        const uint32_t elapsed = now - lastMs;
        lastMs = now;

        const uint32_t samples  = g_sampleCount.exchange(0, std::memory_order_relaxed);
        const uint32_t timeouts = g_drdyTimeouts.exchange(0, std::memory_order_relaxed);
        const uint32_t clips    = g_pgaClipCount.exchange(0, std::memory_order_relaxed);
        const uint32_t refAlms  = g_refAlmCount.exchange(0, std::memory_order_relaxed);
        const uint32_t dropped  = ring.consumeDropped();
        const uint32_t bytes    = logger.consumeBytesWritten();
        const uint32_t maxWrite = logger.consumeMaxWriteUs();
        const uint32_t resets   = adc.consumeResetCount();

        // Actual achieved rate, not the configured one. The internal oscillator puts it
        // within ~2% of ADS_DATA_RATE_SPS; far off that, the ADC is not running where
        // MODE2 says it is.
        const uint32_t sps = (elapsed > 0) ? (uint32_t)((uint64_t)samples * 1000ULL / elapsed) : 0;
        const uint32_t kbps = (elapsed > 0) ? (uint32_t)((uint64_t)bytes * 1000ULL / elapsed / 1024ULL) : 0;

        Serial.printf("[ARROW] state=%u sps=%lu drdyMiss=%lu pgaClip=%lu refAlm=%lu "
                      "ring=%lu/%lu drop=%lu sd=%lukB/s maxWr=%luus adcRst=%lu "
                      "raw=%ld heap=%lu key=%s bus=%.2fV bat=%.2fV J9=%s J10=%s\n",
                      (unsigned)g_state.load(std::memory_order_relaxed),
                      (unsigned long)sps,
                      (unsigned long)timeouts,
                      (unsigned long)clips,
                      (unsigned long)refAlms,
                      (unsigned long)ring.depth(), (unsigned long)ring.capacity(),
                      (unsigned long)dropped,
                      (unsigned long)kbps,
                      (unsigned long)maxWrite,
                      (unsigned long)resets,
                      (long)g_latestRaw.load(std::memory_order_relaxed),
                      (unsigned long)ESP.getFreeHeap(),
                      sense.keyOn() ? "ON" : "OFF",
                      sense.busMv() / 1000.0f,
                      sense.batteryMv() / 1000.0f,
                      PyroSense::contName(sense.continuity(0)),
                      PyroSense::contName(sense.continuity(1)));
        if (sense.keyOn() && sense.busMv() < PYRO_LOW_WARN_MV) {
            Serial.printf("[ARROW] !! pyro bus low: %.2f V (warn below %.1f V, FIRE refused "
                          "below %.1f V)\n", sense.busMv() / 1000.0f,
                          PYRO_LOW_WARN_MV / 1000.0f, PYRO_MIN_MV / 1000.0f);
        }
    }

    delay(50);
}
