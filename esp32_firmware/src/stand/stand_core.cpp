// stand_core.cpp — see stand_core.h. Mirrors desktop_app/sim/stand_model.py.

#include "stand_core.h"

#include <cmath>
#include <cstring>

#include "../protocol/auth.h"
#include "../protocol/fields.h"
#include "../protocol/frame.h"

namespace arrow {
namespace stand {

using namespace v3;

namespace {
bool live(uint8_t s) {
    return s == State::ARMED || s == State::COUNTDOWN || s == State::WARNING || s == State::FIRING;
}
}  // namespace

StandCore::StandCore(const Config& cfg, Hardware& hw, Outbox& out, const uint8_t key[32])
    : cfg_(cfg), hw_(hw), out_(out) {
    std::memcpy(key_, key, sizeof key_);
    now_ = hw_.nowMs();
    nextStatusMs_ = now_;
}

bool StandCore::due(uint32_t deadline) const { return (int32_t)(now_ - deadline) >= 0; }

// Files can be read whenever nothing is live: IDLE, POSTBURN, and FAULT (gates are LOW and
// the capture is exactly what you want after a fault). Monte Carlo found captures stranded
// on a faulted stand when FAULT was excluded.
bool StandCore::filesAllowed() const {
    return state_ == State::IDLE || state_ == State::POSTBURN || state_ == State::FAULT;
}

StandCore::Client* StandCore::client(uint8_t id) {
    if (id == 0 || id > MAX_CLIENTS || !clients_[id].connected) return nullptr;
    return &clients_[id];
}

// -- sending ---------------------------------------------------------------------------

void StandCore::sendTo(uint8_t id, uint8_t type, const uint8_t* p, size_t n, bool force) {
    if (quiet_ && !force) return;
    out_.send(id, type, p, n, force);
}

template <typename M>
void StandCore::sendMsg(uint8_t id, uint8_t type, const M& m, bool force) {
    uint8_t buf[MAX_PAYLOAD];
    const size_t n = encode(m, buf, sizeof buf);
    if (n > 0) sendTo(id, type, buf, n, force);
}

void StandCore::event(uint8_t code, int32_t arg, bool force) {
    EventMsg e{};
    e.t_us = hw_.nowUs();
    e.code = code;
    e.arg = arg;
    sendMsg(0, MsgType::EVENT, e, force);
}

void StandCore::ack(uint8_t id, uint8_t type, uint16_t seq, uint8_t result, uint8_t detail) {
    Client* c = client(id);
    if (c == nullptr) return;
    AckMsg a{};
    a.acked_seq = seq;
    a.acked_type = type;
    a.result = result;
    a.detail = detail;
    uint8_t body[5];
    encode(a, body, sizeof body);
    // Inside the quiet window only an ABORT is answered: one short transmission, worth it.
    sendTo(id, MsgType::ACK, body, sizeof body, type == MsgType::ABORT);
    c->ackSeq[c->ackNext] = seq;
    std::memcpy(c->ackBody[c->ackNext], body, sizeof body);
    c->ackNext = (uint8_t)((c->ackNext + 1) % ACK_CACHE);
    if (c->ackCount < ACK_CACHE) c->ackCount++;
}

// A retried CLAIM_REQUEST or ARM_REQUEST whose first answer was OK: the client has the ACK
// but may have lost the NONCE (the outbox drops a frame when the TX queue is full). Send the
// SAME nonce again, never a fresh one: a late copy of the first NONCE would otherwise reach
// the client after the new one was issued, and its CLAIM (which cannot match) would burn the
// new single-use nonce. Nothing is extended: the arm nonce keeps its original expiry.
// Found by the Monte Carlo runs (seed 2268: ten NONCEs lost in a row, control never regained).
void StandCore::resendNonce(uint8_t id, uint8_t type, const uint8_t* cachedAck) {
    AckMsg a{};
    if (!decode(cachedAck, 5, a) || a.acked_type != type || a.result != AckResult::OK) return;
    Client* c = client(id);
    if (c == nullptr) return;
    NonceMsg m{};
    if (type == MsgType::CLAIM_REQUEST && c->haveClaimNonce && controller_ == 0) {
        m.purpose = NoncePurpose::CLAIM;
        std::memcpy(m.nonce, c->claimNonce, NONCE_LEN);
        m.expires_ms = (uint16_t)ARM_NONCE_TTL_MS;
    } else if (type == MsgType::ARM_REQUEST && armNonceValid_ && !due(armNonceExpiry_) &&
               state_ == State::IDLE && controller_ == id) {
        m.purpose = NoncePurpose::ARM;
        std::memcpy(m.nonce, armNonce_, NONCE_LEN);
        m.expires_ms = (uint16_t)(armNonceExpiry_ - now_);
    } else {
        return;
    }
    sendMsg(id, MsgType::NONCE, m);
}

void StandCore::sendHello(uint8_t id) {
    HelloMsg h{};
    hw_.fillHello(h);
    h.proto = (uint8_t)VERSION;
    h.client_id = id;
    h.role = controller_ == id ? Role::CONTROLLER : Role::SPECTATOR;
    h.state = state_;
    h.sample_rate = cfg_.sample_rate;
    h.countdown_s = cfg_.countdown_s;
    h.warn_s = cfg_.warn_s;
    h.arm_window_s = cfg_.arm_window_s;
    h.pulse_ms = cfg_.pulse_ms;
    h.capture_s = cfg_.capture_s;
    h.pretrigger_ms = cfg_.pretrigger_ms;
    h.postburn_s = cfg_.postburn_s;
    h.quiet_max_ms = cfg_.quiet_max_ms;
    h.max_clients = MAX_CLIENTS;
    sendMsg(id, MsgType::HELLO, h);
}

uint32_t StandCore::remainingMs() {
    auto left = [this](uint32_t t) { return (int32_t)(t - now_) > 0 ? t - now_ : 0u; };
    switch (state_) {
        case State::ARMED: return left(windowMs_);
        case State::COUNTDOWN:
        case State::WARNING: return left(t0Ms_);
        case State::FIRING: return left(t0Ms_ + cfg_.capture_s * 1000u);
        case State::POSTBURN: return left(postburnEndMs_);
        default: return 0;
    }
}

void StandCore::sendStatus(uint8_t id, bool force) {
    Client* c = client(id);
    if (c == nullptr) return;
    StatusMsg s{};
    hw_.fillStatus(s);
    s.state = state_;
    auto bit = [](uint8_t b) { return (uint16_t)(1u << b); };
    if (controller_ == id) s.flags |= bit(StatusFlag::YOU_ARE_CONTROLLER);
    if (controller_ != 0) s.flags |= bit(StatusFlag::CONTROLLER_PRESENT);
    if (state_ == State::FAULT) s.flags |= bit(StatusFlag::FAULT);
    if (quiet_) s.flags |= bit(StatusFlag::QUIET);
    if (captureOpen_) s.flags |= bit(StatusFlag::BURST_WRITING);
    if (state_ == State::IDLE && armBlock() == Reason::NONE) s.flags |= bit(StatusFlag::READY_TO_ARM);
    s.state_remaining_ms = remainingMs();
    s.fault_reason = faultReason_;
    s.last_abort_reason = lastAbort_;
    s.init_pass_mask = initPass_;
    s.init_fail_mask = initFail_;
    s.burst_number = burstNumber_;
    uint8_t n = 0;
    for (uint8_t i = 1; i <= MAX_CLIENTS; i++) n += clients_[i].connected ? 1 : 0;
    s.clients = n;
    s.rx_crc_errs = (uint16_t)rxCrcErrs_;
    s.rx_seq_gaps = (uint16_t)rxSeqGaps_;
    s.echo_client_ms = c->echoMs;
    sendMsg(id, MsgType::STATUS, s, force);
}

void StandCore::statusAll(bool force) {
    for (uint8_t i = 1; i <= MAX_CLIENTS; i++) {
        if (clients_[i].connected) sendStatus(i, force);
    }
}

// -- connections -----------------------------------------------------------------------

void StandCore::clientConnected(uint8_t id) {
    if (id == 0 || id > MAX_CLIENTS) return;
    clients_[id] = Client{};
    clients_[id].connected = true;
    clients_[id].lastHbMs = now_;
    sendHello(id);
}

void StandCore::clientDisconnected(uint8_t id) {
    if (id == 0 || id > MAX_CLIENTS) return;
    clients_[id].connected = false;
    if (controller_ == id) leaseLost();
}

void StandCore::leaseLost() {
    controller_ = 0;
    if (state_ == State::ARMED || state_ == State::COUNTDOWN || state_ == State::WARNING) {
        abortTo(Reason::LINK_LOST);
    }
    event(Event::CONTROLLER_CHANGED, 0);
}

// -- receiving -------------------------------------------------------------------------

void StandCore::receive(uint8_t id, const uint8_t* frame, size_t len) {
    Client* c = client(id);
    if (c == nullptr) return;
    now_ = hw_.nowMs();
    FrameView v{};
    if (decodeFrame(frame, len, v) != FrameStatus::OK) {
        rxCrcErrs_++;
        return;
    }
    if (v.type < MsgType::HEARTBEAT) return;            // a stand->client type: ignore
    if (c->haveRxSeq && v.seq != (uint16_t)(c->lastRxSeq + 1)) rxSeqGaps_++;
    c->haveRxSeq = true;
    c->lastRxSeq = v.seq;
    if (v.type == MsgType::HEARTBEAT) {
        // Only a well-formed HEARTBEAT proves the link is alive. Anything else on the
        // connection (a garbage frame that happens to pass the CRC, a forged command) does
        // not hold an armed stand: found by the Monte Carlo runs (seed 35).
        HeartbeatMsg hb{};
        if (decode(v.payload, v.len, hb)) {
            c->echoMs = hb.client_ms;
            c->lastHbMs = now_;
        }
        return;
    }
    for (uint8_t i = 0; i < c->ackCount; i++) {            // a retry of something already done
        if (c->ackSeq[i] == v.seq) {
            resendNonce(id, v.type, c->ackBody[i]);
            sendTo(id, MsgType::ACK, c->ackBody[i], 5, v.type == MsgType::ABORT);
            return;
        }
    }
    const bool open = v.type == MsgType::CLAIM_REQUEST || v.type == MsgType::CLAIM ||
                      v.type == MsgType::GET_STATUS;
    if (!open && controller_ != id) {
        ack(id, v.type, v.seq, AckResult::NOT_CONTROLLER, Reason::NONE);
        return;
    }
    const Result r = dispatch(id, v.type, v.seq, v.payload, v.len);
    if (r.sendAck) ack(id, v.type, v.seq, r.result, r.detail);
}

StandCore::Result StandCore::dispatch(uint8_t id, uint8_t type, uint16_t seq, const uint8_t* p, size_t n) {
    const Result ok{AckResult::OK, Reason::NONE, true};
    const Result badState{AckResult::BAD_STATE, Reason::NONE, true};
    const Result badLen{AckResult::BAD_LENGTH, Reason::NONE, true};
    switch (type) {
        case MsgType::CLAIM_REQUEST: return n == 0 ? cmdClaimRequest(id) : badLen;
        case MsgType::CLAIM: return cmdClaim(id, seq, p, n);
        case MsgType::RELEASE:
            if (n != 0) return badLen;
            if (state_ != State::IDLE && state_ != State::FAULT) return badState;
            controller_ = 0;
            event(Event::CONTROLLER_CHANGED, 0);
            return ok;
        case MsgType::ARM_REQUEST: return n == 0 ? cmdArmRequest(id) : badLen;
        case MsgType::ARM: return cmdArm(seq, p, n);
        case MsgType::FIRE: return cmdFire(seq, p, n);
        case MsgType::ABORT: return cmdAbort(p, n);
        case MsgType::TARE:
            if (n != 0) return badLen;
            if (state_ != State::IDLE || !hw_.adcStarted()) return badState;
            hw_.tare();
            return ok;
        case MsgType::SET_CALIB: {
            SetCalibMsg m{};
            if (!decode(p, n, m)) return badLen;
            if (state_ != State::IDLE) return badState;
            if (!(m.scale > 0.0f) || !std::isfinite(m.scale) || !hw_.setCalibration(m.offset, m.scale)) {
                return {AckResult::REJECTED, Reason::NONE, true};
            }
            return ok;
        }
        case MsgType::GET_STATUS:
            if (n != 0) return badLen;
            sendStatus(id);
            return ok;
        case MsgType::RETRY_INIT:
            if (n != 0) return badLen;
            if (state_ != State::FAULT || faultReason_ != Reason::INIT_FAIL || hw_.adcStarted()) return badState;
            startInit();
            return ok;
        case MsgType::REBOOT:
            if (n != 0) return badLen;
            if (state_ != State::IDLE && state_ != State::FAULT) return badState;
            hw_.requestReboot();
            return ok;
        case MsgType::FILE_LIST:
            if (n != 0) return badLen;
            if (!filesAllowed()) return badState;
            out_.fileList(id);
            return ok;
        case MsgType::FILE_READ: {
            FileReadMsg m{};
            if (!decode(p, n, m)) return badLen;
            if (!filesAllowed()) return badState;
            if (m.len == 0 || m.len > FILE_CHUNK_MAX) return badLen;
            out_.fileRead(id, seq, m.kind, m.number, m.offset, m.len);   // answered by FILE_CHUNK
            return {AckResult::OK, Reason::NONE, false};
        }
        case MsgType::SET_TIME: {
            SetTimeMsg m{};
            if (!decode(p, n, m)) return badLen;
            hw_.setWallTime(m.unix_s, m.ms);
            return ok;
        }
        default:
            return {AckResult::REJECTED, Reason::NONE, true};
    }
}

// -- authenticated commands --------------------------------------------------------------

StandCore::Result StandCore::cmdClaimRequest(uint8_t id) {
    if (controller_ != 0 && controller_ != id) return {AckResult::BUSY, Reason::NONE, true};
    Client* c = client(id);
    hw_.randomBytes(c->claimNonce, NONCE_LEN);
    c->haveClaimNonce = true;
    NonceMsg m{};
    m.purpose = NoncePurpose::CLAIM;
    std::memcpy(m.nonce, c->claimNonce, NONCE_LEN);
    m.expires_ms = (uint16_t)ARM_NONCE_TTL_MS;
    sendMsg(id, MsgType::NONCE, m);
    return {AckResult::OK, Reason::NONE, true};
}

StandCore::Result StandCore::cmdClaim(uint8_t id, uint16_t seq, const uint8_t* p, size_t n) {
    if (controller_ != 0 && controller_ != id) return {AckResult::BUSY, Reason::NONE, true};
    ClaimMsg m{};
    if (!decode(p, n, m)) return {AckResult::BAD_LENGTH, Reason::NONE, true};
    if (!verifyMac(key_, MsgType::CLAIM, seq, p, n)) return {AckResult::BAD_AUTH, Reason::NONE, true};
    Client* c = client(id);
    const bool had = c->haveClaimNonce;
    c->haveClaimNonce = false;                                   // single use
    if (!had || !nonceMatches(c->claimNonce, m.nonce)) return {AckResult::BAD_NONCE, Reason::NONE, true};
    controller_ = id;
    c->lastHbMs = now_;
    event(Event::CONTROLLER_CHANGED, id);
    if (state_ == State::WAIT_LINK) startInit();
    return {AckResult::OK, Reason::NONE, true};
}

StandCore::Result StandCore::cmdArmRequest(uint8_t id) {
    if (state_ != State::IDLE) return {AckResult::BAD_STATE, Reason::NONE, true};
    const uint8_t block = armBlock();
    if (block != Reason::NONE) return {AckResult::REJECTED, block, true};
    hw_.randomBytes(armNonce_, NONCE_LEN);
    armNonceValid_ = true;
    armNonceExpiry_ = now_ + ARM_NONCE_TTL_MS;
    NonceMsg m{};
    m.purpose = NoncePurpose::ARM;
    std::memcpy(m.nonce, armNonce_, NONCE_LEN);
    m.expires_ms = (uint16_t)ARM_NONCE_TTL_MS;
    sendMsg(id, MsgType::NONCE, m);
    return {AckResult::OK, Reason::NONE, true};
}

StandCore::Result StandCore::cmdArm(uint16_t seq, const uint8_t* p, size_t n) {
    if (state_ != State::IDLE) return {AckResult::BAD_STATE, Reason::NONE, true};
    ArmMsg m{};
    if (!decode(p, n, m)) return {AckResult::BAD_LENGTH, Reason::NONE, true};
    if (!verifyMac(key_, MsgType::ARM, seq, p, n)) return {AckResult::BAD_AUTH, Reason::NONE, true};
    if (!armNonceValid_ || !nonceMatches(armNonce_, m.nonce)) return {AckResult::BAD_NONCE, Reason::NONE, true};
    if (due(armNonceExpiry_)) {
        armNonceValid_ = false;
        return {AckResult::BAD_NONCE, Reason::NONCE_EXPIRED, true};
    }
    const uint8_t block = armBlock();
    if (block != Reason::NONE) return {AckResult::REJECTED, block, true};
    std::memcpy(sessionNonce_, armNonce_, NONCE_LEN);           // the arm nonce becomes the session
    sessionValid_ = true;
    armNonceValid_ = false;
    uint16_t window = m.arm_window_s ? m.arm_window_s : cfg_.arm_window_s;
    if (window > 300) window = 300;
    windowMs_ = now_ + window * 1000u;
    setState(State::ARMED);
    event(Event::ARMED, window);
    return {AckResult::OK, Reason::NONE, true};
}

StandCore::Result StandCore::cmdFire(uint16_t seq, const uint8_t* p, size_t n) {
    if (state_ != State::ARMED) return {AckResult::BAD_STATE, Reason::NONE, true};
    FireMsg m{};
    if (!decode(p, n, m)) return {AckResult::BAD_LENGTH, Reason::NONE, true};
    if (!verifyMac(key_, MsgType::FIRE, seq, p, n)) return {AckResult::BAD_AUTH, Reason::NONE, true};
    if (!sessionValid_ || !nonceMatches(sessionNonce_, m.nonce)) return {AckResult::BAD_NONCE, Reason::NONE, true};
    const uint8_t block = fireBlock();
    if (block != Reason::NONE) return {AckResult::REJECTED, block, true};
    fireMask_ = hw_.goodMask();                                 // latched: these channels fire
    t0Ms_ = now_ + cfg_.countdown_s * 1000u;
    setState(State::COUNTDOWN);
    event(Event::COUNTDOWN_START, (int32_t)(cfg_.countdown_s * 1000u));
    return {AckResult::OK, Reason::NONE, true};
}

StandCore::Result StandCore::cmdAbort(const uint8_t* p, size_t n) {
    AbortMsg m{};
    if (!decode(p, n, m)) return {AckResult::BAD_LENGTH, Reason::NONE, true};
    if (!live(state_)) return {AckResult::OK, Reason::NONE, true};    // nothing to abort
    if (!sessionValid_ || !nonceMatches(sessionNonce_, m.nonce)) return {AckResult::BAD_NONCE, Reason::NONE, true};
    if (state_ == State::FIRING) {
        if (hw_.pulseLive()) hw_.cutPulse();
    } else {
        abortTo(Reason::CLIENT_ABORT);
    }
    return {AckResult::OK, Reason::NONE, true};
}

// -- guards ------------------------------------------------------------------------------

uint8_t StandCore::armBlock() {
    if (!hw_.adcStarted() || state_ == State::FAULT) return Reason::NOT_READY;
    if (!hw_.sdOk()) return Reason::SD_FAIL;
    if (hw_.transferActive()) return Reason::TRANSFER_ACTIVE;
    return fireBlock();
}

uint8_t StandCore::fireBlock() {
    if (!hw_.keyOn()) return Reason::KEY_OFF;
    if (hw_.busMv() < cfg_.pyro_min_mv) return Reason::PYRO_LOW;
    if (hw_.goodMask() == 0) return Reason::NO_CONTINUITY;
    return Reason::NONE;
}

// -- state machine ---------------------------------------------------------------------

void StandCore::setState(uint8_t s, bool force) {
    if (s == state_) return;
    state_ = s;
    statusAll(force);                                // everyone hears about it at once
}

void StandCore::startInit() {
    initPass_ = initFail_ = 0;
    faultReason_ = Reason::NONE;
    setState(State::INIT);
    hw_.startInit();
}

void StandCore::initStep(uint8_t step, uint8_t result, int32_t value, int32_t value2) {
    now_ = hw_.nowMs();
    if (state_ != State::INIT || step < InitStep::SD || step > InitStep::SENSE) return;
    InitStepMsg m{};
    m.step = step;
    m.result = result;
    m.value = value;
    m.value2 = value2;
    sendMsg(0, MsgType::INIT_STEP, m);
    if (result == InitResult::FAIL) {
        initFail_ |= initBit(step);
        hw_.forceSafe();
        faultReason_ = Reason::INIT_FAIL;
        setState(State::FAULT);
        event(Event::FAULT, step);
        return;
    }
    if (result == InitResult::RUNNING) return;
    initPass_ |= initBit(step);
    if (step == InitStep::SENSE) {
        setState(State::IDLE);
        event(Event::INIT_DONE, initPass_);
    }
}

void StandCore::raiseFault(uint8_t reason) {
    now_ = hw_.nowMs();
    hw_.forceSafe();
    if (captureOpen_) hw_.revokeCapture();
    captureOpen_ = false;
    sessionValid_ = armNonceValid_ = false;
    faultReason_ = reason;
    if (quiet_) endQuiet();
    setState(State::FAULT);
    event(Event::FAULT, reason);
}

void StandCore::abortTo(uint8_t reason) {
    hw_.forceSafe();                                 // CLAUDE.md: every abort path
    lastAbort_ = reason;
    sessionValid_ = armNonceValid_ = false;
    if (captureOpen_) {
        hw_.revokeCapture();                         // the SD task keeps what it has
        captureOpen_ = false;
    }
    setState(State::IDLE);
    event(Event::ABORT, reason);
}

void StandCore::beginQuiet() {
    event(Event::QUIET_START, cfg_.quiet_max_ms, /*force=*/true);   // the last thing sent before silence
    quiet_ = true;
    quietStartMs_ = now_;
}

void StandCore::endQuiet() {
    quiet_ = false;
    waitingClose_ = false;
    quietGraceUntil_ = now_ + QUIET_RESUME_GRACE_MS;
    if (controller_ != 0) clients_[controller_].lastHbMs = now_;
    event(Event::QUIET_END, (int32_t)(now_ - quietStartMs_));
    captureOpen_ = false;
    nextStatusMs_ = now_;
    statusAll();
    announceReady();
}

void StandCore::burstReady(uint16_t number, uint32_t binSize, uint32_t binCrc, uint32_t jsonSize,
                           uint32_t jsonCrc) {
    now_ = hw_.nowMs();
    burstNumber_ = number;
    readyBin_ = FileInfoMsg{FileKind::BURST_BIN, number, binSize, binCrc, FilePurpose::READY, 0, 2};
    readyJson_ = FileInfoMsg{FileKind::BURST_JSON, number, jsonSize, jsonCrc, FilePurpose::READY, 1, 2};
    readyPending_ = true;
    if (quiet_) {
        endQuiet();                                  // the file is on the card: talk again
    } else {
        announceReady();
    }
}

void StandCore::announceReady() {
    if (!readyPending_) return;
    readyPending_ = false;
    event(Event::BURST_CLOSED, burstNumber_);
    sendMsg(0, MsgType::FILE_INFO, readyBin_);
    sendMsg(0, MsgType::FILE_INFO, readyJson_);
}

void StandCore::localAbort(uint8_t reason) {
    now_ = hw_.nowMs();
    if (state_ == State::FIRING) {
        if (hw_.pulseLive()) hw_.cutPulse();
    } else if (state_ == State::ARMED || state_ == State::COUNTDOWN || state_ == State::WARNING) {
        abortTo(reason);
    }
}

void StandCore::keyChanged(bool on) {
    event(on ? Event::KEY_ON : Event::KEY_OFF, on ? hw_.busMv() : 0);
}

void StandCore::continuityChanged(uint8_t packed) { event(Event::CONTINUITY_CHANGED, packed); }

void StandCore::tick() {
    now_ = hw_.nowMs();
    switch (state_) {
        case State::ARMED:
            if (!hw_.keyOn()) abortTo(Reason::KEY_OFF);
            else if (due(windowMs_)) abortTo(Reason::WINDOW_EXPIRED);
            break;
        case State::COUNTDOWN:
        case State::WARNING: {
            const int32_t rem = (int32_t)(t0Ms_ - now_);
            if (!hw_.keyOn()) { abortTo(Reason::KEY_OFF); break; }
            if (fireMask_ & (uint8_t)~hw_.goodMask()) { abortTo(Reason::CONTINUITY_LOST); break; }
            if (state_ == State::COUNTDOWN && rem <= (int32_t)(cfg_.warn_s * 1000u)) {
                setState(State::WARNING);
                event(Event::WARNING, rem);
            }
            if (rem <= (int32_t)cfg_.pretrigger_ms && !captureOpen_) {
                // Pre-trigger: the SD task starts the burst file now, before T-0.
                const uint32_t us = hw_.nowUs();
                const uint32_t fireUs = us + (uint32_t)(rem > 0 ? rem : 0) * 1000u;
                hw_.openCapture(us, fireUs, fireUs + cfg_.capture_s * 1000000u, fireMask_);
                captureOpen_ = true;
            }
            if (rem <= 0) {
                if (!hw_.fire(fireMask_, cfg_.pulse_ms)) {   // cutoff could not be armed: gates LOW
                    raiseFault(Reason::CUTOFF_TIMER);
                    break;
                }
                // The last words before silence, all forced. The firmware's comms task sends
                // after this whole tick, when the quiet window is already open, and drops
                // anything unforced: on the bench the app never heard FIRING or QUIET_START,
                // called the link lost after 3.5 s and lost control (2026-12-12).
                setState(State::FIRING, /*force=*/true);
                event(Event::IGNITION, fireMask_, /*force=*/true);
                beginQuiet();
            }
            break;
        }
        case State::FIRING:
            if (!hw_.keyOn() && hw_.pulseLive()) hw_.cutPulse();
            if (due(t0Ms_ + cfg_.capture_s * 1000u)) {
                postburnEndMs_ = now_ + cfg_.postburn_s * 1000u;
                waitingClose_ = true;
                setState(State::POSTBURN);
            }
            break;
        case State::POSTBURN:
            if (!quiet_ && due(postburnEndMs_)) {
                setState(State::IDLE);
                event(Event::POSTBURN_END, 0);
            }
            break;
        default:
            break;
    }
    if (quiet_ && due(quietStartMs_ + cfg_.quiet_max_ms)) endQuiet();   // SD never closed: the cap
    if (controller_ != 0 && !quiet_) {
        const uint32_t hbDeadline = clients_[controller_].lastHbMs + LINK_TIMEOUT_MS;
        const uint32_t deadline = (int32_t)(quietGraceUntil_ - hbDeadline) > 0 ? quietGraceUntil_ : hbDeadline;
        if (due(deadline)) leaseLost();
    }
    if (!quiet_ && due(nextStatusMs_)) {
        nextStatusMs_ = now_ + 1000u / STATUS_HZ;
        statusAll();
    }
}

}  // namespace stand
}  // namespace arrow
