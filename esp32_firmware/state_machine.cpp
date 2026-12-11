// state_machine.cpp — Standalone ignition state machine, started over USB serial.

#include "state_machine.h"
#include "shared_state.h"
#include <ctype.h>
#include <string.h>

StateMachine::StateMachine(Ignition& ignition, LEDs& leds, PyroSense& sense)
    : _ignition(ignition), _leds(leds), _sense(sense),
      _state(STATE_IDLE),
      _fireMask(0),
      _countdownStartMs(0),
      _fireCaptureStartMs(0),
      _postburnStartMs(0),
      _cutNoticePrinted(false),
      _line{0},
      _lineLen(0),
      _lineOverflow(false),
      _prevTerm(0),
      _discardToEol(false),
      _lastByteMs(0)
{
    // Drop anything typed during boot. A FIRE sent before the stand finished its
    // self-test, tare and register checks must not run the moment the state task starts.
    while (Serial.available() > 0) Serial.read();
    g_state.store(STATE_IDLE, std::memory_order_release);
}

void StateMachine::_setState(uint8_t s) {
    _state = s;
    g_state.store(s, std::memory_order_release);
}

// ── Serial input ─────────────────────────────────────────────────────────────
bool StateMachine::_pollSerial(uint32_t now) {
    bool abortInput = false;

    while (Serial.available() > 0) {
        const int c = Serial.read();
        if (c < 0) break;
        _lastByteMs = now;
        const bool term = (c == '\r' || c == '\n');

        // CR+LF (or LF+CR) is one line ending. Without this, "FIRE\r\n" would start the
        // countdown on '\r' and abort it on '\n'. _prevTerm persists across ticks because
        // the two bytes can arrive in different reads.
        if (term && _prevTerm != 0 && c != _prevTerm) { _prevTerm = 0; continue; }

        const bool sequenceLive = (_state == STATE_COUNTDOWN || _state == STATE_WARNING ||
                                   _state == STATE_FIRING);
        if (sequenceLive) {
            // Any keystroke stops the sequence. Keep draining: nothing typed now may run
            // as a command later.
            abortInput = true;
            _prevTerm = term ? (char)c : 0;
            // A terminal that sends each keystroke (PuTTY) delivers "ABORT" as A, B, O...:
            // the A aborts, and the rest must not then run as a command "BORT" in IDLE.
            _discardToEol = !term;
            _lineLen = 0;
            _lineOverflow = false;
            continue;
        }

        if (_discardToEol) {
            if (term) { _discardToEol = false; _prevTerm = (char)c; }
            continue;
        }

        if (term) {
            _prevTerm = (char)c;
            _line[_lineLen] = '\0';
            _handleLine(now);   // may start the countdown: later bytes then abort it
            _lineLen = 0;
            _lineOverflow = false;
        } else {
            _prevTerm = 0;
            if (_lineLen < SERIAL_CMD_MAX_LEN) _line[_lineLen++] = (char)c;
            else _lineOverflow = true;
        }
    }

    // A half-typed line with no ending is dropped rather than kept for later, and the
    // likely cause is named once: the Serial Monitor sending "No line ending".
    if (_discardToEol && (uint32_t)(now - _lastByteMs) >= SERIAL_CMD_STALE_MS) {
        _discardToEol = false;
    }
    if ((_lineLen > 0 || _lineOverflow) && (uint32_t)(now - _lastByteMs) >= SERIAL_CMD_STALE_MS) {
        Serial.println("[ARROW] input without a line ending was ignored. Set the serial "
                       "monitor to 'Newline' (or 'Both NL & CR') and type the command again.");
        _lineLen = 0;
        _lineOverflow = false;
    }
    return abortInput;
}

