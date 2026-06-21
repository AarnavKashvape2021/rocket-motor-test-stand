// state_machine.cpp — ORBIT test stand state machine implementation.
// Mirrors state_machine.py exactly. All state transitions, BT dropout logic,
// arm timeout, and command handling are preserved.

#include "state_machine.h"
#include "watchdog.h"
#include "sd_logger.h"
extern SDLogger logger;

// ── Little-endian helpers (mirrors struct.pack('<H')/('<i') in Python) ─────

static inline uint16_t leU16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline int32_t leI32(const uint8_t* p) {
    return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                     ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}
static inline void packU32LE(uint8_t* p, uint32_t v) {
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF;
    p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
}
static inline void packI32LE(uint8_t* p, int32_t v) {
    packU32LE(p, (uint32_t)v);
}
static inline void packU16LE(uint8_t* p, uint16_t v) {
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF;
}

// ── Constructor ────────────────────────────────────────────────────────────

StateMachine::StateMachine(BTComms& bt, Ignition& ignition, LEDs& leds)
    : state(STATE_IDLE),
      _bt(bt), _ignition(ignition), _leds(leds),
      _continuity(CONT_UNKNOWN),
      _batteryMv(4200),    // Placeholder — no ADC battery sense yet
      _armTime(0),
      _armWindowS(DEFAULT_ARM_WINDOW_S),
      _firePulseMs(DEFAULT_FIRE_PULSE_MS),
      _lastBtActivity(millis())
{
    _cal = loadCalibration();
}

// ── Main update ────────────────────────────────────────────────────────────

void StateMachine::update(bool hasRaw, int32_t latestRaw) {
    (void)hasRaw;    // Reserved for future tare peek
    (void)latestRaw;

    feedWatchdog();

    // Update LED/buzzer display
    _leds.updateStatus(state, _continuity, _batteryMv);

    // Poll ignition timer (replaces machine.Timer callback from MicroPython)
    _ignition.update();

    uint32_t now = millis();

    // BT dropout watchdog: disarm if connected drops for > BT_DROPOUT_DISARM_S
    if (_bt.isConnected()) {
        _lastBtActivity = now;
    } else {
        uint32_t elapsedMs = now - _lastBtActivity;
        if (elapsedMs > (uint32_t)BT_DROPOUT_DISARM_S * 1000 && state == STATE_ARMED) {
            _forceSafe();
            state = STATE_IDLE;
        }
    }

    // Update continuity reading
    _continuity = _ignition.checkContinuity();

    // Process incoming BT command (one packet per update tick)
    InPacket pkt;
    if (_bt.recvPacket(pkt)) {
        _handleCommand(pkt);

        // Send ACK: [acked_seq : uint16 LE][result : uint8]
        uint8_t ackPayload[3];
        packU16LE(ackPayload, pkt.seq);
        ackPayload[2] = ACK_OK;
        _bt.sendPacket(PKT_ACK, ackPayload, 3);
    }

    // ── State machine transitions ──────────────────────────────────────────
    if (state == STATE_IDLE) {
        // Waiting for ARM command — nothing to do

    } else if (state == STATE_ARMED) {
        // Auto-disarm after arm window expires
        uint32_t elapsedMs = now - _armTime;
        if (elapsedMs >= (uint32_t)_armWindowS * 1000) {
            state = STATE_IDLE;
            sendStatus();
        }

    } else if (state == STATE_FIRING) {
        // Transition to cooldown once fire pulse is complete
        if (!_ignition.isFiring()) {
            state = STATE_COOLDOWN;
        }

    } else if (state == STATE_COOLDOWN) {
        // Cooldown is instantaneous — return to IDLE immediately
        state = STATE_IDLE;
        sendStatus();

    } else if (state == STATE_FAULT) {
        // Stay in fault until CMD_DISARM is received
    }
}

// ── Command handler ────────────────────────────────────────────────────────

void StateMachine::_handleCommand(const InPacket& pkt) {
    switch (pkt.type) {

        case CMD_ARM:
            // Allow arm only from IDLE with good continuity
            if (pkt.payloadLen >= 2 && state == STATE_IDLE && _continuity == CONT_GOOD) {
                _armWindowS = leU16(pkt.payload);
                if (_armWindowS == 0) _armWindowS = DEFAULT_ARM_WINDOW_S;
                state    = STATE_ARMED;
                _armTime = millis();
                sendStatus();
            }
            break;

        case CMD_FIRE:
            // Allow fire only from ARMED
            if (pkt.payloadLen >= 2 && state == STATE_ARMED) {
                uint16_t pulseMs = leU16(pkt.payload);
                if (pulseMs == 0) pulseMs = DEFAULT_FIRE_PULSE_MS;
                _firePulseMs = pulseMs;
                state = STATE_FIRING;
                _ignition.fire(pulseMs);
                sendStatus();
            }
            break;

        case CMD_DISARM:
            if (state == STATE_ARMED || state == STATE_COOLDOWN || state == STATE_FAULT) {
                _forceSafe();
                state = STATE_IDLE;
                sendStatus();
            }
            break;

        case CMD_TARE:
            // Not implemented in this version (mirrors Python placeholder)
            break;

        case CMD_SET_RATE:
            if (pkt.payloadLen >= 1) {
                uint8_t spsCode = pkt.payload[0];
                if (spsCode < SPS_CODE_COUNT) {
                    // ADS1262 reference is passed in via the .ino; update is deferred.
                    // The state machine records the request; ads1262.setDataRate() is
                    // called from the Core 1 side when it picks up this change.
                    // For now: store the code and the Core 0 loop reads it.
                    // Implementation note: use a shared volatile variable if needed.
                    (void)spsCode;
                }
            }
            break;

        case CMD_SET_CALIB:
            // Payload: [offset : int32 LE][scale_x1e9 : int32 LE] = 8 bytes
            if (pkt.payloadLen >= 8) {
                _cal.offset = leI32(pkt.payload);
                int32_t sx  = leI32(pkt.payload + 4);
                _cal.scale  = (float)sx / 1e9f;
                saveCalibration(_cal);
            }
            break;

        case CMD_GET_CALIB: {
            // Send PKT_CALIB_RESP: [offset : int32 LE][scale_x1e9 : int32 LE]
            uint8_t resp[8];
            packI32LE(resp,     _cal.offset);
            packI32LE(resp + 4, (int32_t)(_cal.scale * 1e9f));
            _bt.sendPacket(PKT_CALIB_RESP, resp, 8);
            break;
        }

        default:
            break;
    }
}

// ── Force safe ────────────────────────────────────────────────────────────

void StateMachine::_forceSafe() {
    _ignition.forceSafe();
    logger.close();
    state = STATE_IDLE;
}

// ── Status heartbeat ──────────────────────────────────────────────────────

void StateMachine::sendStatus() {
    uint16_t armRemainingS = 0;
    if (state == STATE_ARMED) {
        uint32_t elapsedMs = millis() - _armTime;
        uint32_t elapsedS  = elapsedMs / 1000;
        armRemainingS = (elapsedS < _armWindowS) ? (uint16_t)(_armWindowS - elapsedS) : 0;
    }

    // PKT_STATUS payload (7 bytes):
    // [state:u8][continuity:u8][battery_mv:u16 LE][arm_remaining_s:u16 LE][packet_loss_pct:u8]
    uint8_t payload[7];
    payload[0] = state;
    payload[1] = _continuity;
    packU16LE(payload + 2, _batteryMv);
    packU16LE(payload + 4, armRemainingS);
    payload[6] = 0;  // Packet loss tracking not implemented yet

    _bt.sendPacket(PKT_STATUS, payload, 7);
}
