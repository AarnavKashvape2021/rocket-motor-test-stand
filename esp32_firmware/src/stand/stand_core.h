#pragma once
// stand_core.h — the stand's protocol v3 behaviour: states, guards, aborts, the controller
// lease, nonces, the quiet window and 1 Hz STATUS. Portable C++17 with no Arduino or
// ESP-IDF, so the host tests (tests/firmware_host) and the Python scenario/Monte Carlo
// tests (through tests/firmware_host/stand_core_driver.cpp) exercise exactly this code.
//
// It mirrors desktop_app/sim/stand_model.py rule for rule. Change both together.
//
// THREADING: the firmware calls every method from the state task only. The comms task
// never touches the core: received frames reach it through a queue, and everything the
// core wants sent goes out through Outbox, which only copies into another queue. So a
// stalled WebSocket can never delay an abort or the countdown.

#include <cstddef>
#include <cstdint>

#include "../protocol/protocol_v3_defs.h"

namespace arrow {
namespace stand {

constexpr uint8_t MAX_CLIENTS = (uint8_t)v3::MAX_CLIENTS;
constexpr size_t ACK_CACHE = 8;

struct Config {
    uint16_t countdown_s = 30;
    uint16_t warn_s = 5;
    uint16_t arm_window_s = 60;
    uint16_t pulse_ms = 5000;           // DEFAULT_FIRE_PULSE_MS; must end inside capture_s
    uint16_t capture_s = 12;
    uint16_t pretrigger_ms = (uint16_t)v3::PRETRIGGER_MS;
    uint16_t postburn_s = 20;
    uint16_t quiet_max_ms = (uint16_t)v3::QUIET_MAX_MS;
    uint16_t pyro_min_mv = 9000;
    uint32_t sample_rate = 4800;
};

// What the core needs from the board. The firmware implements it over the real drivers;
// the tests implement it with plain variables.
class Hardware {
public:
    virtual ~Hardware() = default;
    virtual uint32_t nowMs() = 0;
    virtual uint32_t nowUs() = 0;
    virtual void randomBytes(uint8_t* out, size_t n) = 0;
    // Sense (debounced by the sense driver).
    virtual bool keyOn() = 0;
    virtual uint16_t busMv() = 0;
    virtual uint8_t goodMask() = 0;           // PYRO_CH bits with continuity GOOD; 0 when key off
    // Subsystems.
    virtual bool adcStarted() = 0;
    virtual bool sdOk() = 0;
    virtual bool transferActive() = 0;
    // Ignition. fire() arms the hardware cutoff first and refuses (gates untouched) if it can't.
    virtual bool fire(uint8_t mask, uint16_t pulseMs) = 0;
    virtual bool pulseLive() = 0;
    virtual void cutPulse() = 0;              // gates LOW; the capture keeps running
    virtual void forceSafe() = 0;             // gates LOW, cutoff stopped (CLAUDE.md: every fault path)
    // Capture window for the SD task (micros() clock, wrap-safe).
    virtual void openCapture(uint32_t startUs, uint32_t fireUs, uint32_t endUs, uint8_t mask) = 0;
    virtual void revokeCapture() = 0;         // abort: close what was captured so far
    // Requests the core makes; the firmware runs them elsewhere.
    virtual void startInit() = 0;
    virtual void requestReboot() = 0;
    virtual void tare() = 0;
    virtual bool setCalibration(int32_t offset, float scale) = 0;
    virtual void setWallTime(uint32_t unixS, uint16_t ms) = 0;
    // Hardware fields of STATUS / HELLO (load cell, ADC, SD, pyro, link, system).
    virtual void fillStatus(v3::StatusMsg& s) = 0;
    virtual void fillHello(v3::HelloMsg& h) = 0;
};

// Where the core's output goes. client 0 = every connected client. force = send even in
// the quiet window (only the ACK to an ABORT uses it).
class Outbox {
public:
    virtual ~Outbox() = default;
    virtual void send(uint8_t client, uint8_t type, const uint8_t* payload, size_t len, bool force) = 0;
    virtual void fileList(uint8_t client) = 0;
    // Answer with FILE_CHUNK, or an ACK for request seq (REJECTED: no such file; BAD_LENGTH:
    // offset past the end).
    virtual void fileRead(uint8_t client, uint16_t seq, uint8_t kind, uint16_t number, uint32_t offset,
                          uint16_t len) = 0;
};

class StandCore {
public:
    StandCore(const Config& cfg, Hardware& hw, Outbox& out, const uint8_t key[32]);

