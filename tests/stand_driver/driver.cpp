// stand_driver: runs the firmware's StandCore (esp32_firmware/src/stand) on the host with
// fake hardware, driven line by line over stdin/stdout, so the Python scenario tests and
// the Monte Carlo runs exercise the C++ the stand actually runs.
//
//   args:  countdown_s warn_s capture_s pretrigger_ms postburn_s quiet_max_ms init_step_ms
//          flush_ms
//   stdin: c <id> | d <id> | r <id> <hex frame> | k <now_ms> | key 0|1 | cont <ch> <state>
//          | bus <mv> | sd 0|1 | fail <step> | cutoff 0|1 | q
//   stdout per command: zero or more "f <id> <hex frame>" lines, one "st ..." line, then "."
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "crc32.h"
#include "fields.h"
#include "frame.h"
#include "protocol_v3_defs.h"
#include "stand/stand_core.h"

using namespace arrow;
using namespace arrow::v3;

static uint32_t g_now = 1000;
static const uint8_t kKey[32] = {0xf1, 0xd4, 0x0e, 0xd8, 0x75, 0x66, 0xd3, 0x03, 0xe2, 0xac, 0xa8,
                                 0xbe, 0xbc, 0xf3, 0xbc, 0x4e, 0x8c, 0x13, 0xbf, 0xa5, 0xa4, 0x22,
                                 0xa7, 0x93, 0xd8, 0x12, 0xa4, 0x99, 0x01, 0xd4, 0x76, 0xa6};

static void printHex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { std::putchar(d[p[i] >> 4]); std::putchar(d[p[i] & 15]); }
}

struct Files {
    std::map<std::pair<uint8_t, uint16_t>, std::vector<uint8_t>> data;
};

struct FakeOut : stand::Outbox {
    bool connected[stand::MAX_CLIENTS + 1] = {};
    uint16_t seq[stand::MAX_CLIENTS + 1] = {};
    Files* files = nullptr;
    uint32_t* transferUntil = nullptr;

    void frameTo(uint8_t c, uint8_t type, const uint8_t* p, size_t n) {
        uint8_t buf[MAX_FRAME_LEN];
        const size_t len = encodeFrame(type, seq[c]++, p, n, buf, sizeof buf);
        std::printf("f %u ", c);
        printHex(buf, len);
        std::putchar('\n');
    }
    // Like the firmware's outbox: StandCore queues, and the comms task sends later. The comms
    // task runs only after the state task's whole iteration (lower priority, same core), so it
    // sees the quiet flag as the iteration left it and drops every unforced frame while quiet
    // is on. deliver() runs after each command and does the same. Printing at send() time
    // hid the bug where the frames announcing the quiet window were dropped (bench, 2026-12-12).
    struct Queued { uint8_t client, type; bool force, file; std::vector<uint8_t> payload; };
    std::vector<Queued> queue;

    void send(uint8_t client, uint8_t type, const uint8_t* p, size_t n, bool force) override {
        queue.push_back({client, type, force, false, std::vector<uint8_t>(p, p + n)});
    }
    template <typename M> void msg(uint8_t c, uint8_t type, const M& m) {
        uint8_t buf[MAX_PAYLOAD];
        const size_t n = encode(m, buf, sizeof buf);
        // File frames: the firmware's file queue waits out the quiet window, never drops.
        queue.push_back({c, type, false, true, std::vector<uint8_t>(buf, buf + n)});
    }
    void deliver(bool quiet) {
        for (auto& q : queue) {
            if (quiet && !q.force && !q.file) continue;
            for (uint8_t c = 1; c <= stand::MAX_CLIENTS; c++) {
                if (connected[c] && (q.client == 0 || q.client == c)) frameTo(c, q.type, q.payload.data(), q.payload.size());
            }
        }
        queue.clear();
    }
    void fileList(uint8_t client) override {
        uint16_t i = 0, total = (uint16_t)files->data.size();
        for (auto& kv : files->data) {
            FileInfoMsg m{kv.first.first, kv.first.second, (uint32_t)kv.second.size(),
                          kv.first.first == FileKind::BURST_BIN ? crc32(kv.second.data(), kv.second.size()) : 0u,
                          FilePurpose::LISTING, i++, total};
            msg(client, MsgType::FILE_INFO, m);
        }
    }
    void fileRead(uint8_t client, uint16_t rseq, uint8_t kind, uint16_t number, uint32_t off, uint16_t len) override {
        auto it = files->data.find({kind, number});
        AckMsg a{rseq, MsgType::FILE_READ, AckResult::REJECTED, Reason::NONE};
        if (it == files->data.end()) { msg(client, MsgType::ACK, a); return; }
        if (off > it->second.size()) { a.result = AckResult::BAD_LENGTH; msg(client, MsgType::ACK, a); return; }
        FileChunkMsg m{};
        m.kind = kind;
        m.number = number;
        m.offset = off;
        m.n = (uint16_t)std::min<size_t>(len, it->second.size() - off);
        std::memcpy(m.data, it->second.data() + off, m.n);
        msg(client, MsgType::FILE_CHUNK, m);
        *transferUntil = g_now + 2000;
    }
};