void StateMachine::_handleLine(uint32_t now) {
    if (_lineOverflow) {
        Serial.println("[ARROW] line too long, ignored");
        return;
    }
    // Trim and upper-case in place.
    char* s = _line;
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
    for (size_t i = 0; i < n; i++) s[i] = (char)toupper((unsigned char)s[i]);
    if (n == 0) return;   // bare Enter in IDLE / POSTBURN: nothing to do

    if (strcmp(s, "FIRE") == 0) {
        if (_state == STATE_IDLE) {
            _tryStartCountdown(now);
        } else {
            Serial.println("[ARROW] FIRE refused: post-burn monitoring still running, wait for IDLE");
        }
    } else if (strcmp(s, "STATUS") == 0) {
        printSenseStatus();
    } else if (strcmp(s, "ABORT") == 0) {
        Serial.println("[ARROW] nothing to abort");
    } else if (strcmp(s, "HELP") == 0 || strcmp(s, "?") == 0) {
        _printHelp();
    } else {
        Serial.printf("[ARROW] unknown command '%s'\n", s);
        _printHelp();
    }
}

void StateMachine::_printHelp() {
    Serial.println("[ARROW] commands: FIRE (start the 30 s countdown), STATUS, ABORT, HELP. "
                   "During a countdown or pulse, ANY input aborts.");
}

void StateMachine::printSenseStatus() const {
    Serial.printf("[ARROW] key=%s bus=%.2f V battery=%.2f V  J9=%s (%.2f V)  J10=%s (%.2f V)\n",
                  _sense.keyOn() ? "ON" : "OFF",
                  _sense.busMv() / 1000.0f, _sense.batteryMv() / 1000.0f,
                  PyroSense::contName(_sense.continuity(0)), _sense.contMv(0) / 1000.0f,
                  PyroSense::contName(_sense.continuity(1)), _sense.contMv(1) / 1000.0f);
}

// ── Transitions ──────────────────────────────────────────────────────────────
void StateMachine::_tryStartCountdown(uint32_t now) {
    // setup() halts when the timer is missing, so this cannot normally be reached. It is
    // checked here as well so a countdown can never start that would be refused at T-0.
    if (!_ignition.cutoffReady()) {
        Serial.println("[ARROW] FIRE refused: the pulse cutoff timer was not created at boot. "
                       "Reboot the stand.");
        return;
    }
    if (!_sense.keyOn()) {
        Serial.printf("[ARROW] FIRE refused: arm key is OFF (pyro bus %.2f V)\n",
                      _sense.busMv() / 1000.0f);
        return;
    }
    if (_sense.busMv() < PYRO_MIN_MV) {
        Serial.printf("[ARROW] FIRE refused: pyro bus %.2f V is below %.1f V (PYRO_LOW)\n",
                      _sense.busMv() / 1000.0f, PYRO_MIN_MV / 1000.0f);
        return;
    }
    const uint8_t mask = _sense.goodChannelMask();
    if (mask == 0) {
        Serial.printf("[ARROW] FIRE refused: no igniter continuity (J9 %s, J10 %s)\n",
                      PyroSense::contName(_sense.continuity(0)),
                      PyroSense::contName(_sense.continuity(1)));
        return;
    }

    _fireMask = mask;
    _countdownStartMs = now;
    _setState(STATE_COUNTDOWN);
    Serial.printf("[ARROW] countdown started: %lu s, will fire %s%s%s. ANY input aborts; "
                  "so does turning the arm key OFF.\n",
                  (unsigned long)COUNTDOWN_DURATION_S,
                  (mask & PYRO_CH1) ? "J9" : "",
                  (mask == (PYRO_CH1 | PYRO_CH2)) ? " + " : "",
                  (mask & PYRO_CH2) ? "J10" : "");
    if (mask != (PYRO_CH1 | PYRO_CH2)) {
        Serial.printf("[ARROW] note: %s is %s and will NOT be fired\n",
                      (mask & PYRO_CH1) ? "J10" : "J9",
                      PyroSense::contName(_sense.continuity((mask & PYRO_CH1) ? 1 : 0)));
    }
}

void StateMachine::_abortCountdown(const char* reason) {
    forceSafe();
    Serial.printf("[ARROW] countdown ABORTED: %s\n", reason);
}

void StateMachine::_cutPulse(const char* reason) {
    // Gates LOW now. The capture window is left alone, so the rest of the burn (if the
    // motor lit) is still recorded and the state still runs FIRING -> POSTBURN -> IDLE.
    _ignition.forceSafe();
    g_pulseCutUs.store(micros(), std::memory_order_release);
    Serial.printf("[ARROW] pulse CUT: %s. Capture continues. Treat the motor as a possible "
                  "hang-fire.\n", reason);
}

