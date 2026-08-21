// state_machine.cpp — Standalone button-driven ignition state machine.

#include "state_machine.h"
#include "shared_state.h"

StateMachine::StateMachine(Ignition& ignition, LEDs& leds)
    : _ignition(ignition), _leds(leds),
      _state(STATE_IDLE),
      _countdownStartMs(0),
      _fireCaptureStartMs(0),
      _postburnStartMs(0),
      _rawPrev(digitalRead(BUTTON_PIN) == LOW),
      _buttonPressed(digitalRead(BUTTON_PIN) == LOW),
      _debounceEndMs(millis() + 500),   // 500 ms startup grace — ignore boot glitches
      _lockoutEndMs(millis() + 500)
{
    g_state.store(STATE_IDLE, std::memory_order_release);
}

void StateMachine::_setState(uint8_t s) {
    _state = s;
    g_state.store(s, std::memory_order_release);
}

bool StateMachine::_pollButton(uint32_t now) {
    // INPUT_PULLUP -> pressed = LOW.
    const bool raw = (digitalRead(BUTTON_PIN) == LOW);
    if (raw != _rawPrev) {
        _debounceEndMs = now + 50;   // restart the stability timer on any change
        _rawPrev = raw;
        return false;
    }
    if (now < _debounceEndMs) return false;

    if (raw && !_buttonPressed && (int32_t)(now - _lockoutEndMs) >= 0) {
        _buttonPressed = true;
        _lockoutEndMs  = now + 300;  // ignore further presses for 300 ms
        return true;                 // confirmed new press
    }
    if (!raw && _buttonPressed) {
        _buttonPressed = false;      // confirmed release
    }
    return false;
}

void StateMachine::update() {
    _ignition.update();          // redundant backup for the esp_timer pulse cutoff
    _leds.updateStatus(_state);

    const uint32_t now     = millis();
    const bool     pressed = _pollButton(now);

    switch (_state) {

        case STATE_IDLE:
            if (pressed) {
                _countdownStartMs = now;
                _setState(STATE_COUNTDOWN);
                Serial.println("[ARROW] countdown started — press again to cancel");
            }
            break;

        case STATE_COUNTDOWN: {
            if (pressed) {
                _setState(STATE_IDLE);
                Serial.println("[ARROW] countdown cancelled");
                break;
            }
            const uint32_t elapsed = now - _countdownStartMs;
            if (elapsed >= (COUNTDOWN_DURATION_S - WARNING_DURATION_S) * 1000UL) {
                _setState(STATE_WARNING);
                Serial.println("[ARROW] WARNING — 5 s to fire — press to cancel");
            }
            break;
        }

        case STATE_WARNING: {
            if (pressed) {
                _setState(STATE_IDLE);
                Serial.println("[ARROW] countdown cancelled");
                break;
            }
            const uint32_t elapsed = now - _countdownStartMs;
            if (elapsed >= COUNTDOWN_DURATION_S * 1000UL) {
                // Publish the capture window BEFORE energising the gates, so the SD
                // task can never see ignition-era frames without a window to match
                // them against. Both ends are known now: STATE_FIRING is held for
                // exactly FIRE_CAPTURE_DURATION_S regardless of the MOSFET pulse.
                const uint32_t t0 = micros();
                g_fireStartUs.store(t0, std::memory_order_relaxed);
                g_fireEndUs.store(t0 + FIRE_CAPTURE_DURATION_S * 1000000UL,
                                  std::memory_order_relaxed);
                g_burstPending.store(true, std::memory_order_release);

                _ignition.fire(DEFAULT_FIRE_PULSE_MS);
                _fireCaptureStartMs = millis();
                _setState(STATE_FIRING);
                Serial.println("[ARROW] FIRE");
            }
            break;
        }

        case STATE_FIRING:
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