struct FakeHw : stand::Hardware {
    stand::StandCore* core = nullptr;
    Files files;
    bool key = true, sd = true, cutoffBroken = false, adc = false;
    uint16_t bus = 12400;
    uint8_t cont[2] = {ContState::GOOD, ContState::OPEN};
    uint8_t failStep = 0;
    uint32_t initStepMs = 50, flushMs = 300, transferUntil = 0, rng = 1;
    bool initActive = false;
    uint8_t initNext = 0;
    uint32_t initDue = 0;
    bool pulse = false;
    uint32_t pulseUntil = 0, pulseCutMs = 0, fireCount = 0;
    uint8_t gateMask = 0;
    bool capture = false, closing = false;
    uint32_t capStartMs = 0, capEndMs = 0, closeAtMs = 0;
    uint16_t nextBurst = 1;
    int32_t tareCounts = 3603;
    float scale = 2.1275e-5f;

    uint32_t nowMs() override { return g_now; }
    uint32_t nowUs() override { return g_now * 1000u; }
    void randomBytes(uint8_t* out, size_t n) override {
        for (size_t i = 0; i < n; i++) out[i] = (uint8_t)((rng * 31u + i) & 0xFF);
        rng++;
    }
    bool keyOn() override { return key; }
    uint16_t busMv() override { return key ? bus : 0; }
    uint8_t goodMask() override {
        if (!key) return 0;
        return (uint8_t)((cont[0] == ContState::GOOD ? 1 : 0) | (cont[1] == ContState::GOOD ? 2 : 0));
    }
    bool adcStarted() override { return adc; }
    bool sdOk() override { return sd; }
    bool transferActive() override { return (int32_t)(transferUntil - g_now) > 0; }
    bool fire(uint8_t mask, uint16_t pulseMs) override {
        if (cutoffBroken || mask == 0) return false;
        pulse = true;
        gateMask = mask;
        pulseUntil = g_now + pulseMs;
        fireCount++;
        return true;
    }
    bool pulseLive() override { return pulse && (int32_t)(pulseUntil - g_now) > 0; }
    void cutPulse() override { if (pulse) { pulse = false; pulseCutMs = g_now; } }
    void forceSafe() override { pulse = false; }
    void openCapture(uint32_t startUs, uint32_t, uint32_t endUs, uint8_t) override {
        capture = true;
        closing = false;
        capStartMs = startUs / 1000u;
        capEndMs = endUs / 1000u;
    }
    void revokeCapture() override {
        if (capture) { capEndMs = g_now; }
    }
    void startInit() override { initActive = true; initNext = InitStep::SD; initDue = g_now + initStepMs; }
    void requestReboot() override {}
    void tare() override { tareCounts = 3603; }
    bool setCalibration(int32_t off, float s) override { tareCounts = off; scale = s; return true; }
    void setWallTime(uint32_t, uint16_t) override {}
    void fillHello(HelloMsg& h) override {
        h.fw_build = 20261211;
        h.cal_offset = tareCounts;
        h.cal_scale = scale;
    }
    void fillStatus(StatusMsg& s) override {
        auto bit = [](uint8_t b) { return (uint16_t)(1u << b); };
        s.uptime_ms = g_now;
        if (key) s.flags |= bit(StatusFlag::KEY_ON);
        if (sd) s.flags |= bit(StatusFlag::SD_OK);
        if (adc) s.flags |= bit(StatusFlag::ADC_OK);
        if (transferActive()) s.flags |= bit(StatusFlag::TRANSFER_ACTIVE);
        s.lc_n = adc ? 4800 : 0;
        s.lc_mean = adc ? tareCounts : 0;
        s.lc_min = adc ? tareCounts - 70000 : 0;
        s.lc_max = adc ? tareCounts + 70000 : 0;
        s.tare_offset = tareCounts;
        s.cal_scale = scale;
        s.adc_sps = adc ? 4810 : 0;
        s.sd_free_mb = sd ? 29600 : 0;
        s.pyro_bus_mv = busMv();
        s.battery_mv = 12100;
        s.cont_state = key ? packContState(cont[0], cont[1]) : 0;
        s.rssi_neg_dbm = 58;
        s.heap_free = 61000;
        s.heap_min = 54000;
    }