    // Connections (client ids 1..MAX_CLIENTS, assigned by the comms layer).
    void clientConnected(uint8_t id);
    void clientDisconnected(uint8_t id);
    // One received WebSocket message (one frame).
    void receive(uint8_t id, const uint8_t* frame, size_t len);
    // Result of one start-up check, from the init task. SENSE (the last) finishes init.
    void initStep(uint8_t step, uint8_t result, int32_t value, int32_t value2);
    // A fault found outside init (e.g. the pulse cutoff timer could not be created).
    void raiseFault(uint8_t reason);
    // Call every few ms (the firmware's state task runs it every 2 ms).
    void tick();
    // An abort from the stand itself (a keystroke on the USB serial port): like ABORT but
    // needs no nonce, because it comes from someone at the stand.
    void localAbort(uint8_t reason);
    // Physical-input events for the activity feed (the state rules read Hardware directly).
    void keyChanged(bool on);
    void continuityChanged(uint8_t packed);
    // From the SD task once a burst file is closed and flushed. Ends the quiet window and
    // tells every client the files are ready (after QUIET_END if the stand was quiet).
    void burstReady(uint16_t number, uint32_t binSize, uint32_t binCrc, uint32_t jsonSize, uint32_t jsonCrc);

    uint8_t state() const { return state_; }
    bool quiet() const { return quiet_; }
    uint8_t controller() const { return controller_; }
    uint8_t lastAbort() const { return lastAbort_; }
    uint8_t faultReason() const { return faultReason_; }
    uint8_t initPassMask() const { return initPass_; }
    uint8_t initFailMask() const { return initFail_; }
    bool captureOpen() const { return captureOpen_; }
    uint16_t burstNumber() const { return burstNumber_; }
    uint32_t rxCrcErrors() const { return rxCrcErrs_; }

private:
    struct Client {
        bool connected = false;
        uint32_t lastHbMs = 0;
        uint32_t echoMs = 0;
        bool haveRxSeq = false;
        uint16_t lastRxSeq = 0;
        bool haveClaimNonce = false;
        uint8_t claimNonce[16] = {};
        uint16_t ackSeq[ACK_CACHE] = {};
        uint8_t ackBody[ACK_CACHE][5] = {};
        uint8_t ackCount = 0;
        uint8_t ackNext = 0;
    };
    struct Result { uint8_t result; uint8_t detail; bool sendAck; };

    Client* client(uint8_t id);
    void sendTo(uint8_t id, uint8_t type, const uint8_t* p, size_t n, bool force = false);
    template <typename M> void sendMsg(uint8_t id, uint8_t type, const M& m, bool force = false);
    void event(uint8_t code, int32_t arg, bool force = false);
    void ack(uint8_t id, uint8_t type, uint16_t seq, uint8_t result, uint8_t detail);
    void resendNonce(uint8_t id, uint8_t type, const uint8_t* cachedAck);
    void sendStatus(uint8_t id, bool force = false);
    void statusAll(bool force = false);
    void sendHello(uint8_t id);

    Result dispatch(uint8_t id, uint8_t type, uint16_t seq, const uint8_t* p, size_t n);
    Result cmdClaimRequest(uint8_t id);
    Result cmdClaim(uint8_t id, uint16_t seq, const uint8_t* p, size_t n);
    Result cmdArmRequest(uint8_t id);
    Result cmdArm(uint16_t seq, const uint8_t* p, size_t n);
    Result cmdFire(uint16_t seq, const uint8_t* p, size_t n);
    Result cmdAbort(const uint8_t* p, size_t n);

    uint8_t armBlock();
    uint8_t fireBlock();
    void setState(uint8_t s, bool force = false);
    void startInit();
    void abortTo(uint8_t reason);
    void leaseLost();
    void beginQuiet();
    void endQuiet();
    void announceReady();
    uint32_t remainingMs();
    bool due(uint32_t deadline) const;
    bool filesAllowed() const;

    Config cfg_;
    Hardware& hw_;
    Outbox& out_;
    uint8_t key_[32];
    Client clients_[MAX_CLIENTS + 1];
    uint8_t state_ = v3::State::WAIT_LINK;
    uint8_t controller_ = 0;
    uint8_t faultReason_ = v3::Reason::NONE;
    uint8_t lastAbort_ = v3::Reason::NONE;
    uint8_t initPass_ = 0, initFail_ = 0;
    bool armNonceValid_ = false;
    uint8_t armNonce_[16] = {};
    uint32_t armNonceExpiry_ = 0;
    bool sessionValid_ = false;
    uint8_t sessionNonce_[16] = {};
    uint8_t fireMask_ = 0;
    uint32_t t0Ms_ = 0, windowMs_ = 0, postburnEndMs_ = 0;
    bool captureOpen_ = false;
    bool quiet_ = false;
    uint32_t quietStartMs_ = 0, quietGraceUntil_ = 0;
    bool waitingClose_ = false;
    bool readyPending_ = false;
    v3::FileInfoMsg readyBin_ = {}, readyJson_ = {};
    uint32_t nextStatusMs_ = 0;
    uint16_t burstNumber_ = 0;
    uint32_t rxCrcErrs_ = 0, rxSeqGaps_ = 0;
    uint32_t now_ = 0;
};

}  // namespace stand
}  // namespace arrow
