// esp32_firmware.ino — ARROW Motor Test Stand firmware, wireless main line.
// Target: ESP32-WROOM-32 (DevKit v1) on the TEST STAND DAQ PCB rev A, Arduino-ESP32 3.3.x
// FQBN:   esp32:esp32:esp32doit-devkit-v1
//
// The desktop app runs the stand over WiFi (docs/superpowers/specs/2026-12-11-arrow-
// wireless-link-design.md). Boot: gates LOW, LED/buzzer self-test, then the stand waits
// for the app (WAIT_LINK). When a client takes control, the init task runs the start-up
// checks (SD, ADC, offset cal, tare, registers, rate, sense) and the stand goes IDLE.
// ARM and FIRE come only from the app; the stand runs the countdown; from T-0 until the
// burst file is closed it is radio-silent; then it announces the capture for download.
//
// TASKS
//   core 1  adcTask    21  busy-polls DRDY, frames to the ring, per-second load-cell stats
//   core 0  stateTask  10  StandCore (all state, guards, aborts), sense, LEDs, 2 ms tick
//   core 0  comms       8  TX queue -> WebSocket, FILE_LIST / FILE_READ (link_server.cpp)
//   core 0  httpd       6  WebSocket RX -> state task inbox
//   core 0  initTask    4  start-up checks, on request; exits once the ADC runs
//   core 0  sdTask      3  ring -> SD (CSV + burst), burst CRC, tare/calibration apply
//   core 0  diagTask    1  5 s serial heartbeat
// StandCore runs only on the state task; everything else talks to it through queues.
//
// USB serial (115200): logs and a heartbeat. During ARMED/COUNTDOWN/FIRING any byte
// received aborts (or cuts the pulse): a local abort for someone at the stand.

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"

#include "config.h"
#include "burst_format.h"
#include "frame_ring.h"
#include "shared_state.h"
#include "ads1262.h"
#include "sd_logger.h"
#include "ignition.h"
#include "leds.h"
#include "watchdog.h"
#include "calibration.h"
#include "pyro_sense.h"
#include "link_server.h"
#include "firmware_hw.h"
#include "src/protocol/fields.h"
#include "src/stand/stand_core.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"   // the stand boots into FAULT SELFTEST_FAIL: run tools/make_secrets.py
#endif

using namespace arrow;
using arrow::v3::packContState;

static constexpr uint32_t FRAME_SPAN_US =
    (uint32_t)((uint64_t)SAMPLES_PER_FRAME * 1000000ULL / ADS_DATA_RATE_SPS);

static SPIClass      adsSpi(VSPI);
static ADS1262       adc(adsSpi, ADS_CS_PIN, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN);
static FrameRing     ring;
static SDLogger      logger;
static Ignition      ignition;
static LEDs          leds;
static PyroSense     sense;
static Calibration   cal = {0, DEFAULT_N_PER_COUNT};
static uint32_t      sessionId = 0;

static QueueHandle_t inbox = nullptr;
static TaskHandle_t  h_adc = nullptr, h_sd = nullptr, h_state = nullptr, h_init = nullptr, h_diag = nullptr;
static FirmwareHw*   hw = nullptr;
static stand::StandCore* core = nullptr;