    // Runs the fake init task and the fake SD task. Called before every core tick.
    void step() {
        if (initActive && (int32_t)(g_now - initDue) >= 0) {
            const uint8_t s = initNext;
            const bool fail = s == failStep || (s == InitStep::SD && !sd);
            if (!fail && s == InitStep::ADC_RATE) adc = true;
            const uint8_t res = fail ? InitResult::FAIL : (s == InitStep::SENSE ? InitResult::INFO : InitResult::PASS);
            initActive = !fail && s != InitStep::SENSE;
            initNext = (uint8_t)(s + 1);
            initDue = g_now + initStepMs;
            core->initStep(s, res, s == InitStep::ADC_RATE ? 4810 : 1, 0);
        }
        if (capture && !closing && (int32_t)(g_now - capEndMs) >= 0) {
            closing = true;
            closeAtMs = g_now + flushMs;
        }
        if (capture && closing && (int32_t)(g_now - closeAtMs) >= 0) {
            capture = closing = false;
            if (!sd) return;                           // no card: nothing closes, the cap ends quiet
            const uint16_t n = nextBurst++;
            const uint32_t ms = capEndMs - capStartMs;
            std::vector<uint8_t> bin((size_t)((ms * 4800u / 1000u + 1019u) / 1020u) * 4096u);
            for (size_t i = 0; i < bin.size(); i++) bin[i] = (uint8_t)(i * 7 + n);
            std::string js = "{\"burst\": " + std::to_string(n) + ", \"pulse_cut_t_us\": " +
                             std::to_string(pulseCutMs * 1000u) + "}\n";
            std::vector<uint8_t> json(js.begin(), js.end());
            files.data[{FileKind::BURST_BIN, n}] = bin;
            files.data[{FileKind::BURST_JSON, n}] = json;
            core->burstReady(n, (uint32_t)bin.size(), crc32(bin.data(), bin.size()),
                             (uint32_t)json.size(), crc32(json.data(), json.size()));
        }
    }
};

static std::vector<uint8_t> unhexStr(const char* s) {
    std::vector<uint8_t> out;
    auto nib = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
    for (size_t i = 0; s[i] && s[i + 1] && s[i] != '\n'; i += 2) out.push_back((uint8_t)(nib(s[i]) * 16 + nib(s[i + 1])));
    return out;
}

int main(int argc, char** argv) {
    stand::Config cfg;
    FakeHw hw;
    FakeOut out;
    if (argc >= 9) {
        cfg.countdown_s = (uint16_t)std::atoi(argv[1]);
        cfg.warn_s = (uint16_t)std::atoi(argv[2]);
        cfg.capture_s = (uint16_t)std::atoi(argv[3]);
        cfg.pretrigger_ms = (uint16_t)std::atoi(argv[4]);
        cfg.postburn_s = (uint16_t)std::atoi(argv[5]);
        cfg.quiet_max_ms = (uint16_t)std::atoi(argv[6]);
        hw.initStepMs = (uint32_t)std::atoi(argv[7]);
        hw.flushMs = (uint32_t)std::atoi(argv[8]);
    }
    if (argc >= 10) cfg.pulse_ms = (uint16_t)std::atoi(argv[9]);
    out.files = &hw.files;
    out.transferUntil = &hw.transferUntil;
    hw.files.data[{FileKind::SESSION_CSV, 56}] = std::vector<uint8_t>{'t', '_', 'u', 's', ',', 'r', 'a', 'w', '_', 'c', '\n'};
    stand::StandCore core(cfg, hw, out, kKey);
    hw.core = &core;
    static char line[4096];
    while (std::fgets(line, sizeof line, stdin)) {
        char cmd[8] = {};
        std::sscanf(line, "%7s", cmd);
        const char* rest = line + std::strlen(cmd);
        while (*rest == ' ') rest++;
        int a = std::atoi(rest);
        if (!std::strcmp(cmd, "q")) break;
        if (!std::strcmp(cmd, "c")) { out.connected[a] = true; out.seq[a] = 0; core.clientConnected((uint8_t)a); }
        else if (!std::strcmp(cmd, "d")) { out.connected[a] = false; core.clientDisconnected((uint8_t)a); }
        else if (!std::strcmp(cmd, "r")) {
            const char* hex = std::strchr(rest, ' ');
            auto f = unhexStr(hex ? hex + 1 : "");
            core.receive((uint8_t)a, f.data(), f.size());
        }
        else if (!std::strcmp(cmd, "k")) { g_now = (uint32_t)std::strtoul(rest, nullptr, 10); hw.step(); core.tick(); }
        else if (!std::strcmp(cmd, "key")) { hw.key = a != 0; core.keyChanged(hw.key); }
        else if (!std::strcmp(cmd, "cont")) {
            int ch = 0, st = 0;
            std::sscanf(rest, "%d %d", &ch, &st);
            hw.cont[ch & 1] = (uint8_t)st;
            core.continuityChanged(packContState(hw.cont[0], hw.cont[1]));
        }
        else if (!std::strcmp(cmd, "bus")) hw.bus = (uint16_t)a;
        else if (!std::strcmp(cmd, "sd")) hw.sd = a != 0;
        else if (!std::strcmp(cmd, "fail")) hw.failStep = (uint8_t)a;
        else if (!std::strcmp(cmd, "cutoff")) hw.cutoffBroken = a != 0;
        out.deliver(core.quiet());
        std::printf("st %u %u %u %u %u %u %u %u %u %lu %u %u %u %lu\n", core.state(), core.quiet() ? 1 : 0,
                    core.controller(), core.lastAbort(), core.faultReason(), core.initPassMask(),
                    core.initFailMask(), core.captureOpen() ? 1 : 0, core.burstNumber(),
                    (unsigned long)hw.fireCount, hw.pulseLive() ? 1 : 0, hw.gateMask, hw.adc ? 1 : 0,
                    (unsigned long)hw.pulseCutMs);
        std::printf(".\n");
        std::fflush(stdout);
    }
    return 0;
}
