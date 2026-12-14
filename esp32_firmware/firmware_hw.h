#pragma once
// firmware_hw.h — StandCore's view of the board (stand::Hardware) over the real drivers.
// Every method runs on the state task. Values the ADC, SD and comms tasks produce come
// through the atomics in shared_state.h.

#include <Arduino.h>
#include <WiFi.h>
#include "esp_random.h"
#include "esp_system.h"
#include "config.h"
#include "ignition.h"
#include "pyro_sense.h"
#include "sd_logger.h"
#include "link_server.h"
#include "shared_state.h"
#include "src/protocol/fields.h"
#include "src/stand/stand_core.h"

class FirmwareHw : public arrow::stand::Hardware {
public:
    FirmwareHw(Ignition& ign, PyroSense& sense, SDLogger& logger, TaskHandle_t* initTask)
        : _ign(ign), _sense(sense), _logger(logger), _initTask(initTask) {}

    uint32_t nowMs() override { return millis(); }
    uint32_t nowUs() override { return micros(); }
    void randomBytes(uint8_t* out, size_t n) override { esp_fill_random(out, n); }
    bool keyOn() override { return _sense.keyOn(); }
    uint16_t busMv() override { return _sense.busMv(); }
    uint8_t goodMask() override { return _sense.goodChannelMask(); }
    bool adcStarted() override { return g_adcRunning.load(std::memory_order_acquire); }
    bool sdOk() override { return _logger.isReady(); }
    bool transferActive() override {
        return (int32_t)(g_transferUntilMs.load(std::memory_order_relaxed) - millis()) > 0;
    }

    bool fire(uint8_t mask, uint16_t pulseMs) override {
        g_pulseCutUs.store(0, std::memory_order_relaxed);
        const uint32_t t = micros();
        if (!_ign.fire(pulseMs, mask)) return false;
        g_fireStartUs.store(t, std::memory_order_release);      // the actual gate-on instant
        return true;
    }
    bool pulseLive() override { return _ign.isFiring(); }
    void cutPulse() override {
        _ign.forceSafe();
        g_pulseCutUs.store(micros(), std::memory_order_release);
    }
    void forceSafe() override { _ign.forceSafe(); }

    void openCapture(uint32_t startUs, uint32_t fireUs, uint32_t endUs, uint8_t mask) override {
        // Window first, flag last (release), so the SD task never sees the flag without it.
        g_captureStartUs.store(startUs, std::memory_order_relaxed);
        g_fireStartUs.store(fireUs, std::memory_order_relaxed);
        g_fireEndUs.store(endUs, std::memory_order_relaxed);
        g_fireChannels.store(mask, std::memory_order_relaxed);
        g_pulseCutUs.store(0, std::memory_order_relaxed);
        g_burstPending.store(true, std::memory_order_release);
    }
    void revokeCapture() override {
        // Keep what was captured: pull the window's end in to now; the SD task closes it.
        g_fireEndUs.store(micros(), std::memory_order_release);
    }

    void startInit() override { if (*_initTask) xTaskNotifyGive(*_initTask); }
    void requestReboot() override { rebootAtMs = millis() + REBOOT_DELAY_MS; rebootPending = true; }
    void tare() override { g_tareRequest.store(true, std::memory_order_release); }
    bool setCalibration(int32_t offset, float scale) override {
        g_calReqOffset.store(offset, std::memory_order_relaxed);
        g_calReqScale.store(scale, std::memory_order_relaxed);
        g_calRequest.store(true, std::memory_order_release);
        return true;
    }
    void setWallTime(uint32_t unixS, uint16_t) override {
        g_unixAtBoot.store(unixS - millis() / 1000UL, std::memory_order_relaxed);
    }

    void fillHello(arrow::v3::HelloMsg& h) override {
        h.fw_build = FW_BUILD;
        WiFi.softAPmacAddress(h.mac);
        h.cal_offset = g_tareOffset.load(std::memory_order_relaxed);
        h.cal_scale = g_calScale.load(std::memory_order_relaxed);
    }

    void fillStatus(arrow::v3::StatusMsg& s) override {
        using namespace arrow::v3;
        auto flagBit = [](uint8_t b) { return (uint16_t)(1u << b); };
        const bool adc = adcStarted();
        s.uptime_ms = millis();
        if (_sense.keyOn()) s.flags |= flagBit(StatusFlag::KEY_ON);
        if (_logger.isReady()) s.flags |= flagBit(StatusFlag::SD_OK);
        if (adc) s.flags |= flagBit(StatusFlag::ADC_OK);
        if (transferActive()) s.flags |= flagBit(StatusFlag::TRANSFER_ACTIVE);
        if (_sense.keyOn() && _sense.busMv() < PYRO_LOW_WARN_MV) s.flags |= flagBit(StatusFlag::PYRO_LOW_WARN);
        if (_sense.batteryMv() < PYRO_LOW_WARN_MV) s.flags |= flagBit(StatusFlag::BATTERY_LOW);
        s.lc_n = adc ? g_lcN.load(std::memory_order_relaxed) : 0;
        s.lc_mean = g_lcMean.load(std::memory_order_relaxed);
        s.lc_min = g_lcMin.load(std::memory_order_relaxed);
        s.lc_max = g_lcMax.load(std::memory_order_relaxed);
        s.tare_offset = g_tareOffset.load(std::memory_order_relaxed);
        s.cal_scale = g_calScale.load(std::memory_order_relaxed);
        s.adc_sps = adc ? g_adcSps.load(std::memory_order_relaxed) : 0;
        s.drdy_miss = g_drdyTimeouts.load(std::memory_order_relaxed);
        s.pga_alm = g_pgaClipCount.load(std::memory_order_relaxed);
        s.ref_alm = g_refAlmCount.load(std::memory_order_relaxed);
        s.adc_resets = adcResets;
        s.sd_free_mb = sdFreeMb;
        s.sd_write_errs = (uint16_t)_logger.writeErrors();
        s.ring_drops = g_ringDrops.load(std::memory_order_relaxed);
        s.ring_depth = ringDepth;
        s.sd_max_stall_ms = g_sdMaxStallMs.load(std::memory_order_relaxed);
        s.pyro_bus_mv = _sense.busMv();
        s.battery_mv = _sense.batteryMv();
        s.cont_state = arrow::v3::packContState(_sense.continuity(0), _sense.continuity(1));
        s.cont1_mv = _sense.contMv(0);
        s.cont2_mv = _sense.contMv(1);
        s.rssi_neg_dbm = rssiNeg;
        s.heap_free = ESP.getFreeHeap();
        s.heap_min = ESP.getMinFreeHeap();
    }

    // Filled in by the sketch once a second (cheap reads kept off the per-client path).
    uint8_t rssiNeg = 0;
    uint8_t ringDepth = 0;
    uint16_t adcResets = 0;
    uint32_t sdFreeMb = 0;
    bool rebootPending = false;
    uint32_t rebootAtMs = 0;
    static constexpr uint32_t FW_BUILD = 20261211;

private:
    Ignition& _ign;
    PyroSense& _sense;
    SDLogger& _logger;
    TaskHandle_t* _initTask;
};