static uint32_t largestBlock() {
    return (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static void postInit(uint8_t step, uint8_t result, int32_t value, int32_t value2) {
    // On the serial port too, so a start-up failure can be read even when the link drops.
    // The heap figures stay until the wireless build has passed the bench (B1-B13).
    static const char* const kResult[] = {"running", "PASS", "FAIL", "info"};
    Serial.printf("[INIT] step %u %s (value %ld, %ld) t=%lu ms heap=%lu big=%lu\n", (unsigned)step,
                  result < 4 ? kResult[result] : "?", (long)value, (long)value2, (unsigned long)millis(),
                  (unsigned long)ESP.getFreeHeap(), (unsigned long)largestBlock());
    InboxItem it = {};
    it.kind = InboxItem::INIT_STEP;
    it.a = step;
    it.b = result;
    it.c = value;
    it.d = value2;
    xQueueSend(inbox, &it, pdMS_TO_TICKS(100));
}

// ── Tare ─────────────────────────────────────────────────────────────────────
// Iterative zeroing at 400 SPS: repeat until two consecutive averages agree within
// TARE_STABLE_COUNTS, then use their mean. Runs before the ADC task is released, so it has
// the SPI bus to itself. *passes reports how many passes it took; *stable whether two agreed.
static int32_t bootTare(int32_t* passes, bool* stable) {
    adc.stopContinuous();
    delay(100);
    adc.setDataRate(DR_TARE);
    delay(100);
    adc.startContinuous();
    delay(2000);  // full settle after the data-rate change

    int32_t prev = 0, zero = 0;
    *passes = 0;
    *stable = false;
    for (uint8_t iter = 0; iter < TARE_MAX_ITER; iter++) {
        int64_t total = 0;
        uint16_t ok = 0;
        for (uint16_t i = 0; i < ZERO_SAMPLE_COUNT; i++) {
            AdcSample s = adc.readData(TARE_DRDY_TIMEOUT_US);
            if (!s.error) { total += s.raw; ok++; }
        }
        *passes = iter + 1;
        if (ok == 0) {
            Serial.println("[ADC] !! tare aborted: no conversions completed");
            break;
        }
        zero = (int32_t)(total / (int64_t)ok);
        const int32_t delta = zero > prev ? zero - prev : prev - zero;
        Serial.printf("[ADC] tare %u/%u: zero=%ld delta=%ld ok=%u\n", (unsigned)(iter + 1),
                      (unsigned)TARE_MAX_ITER, (long)zero, (long)delta, ok);
        if (iter > 0 && delta <= TARE_STABLE_COUNTS) {
            zero = (int32_t)(((int64_t)zero + (int64_t)prev) / 2);
            *stable = true;
            break;
        }
        prev = zero;
        delay(100);
    }
    adc.setDataRate(DR_OPERATIONAL);
    delay(50);
    return zero;
}

// ── Core 1: ADC acquisition ──────────────────────────────────────────────────
static void adcTask(void*) {
    // Created in setup() while the heap is still whole, then parked here (not watched, not
    // streaming) until start-up step 6 releases it. Created at step 6 instead, its stack
    // could not be allocated on the first wireless bench run (2026-12-12).
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    // Bring-up trace (2026-12-12), kept until the bench checks pass.
    Serial.printf("[ADC] task running on core %d, t=%lu ms\n", (int)xPortGetCoreID(), (unsigned long)millis());
    watchdogAddCurrentTask();
    Serial.println("[ADC] watchdog subscribed");
    adc.beginStream();                  // holds VSPI for the life of the task
    Serial.printf("[ADC] streaming, t=%lu ms\n", (unsigned long)millis());
    bool loggedSample = false, loggedMiss = false;

    BurstFrame* f = ring.writeSlot();
    uint16_t n = 0;
    uint32_t seq = 0;
    uint16_t frameFlags = 0;
    uint32_t frameT0 = 0;
    bool gapBefore = false;
    uint8_t consecTimeouts = 0;
    uint16_t clipsThisFrame = 0, refAlmsThisFrame = 0;
    uint32_t feedCounter = 0;
    // Per-second load-cell statistics (STATUS: mean, min, max, count).
    int64_t secSum = 0;
    int32_t secMin = INT32_MAX, secMax = INT32_MIN;
    uint16_t secN = 0;
    uint32_t secStartUs = micros();
    g_adcRunning.store(true, std::memory_order_release);

    for (;;) {
        if (!adc.waitDrdy(ADS_DRDY_TIMEOUT_US)) {
            if (!loggedMiss) { loggedMiss = true; Serial.printf("[ADC] first DRDY miss, t=%lu ms\n", (unsigned long)millis()); }
            g_drdyTimeouts.fetch_add(1, std::memory_order_relaxed);
            frameFlags |= BURST_FLAG_DRDY_MISS;
            if (++consecTimeouts >= RESET_AFTER_N_TIMEOUTS) {
                adc.recover();
                consecTimeouts = 0;
            }
            feedWatchdog();
            continue;
        }
        consecTimeouts = 0;
        const uint32_t tNow = micros();
        int32_t raw;
        uint8_t status;
        adc.readStreaming(raw, status);
        if (!loggedSample) { loggedSample = true; Serial.printf("[ADC] first sample %ld, t=%lu ms\n", (long)raw, (unsigned long)millis()); }

        if (n == 0) {
            frameT0 = tNow;
            if (gapBefore) { frameFlags |= BURST_FLAG_GAP_BEFORE; gapBefore = false; }
            clipsThisFrame = refAlmsThisFrame = 0;
        }
        if (status & STATUS_PGA_ALM_MASK) { frameFlags |= BURST_FLAG_PGA_CLIP; clipsThisFrame++; }
        if (status & STATUS_REF_ALM) { frameFlags |= BURST_FLAG_REF_ALM; refAlmsThisFrame++; }
        f->samples[n++] = raw;

        secSum += raw;
        if (raw < secMin) secMin = raw;
        if (raw > secMax) secMax = raw;
        if (++secN >= ADS_DATA_RATE_SPS) {
            const uint32_t span = tNow - secStartUs;
            g_lcMean.store((int32_t)(secSum / secN), std::memory_order_relaxed);
            g_lcMin.store(secMin, std::memory_order_relaxed);
            g_lcMax.store(secMax, std::memory_order_relaxed);
            g_lcN.store(secN, std::memory_order_relaxed);
            g_adcSps.store(span ? (uint16_t)((uint64_t)secN * 1000000ULL / span) : 0, std::memory_order_relaxed);
            secSum = 0;
            secMin = INT32_MAX;
            secMax = INT32_MIN;
            secN = 0;
            secStartUs = tNow;
        }

        if (n >= SAMPLES_PER_FRAME) {
            f->magic = BURST_MAGIC;
            f->seq = seq;
            f->t_us = frameT0;
            f->count = n;
            f->flags = frameFlags;
            frameFlags = 0;
            if (!ring.publish()) gapBefore = true;
            seq++;
            n = 0;
            f = ring.writeSlot();
            g_sampleTotal.fetch_add(SAMPLES_PER_FRAME, std::memory_order_relaxed);
            if (clipsThisFrame) g_pgaClipCount.fetch_add(clipsThisFrame, std::memory_order_relaxed);
            if (refAlmsThisFrame) g_refAlmCount.fetch_add(refAlmsThisFrame, std::memory_order_relaxed);
        }
        if (++feedCounter >= 1024) { feedCounter = 0; feedWatchdog(); }
    }
}

// ── Core 0: SD streaming ─────────────────────────────────────────────────────
static void logStateChange(uint8_t prev, uint8_t st) {
    switch (st) {
        case STATE_ARMED:     logger.logEvent("ARMED", micros()); break;
        case STATE_COUNTDOWN: logger.logEvent("COUNTDOWN_START", micros()); break;
        case STATE_WARNING:   logger.logEvent("WARNING", micros()); break;
        case STATE_FIRING:    logger.logEvent("IGNITION", g_fireStartUs.load(std::memory_order_relaxed)); break;
        case STATE_POSTBURN:  logger.logEvent("POSTBURN_START", micros()); break;
        case STATE_FAULT:     logger.logEvent("FAULT", micros()); break;
        case STATE_IDLE:
            logger.logEvent(prev == STATE_POSTBURN ? "POSTBURN_END" : prev == STATE_INIT ? "READY" : "ABORTED",
                            micros());
            break;
        default: break;
    }
}

static void applyCalibrationRequests() {
    // TARE and SET_CALIB land here, between frames, because this task owns the logger.
    if (g_tareRequest.exchange(false, std::memory_order_acq_rel)) {
        cal.offset = g_lcMean.load(std::memory_order_relaxed);
        logger.setCalibration(cal);
        g_tareOffset.store(cal.offset, std::memory_order_relaxed);
        logger.logEvent("TARE", micros());
    }
    if (g_calRequest.exchange(false, std::memory_order_acq_rel)) {
        cal.offset = g_calReqOffset.load(std::memory_order_relaxed);
        cal.scale = g_calReqScale.load(std::memory_order_relaxed);
        logger.setCalibration(cal);
        g_tareOffset.store(cal.offset, std::memory_order_relaxed);
        g_calScale.store(cal.scale, std::memory_order_relaxed);
        // NVS lives in the program flash: this write pauses the cache on both cores for a few
        // ms, so the ADC drops some samples. SET_CALIB is IDLE-only, never during a burn.
        saveCalibration(cal);
        logger.logEvent("SET_CALIB", micros());
    }
}

static void sdTask(void*) {
    // Deliberately NOT watchdog-subscribed: a wedged card costs data, not a reset.
    uint8_t prevState = g_state.load(std::memory_order_acquire);
    uint32_t lastFlushMs = millis();
    uint32_t lastPulseCutUs = 0;
    for (;;) {
        if (!logger.isReady()) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        const uint8_t st = g_state.load(std::memory_order_acquire);
        xSemaphoreTake(g_sdMutex, portMAX_DELAY);
        const uint32_t cutUs = g_pulseCutUs.load(std::memory_order_acquire);
        if (cutUs != 0 && cutUs != lastPulseCutUs) { logger.logEvent("PULSE_CUT", cutUs); lastPulseCutUs = cutUs; }
        if (st != prevState) { logStateChange(prevState, st); prevState = st; }
        applyCalibrationRequests();
        BurstFrame* f = ring.readSlot();
        if (f == nullptr) {
            if (millis() - lastFlushMs >= 2000) { logger.flushCsv(); lastFlushMs = millis(); }
            xSemaphoreGive(g_sdMutex);
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        BurstInfo closed{};
        // Route by timestamp overlap with [capture start (pre-trigger), capture end].
        if (g_burstPending.load(std::memory_order_acquire)) {
            const uint32_t start = g_captureStartUs.load(std::memory_order_relaxed);
            const uint32_t end = g_fireEndUs.load(std::memory_order_relaxed);
            const bool afterWindow = (int32_t)(f->t_us - end) > 0;
            const bool reachedStart = (int32_t)(f->t_us + FRAME_SPAN_US - start) >= 0;
            if (reachedStart && !afterWindow && !logger.isBurstMode()) {
                logger.beginBurst(g_fireStartUs.load(std::memory_order_relaxed));
            }
            if (afterWindow) {
                if (logger.isBurstMode()) {
                    closed = logger.endBurst(start, g_unixAtBoot.load(std::memory_order_relaxed));
                    Serial.printf("[SD] burst %u closed: %lu frames, %lu B, crc %08lx\n", closed.number,
                                  (unsigned long)logger.burstFrames(), (unsigned long)closed.binSize,
                                  (unsigned long)closed.binCrc);
                }
                g_burstPending.store(false, std::memory_order_release);
            }
        }
        const uint16_t decimate = st == STATE_POSTBURN ? POSTBURN_DECIMATE : IDLE_DECIMATE;
        logger.consumeFrame(*f, decimate);
        if (f->count > 0) g_latestRaw.store(f->samples[f->count - 1], std::memory_order_relaxed);
        ring.release();
        g_ringDrops.store(ring.droppedFrames(), std::memory_order_relaxed);
        const uint32_t worstUs = logger.consumeMaxWriteUs();
        if (worstUs / 1000 > g_sdMaxStallMs.load(std::memory_order_relaxed)) {
            g_sdMaxStallMs.store((uint16_t)(worstUs / 1000), std::memory_order_relaxed);
        }
        xSemaphoreGive(g_sdMutex);
        if (closed.ok) {
            // The file is on the card: tell the state task (ends the quiet window, FILE_INFO).
            InboxItem it = {};
            it.kind = InboxItem::BURST_READY;
            it.a = closed.number;
            it.b = (int32_t)closed.binSize;
            it.c = (int32_t)closed.binCrc;
            it.d = (int32_t)closed.jsonSize;
            it.e = (int32_t)closed.jsonCrc;
            xQueueSend(inbox, &it, pdMS_TO_TICKS(100));
            hw->sdFreeMb = (uint32_t)((SD.totalBytes() - SD.usedBytes()) / 1000000ULL);
        }
    }
}

// ── Core 0: start-up checks (runs when the app first takes control) ─────────────
static void initTask(void*) {
    using namespace arrow::v3;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        Serial.println("[INIT] start-up checks");
        // 1. SD card
        bool sdOk = logger.isReady();
        if (!sdOk) {
            xSemaphoreTake(g_sdMutex, portMAX_DELAY);
            sdOk = logger.begin(sessionId, cal);
            xSemaphoreGive(g_sdMutex);
        }
        hw->sdFreeMb = sdOk ? (uint32_t)((SD.totalBytes() - SD.usedBytes()) / 1000000ULL) : 0;
        postInit(InitStep::SD, sdOk ? InitResult::PASS : InitResult::FAIL, (int32_t)hw->sdFreeMb, 0);
        if (!sdOk) continue;
        // 2. ADC present
        adc.begin();
        const bool idOk = adc.verifyId();
        postInit(InitStep::ADC_ID, idOk ? InitResult::PASS : InitResult::FAIL, idOk ? 1 : 0, 0);
        if (!idOk) continue;     // usually the main battery: it powers the ADC's analog side
        // 3. System offset calibration: a hardware tare of the bridge offset and preload
        adc.systemOffsetCal();
        postInit(InitStep::SYOCAL, InitResult::PASS, adc.offsetCalCounts(), 0);
        adc.startContinuous();
        // 4. Software tare
        int32_t passes = 0;
        bool stable = false;
        cal.offset = bootTare(&passes, &stable);
        xSemaphoreTake(g_sdMutex, portMAX_DELAY);
        logger.setCalibration(cal);
        xSemaphoreGive(g_sdMutex);
        g_tareOffset.store(cal.offset, std::memory_order_relaxed);
        g_calScale.store(cal.scale, std::memory_order_relaxed);
        postInit(InitStep::TARE, passes > 0 ? InitResult::PASS : InitResult::FAIL, cal.offset, passes);
        if (passes == 0) continue;
        // 5. Register read-back: every register must match, or the data can't be trusted
        const uint8_t bad = adc.verifyRegisters();
        postInit(InitStep::REGISTERS, bad == 0 ? InitResult::PASS : InitResult::FAIL, bad, 0);
        if (bad != 0) continue;
        adc.startContinuous();
        delay(50);
        // 6. Release the ADC task on core 1 (created and parked in setup()) and measure the
        //    real rate. No retry after this.
        xTaskNotifyGive(h_adc);
        delay(1300);
        const uint16_t sps = g_adcSps.load(std::memory_order_relaxed);
        const bool rateOk = sps > ADS_DATA_RATE_SPS * 98 / 100 && sps < ADS_DATA_RATE_SPS * 102 / 100;
        postInit(InitStep::ADC_RATE, rateOk ? InitResult::PASS : InitResult::FAIL, sps, 0);
        if (rateOk) {
            // 7. Arm key and igniters, for the record
            postInit(InitStep::SENSE, InitResult::INFO, sense.keyOn() ? sense.busMv() : 0,
                     packContState(sense.continuity(0), sense.continuity(1)));
            Serial.println("[INIT] done");
        }
        h_init = nullptr;          // the ADC is running: init can never run again this boot
        vTaskDelete(nullptr);
    }
}

// ── Core 0: the state task. The only place StandCore runs. ─────────────────────
static void stateTask(void*) {
    watchdogAddCurrentTask();
    TickType_t last = xTaskGetTickCount();
    bool keyWas = sense.keyOn();
    uint8_t contWas = packContState(sense.continuity(0), sense.continuity(1));
    bool quietWas = false;
    uint32_t lastSecond = millis();
    uint8_t traceState = core->state(), traceCtrl = core->controller();
    InboxItem it;
    for (;;) {
        // Everything from the network, the init task and the SD task, in arrival order.
        while (xQueueReceive(inbox, &it, 0) == pdTRUE) {
            switch (it.kind) {
                case InboxItem::CONNECT:
                    Serial.printf("[LINK] client %u connected, t=%lu ms\n", (unsigned)it.client, (unsigned long)millis());
                    core->clientConnected(it.client);
                    break;
                case InboxItem::DISCONNECT:
                    Serial.printf("[LINK] client %u disconnected, t=%lu ms\n", (unsigned)it.client, (unsigned long)millis());
                    core->clientDisconnected(it.client);
                    break;
                case InboxItem::FRAME:      core->receive(it.client, it.data, it.len); break;
                case InboxItem::INIT_STEP:  core->initStep((uint8_t)it.a, (uint8_t)it.b, it.c, it.d); break;
                case InboxItem::BURST_READY:
                    core->burstReady((uint16_t)it.a, (uint32_t)it.b, (uint32_t)it.c, (uint32_t)it.d, (uint32_t)it.e);
                    break;
                default: break;
            }
        }
        const uint32_t now = millis();
        ignition.update();                    // backup for the GPTimer cutoff
        sense.update(now);
        const bool keyNow = sense.keyOn();
        if (keyNow != keyWas) { core->keyChanged(keyNow); keyWas = keyNow; }
        const uint8_t contNow = packContState(sense.continuity(0), sense.continuity(1));
        if (contNow != contWas) { core->continuityChanged(contNow); contWas = contNow; }
        // Local abort: any byte on USB serial while the stand is live.
        bool serialInput = false;
        while (Serial.available() > 0) { Serial.read(); serialInput = true; }
        const uint8_t st = core->state();
        if (serialInput && (st == STATE_ARMED || st == STATE_COUNTDOWN || st == STATE_WARNING || st == STATE_FIRING)) {
            core->localAbort(v3::Reason::SERIAL_INPUT);
            Serial.println("[ARROW] local abort from the USB serial port");
        }
        core->tick();
        const bool quietNow = core->quiet();
        if (quietNow != quietWas) {
            g_quiet.store(quietNow, std::memory_order_release);
            if (QUIET_TX_POWER_QDBM > 0) esp_wifi_set_max_tx_power(quietNow ? QUIET_TX_POWER_QDBM : 80);
            quietWas = quietNow;
        }
        g_state.store(core->state(), std::memory_order_release);
        if (core->state() != traceState || core->controller() != traceCtrl) {
            // A controller change with no "[LINK] … disconnected" before it is a lease expiry.
            Serial.printf("[STAND] state %u -> %u, controller %u -> %u, t=%lu ms\n", (unsigned)traceState,
                          (unsigned)core->state(), (unsigned)traceCtrl, (unsigned)core->controller(),
                          (unsigned long)now);
            traceState = core->state();
            traceCtrl = core->controller();
        }
        leds.updateStatus(core->state());
        if (now - lastSecond >= 1000) {
            lastSecond = now;
            hw->rssiNeg = g_link.rssiNeg();
            hw->ringDepth = (uint8_t)ring.depth();
            hw->adcResets = (uint16_t)(hw->adcResets + adc.consumeResetCount());
        }
        if (hw->rebootPending && (int32_t)(now - hw->rebootAtMs) >= 0) {
            ignition.forceSafe();
            Serial.println("[ARROW] reboot requested by the app");
            Serial.flush();
            esp_restart();
        }
        feedWatchdog();
        vTaskDelayUntil(&last, pdMS_TO_TICKS(STATE_TICK_MS));
    }
}

// ── Core 0: 5 s serial heartbeat ─────────────────────────────────────────────
static void diagTask(void*) {
    uint32_t prevSamples = 0, prevMiss = 0, prevMs = millis();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        const uint32_t now = millis();
        const uint32_t samples = g_sampleTotal.load(std::memory_order_relaxed);
        const uint32_t miss = g_drdyTimeouts.load(std::memory_order_relaxed);
        const uint32_t sps = (uint32_t)((uint64_t)(samples - prevSamples) * 1000ULL / (now - prevMs));
        Serial.printf("[ARROW] state=%u quiet=%d ctrl=%u sps=%lu drdyMiss+=%lu ring=%lu drop=%lu "
                      "raw=%ld key=%s bus=%.2fV bat=%.2fV J9=%s J10=%s rssi=-%u heap=%lu big=%lu min=%lu "
                      "txDrop=%lu stalled=%lu\n",
                      (unsigned)core->state(), core->quiet() ? 1 : 0, (unsigned)core->controller(),
                      (unsigned long)sps, (unsigned long)(miss - prevMiss), (unsigned long)ring.depth(),
                      (unsigned long)ring.droppedFrames(), (long)g_latestRaw.load(std::memory_order_relaxed),
                      sense.keyOn() ? "ON" : "OFF", sense.busMv() / 1000.0f, sense.batteryMv() / 1000.0f,
                      PyroSense::contName(sense.continuity(0)), PyroSense::contName(sense.continuity(1)),
                      (unsigned)hw->rssiNeg, (unsigned long)ESP.getFreeHeap(), (unsigned long)largestBlock(),
                      (unsigned long)ESP.getMinFreeHeap(), (unsigned long)g_link.droppedTx(),
                      (unsigned long)g_link.stalledClosed());
        prevSamples = samples;
        prevMiss = miss;
        prevMs = now;
    }
}

static void haltWithRedBlink(const char* why) {
    // Only for failures before the network exists. After that, faults go through StandCore.
    Serial.printf("[ARROW] HALT: %s\n", why);
    ignition.forceSafe();
    pinMode(LED_RED_PIN, OUTPUT);
    for (;;) {
        digitalWrite(LED_RED_PIN, HIGH); delay(100);
        digitalWrite(LED_RED_PIN, LOW);  delay(100);
    }
}

void setup() {
    ignition.begin();                        // SAFETY: gates LOW before anything else
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[ARROW] ===== ESP32 firmware start (wireless) =====");

    // WiFi only, no Bluetooth: release the BT controller's DRAM, then take the frame ring
    // while the heap is still in one piece.
    esp_bt_controller_mem_release(ESP_BT_MODE_BTDM);
    if (!ring.init()) haltWithRedBlink("could not allocate the frame ring");

    leds.begin();
    Serial.println("[ARROW] self-test (R -> G -> B -> all + beep)");
    leds.selfTest();

    sense.begin();
    CalSource src = CalSource::Theoretical;
    cal = loadCalibration(&src);             // NVS: before any task streams data
    sessionId = nextSessionId();
    g_calScale.store(cal.scale, std::memory_order_relaxed);
    Serial.printf("[ARROW] session %lu scale=%.6g N/count (%s)\n", (unsigned long)sessionId, cal.scale,
                  src == CalSource::Nvs ? "NVS" : src == CalSource::Config ? "config.h" : "theoretical");

    // Everything long-lived is taken here, before WiFi starts: once the radio and lwIP churn
    // their buffers the heap breaks into pieces. On the first wireless bench run (2026-12-12)
    // the SD mount and the ADC task were left to start-up; by step 6 the largest free block
    // was 1.6 KB, the ADC task's stack could not be allocated and the link dropped.
    if (!logger.mount()) Serial.println("[ARROW] no SD card at boot: start-up step 1 will try again");
    if (xTaskCreatePinnedToCore(adcTask, "adc", ADC_TASK_STACK, nullptr, ADC_TASK_PRIO, &h_adc, ADC_TASK_CORE) !=
        pdPASS) {
        haltWithRedBlink("could not create the ADC task");
    }

    g_sdMutex = xSemaphoreCreateMutex();
    inbox = xQueueCreate(INBOX_DEPTH, sizeof(InboxItem));
    if (g_sdMutex == nullptr || inbox == nullptr) haltWithRedBlink("could not create the queues");

    static FirmwareHw board(ignition, sense, logger, &h_init);
    hw = &board;
    stand::Config cfg;
    cfg.countdown_s = COUNTDOWN_DURATION_S;
    cfg.warn_s = WARNING_DURATION_S;
    cfg.pulse_ms = DEFAULT_FIRE_PULSE_MS;
    cfg.capture_s = FIRE_CAPTURE_DURATION_S;
    cfg.postburn_s = POSTBURN_DURATION_S;
    cfg.pyro_min_mv = PYRO_MIN_MV;
    cfg.sample_rate = ADS_DATA_RATE_SPS;
    static stand::StandCore standCore(cfg, board, g_link, ARROW_CONTROL_KEY);
    core = &standCore;

    // The watchdog before the link: the comms task it starts subscribes itself at once.
    initWatchdog();

    // The link first: a fault raised below is sent through its queues. Clients that connect
    // before the state task starts just wait in the inbox.
    const bool linkUp = g_link.begin(ARROW_WIFI_PASSPHRASE, inbox);
    if (!linkUp) Serial.println("[ARROW] !! WiFi/WebSocket server failed to start");
    else Serial.printf("[ARROW] WiFi \"%s\" up at 192.168.4.1, waiting for the app\n", AP_SSID);
    if (!linkUp) core->raiseFault(v3::Reason::SELFTEST_FAIL);
    if (!ignition.cutoffReady()) core->raiseFault(v3::Reason::CUTOFF_TIMER);
#if ARROW_SECRETS_EXAMPLE
    Serial.println("[ARROW] !! secrets.h missing: FAULT. Run tools/make_secrets.py and rebuild.");
    core->raiseFault(v3::Reason::SELFTEST_FAIL);
#endif

    xTaskCreatePinnedToCore(initTask, "init", INIT_TASK_STACK, nullptr, INIT_TASK_PRIO, &h_init, WORKER_TASK_CORE);
    xTaskCreatePinnedToCore(sdTask, "sd", SD_TASK_STACK, nullptr, SD_TASK_PRIO, &h_sd, WORKER_TASK_CORE);
    xTaskCreatePinnedToCore(stateTask, "state", STATE_TASK_STACK, nullptr, STATE_TASK_PRIO, &h_state,
                            WORKER_TASK_CORE);
    xTaskCreatePinnedToCore(diagTask, "diag", DIAG_TASK_STACK, nullptr, DIAG_TASK_PRIO, &h_diag, WORKER_TASK_CORE);
    Serial.printf("[ARROW] tasks up; ring %lu frames; free heap %lu B, largest block %lu B\n",
                  (unsigned long)ring.capacity(), (unsigned long)ESP.getFreeHeap(), (unsigned long)largestBlock());
}

void loop() {
    // loop() runs on core 1, which the ADC task will own; nothing to do here.
    vTaskDelete(nullptr);
}