void StateMachine::update() {
    _ignition.update();          // redundant backup for the esp_timer pulse cutoff

    const uint32_t now = millis();
    _sense.update(now);
    _leds.updateStatus(_state);

    const bool input = _pollSerial(now);

    switch (_state) {

        case STATE_IDLE:
            break;   // FIRE is handled in _handleLine()

        case STATE_COUNTDOWN:
        case STATE_WARNING: {
            if (input)            { _abortCountdown("serial input"); break; }
            if (!_sense.keyOn())  { _abortCountdown("arm key OFF");  break; }
            const uint8_t lost = _fireMask & (uint8_t)~_sense.goodChannelMask();
            if (lost) {
                _abortCountdown((lost & PYRO_CH1) ? "continuity lost on J9"
                                                  : "continuity lost on J10");
                break;
            }

            const uint32_t elapsed = now - _countdownStartMs;
            if (_state == STATE_COUNTDOWN) {
                if (elapsed >= (COUNTDOWN_DURATION_S - WARNING_DURATION_S) * 1000UL) {
                    _setState(STATE_WARNING);
                    Serial.println("[ARROW] WARNING — 5 s to fire — any input aborts");
                }
                break;
            }
            if (elapsed >= COUNTDOWN_DURATION_S * 1000UL) {
                // Publish the capture window BEFORE energising the gates, so the SD
                // task can never see ignition-era frames without a window to match
                // them against. Both ends are known now: STATE_FIRING is held for
                // exactly FIRE_CAPTURE_DURATION_S regardless of the MOSFET pulse.
                const uint32_t t0 = micros();
                g_fireStartUs.store(t0, std::memory_order_relaxed);
                g_fireEndUs.store(t0 + FIRE_CAPTURE_DURATION_S * 1000000UL,
                                  std::memory_order_relaxed);
                g_fireChannels.store(_fireMask, std::memory_order_relaxed);
                g_pulseCutUs.store(0, std::memory_order_relaxed);
                g_burstPending.store(true, std::memory_order_release);

                if (!_ignition.fire(DEFAULT_FIRE_PULSE_MS, _fireMask)) {
                    // Only possible if the hardware cutoff timer could not be armed.
                    // The gates never went live.
                    forceSafe();
                    Serial.println("[ARROW] !! FIRE FAILED: the pulse cutoff timer could not "
                                   "be armed, gates stayed LOW. Back to IDLE.");
                    break;
                }
                _fireCaptureStartMs = millis();
                _cutNoticePrinted = false;
                _setState(STATE_FIRING);
                Serial.println("[ARROW] FIRE");
            }
            break;
        }

        case STATE_FIRING:
            if (_ignition.isFiring()) {
                if (input)                 _cutPulse("serial input");
                else if (!_sense.keyOn())  _cutPulse("arm key OFF / pyro bus collapsed");
            } else if (input && !_cutNoticePrinted) {
                Serial.println("[ARROW] pulse already over; the capture runs to the end");
                _cutNoticePrinted = true;
            }
            // Hold the capture window for FIRE_CAPTURE_DURATION_S regardless of the
            // MOSFET pulse length — the gates are lowered independently by the
            // esp_timer cutoff inside Ignition.
            if (now - _fireCaptureStartMs >= FIRE_CAPTURE_DURATION_S * 1000UL) {
                _postburnStartMs = now;
                _setState(STATE_POSTBURN);
                Serial.println("[ARROW] burst capture complete — post-burn monitoring");
            }
            break;

        case STATE_POSTBURN:
            if (now - _postburnStartMs >= POSTBURN_DURATION_S * 1000UL) {
                _setState(STATE_IDLE);
                Serial.println("[ARROW] post-burn complete — idle");
            }
            break;

        default:
            // Unreachable, but an unknown state must never leave the gates live.
            forceSafe();
            break;
    }
}

void StateMachine::forceSafe() {
    _ignition.forceSafe();
    g_burstPending.store(false, std::memory_order_release);
    _setState(STATE_IDLE);
}
