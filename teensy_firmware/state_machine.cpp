// state_machine.cpp — Standalone button-driven ignition state machine.

#include "state_machine.h"
#include "watchdog.h"
#include "sd_logger.h"
extern SDLogger logger;

StateMachine::StateMachine(Ignition& ignition, LEDs& leds)
    : state(STATE_IDLE),
      _ignition(ignition), _leds(leds),
      _countdownStartMs(0),
      _fireCaptureStartMs(0),
      _postburnStartMs(0),
      _rawPrev(digitalRead(BUTTON_PIN) == LOW),
      _buttonPressed(digitalRead(BUTTON_PIN) == LOW),
      _debounceEndMs(millis() + 500),   // 500 ms startup grace — ignore boot glitches
      _lockoutEndMs(millis() + 500)
{
}

void StateMachine::update(bool hasRaw, int32_t latestRaw) {
    (void)hasRaw;
    (void)latestRaw;

    feedWatchdog();
    _ignition.update();
    _leds.updateStatus(state, CONT_GOOD, 0);

    uint32_t now = millis();

    // Button debounce: 50 ms stability window + 300 ms inter-press lockout.
    // INPUT_PULLUP → pressed = LOW.
    bool raw = (digitalRead(BUTTON_PIN) == LOW);  // true = pressed
    if (raw != _rawPrev) {
        _debounceEndMs = now + 50;   // restart timer on any change
        _rawPrev = raw;
    }
    bool pressed = false;
    if (now >= _debounceEndMs) {
        if (raw && !_buttonPressed && now >= _lockoutEndMs) {
            // Confirmed new press (rising edge of "pressed")
            _buttonPressed = true;
            pressed = true;
            _lockoutEndMs = now + 300;  // ignore further presses for 300 ms
        } else if (!raw && _buttonPressed) {
            // Confirmed release
            _buttonPressed = false;
        }
    }

    switch (state) {

        case STATE_IDLE:
            if (pressed) {
                _countdownStartMs = now;
                state = STATE_COUNTDOWN;
                Serial.println("[ARROW] countdown started — press again to cancel");
            }
            break;

        case STATE_COUNTDOWN: {
            if (pressed) {
                state = STATE_IDLE;
                Serial.println("[ARROW] countdown cancelled");
                break;
            }
            uint32_t elapsed = now - _countdownStartMs;
            if (elapsed >= (COUNTDOWN_DURATION_S - WARNING_DURATION_S) * 1000UL) {
                state = STATE_WARNING;
                Serial.println("[ARROW] WARNING — 5 s to fire — press to cancel");
            }
            break;
        }

        case STATE_WARNING: {
            if (pressed) {
                state = STATE_IDLE;
                Serial.println("[ARROW] countdown cancelled");
                break;
            }
            uint32_t elapsed = now - _countdownStartMs;
            if (elapsed >= COUNTDOWN_DURATION_S * 1000UL) {
                _ignition.fire(DEFAULT_FIRE_PULSE_MS);
                _fireCaptureStartMs = now;
                state = STATE_FIRING;
                Serial.println("[ARROW] FIRE");
            }
            break;
        }

        case STATE_FIRING:
            // Hold burst capture for FIRE_CAPTURE_DURATION_S regardless of MOSFET pulse length.
            // The ignition.update() handles MOSFET gate timing automatically.
            if (now - _fireCaptureStartMs >= FIRE_CAPTURE_DURATION_S * 1000UL) {
                _postburnStartMs = now;
                state = STATE_POSTBURN;
                Serial.println("[ARROW] burst capture complete — post-burn monitoring");
            }
            break;

        case STATE_POSTBURN:
            if (now - _postburnStartMs >= POSTBURN_DURATION_S * 1000UL) {
                logger.flush();
                state = STATE_IDLE;
                Serial.println("[ARROW] post-burn complete — idle");
            }
            break;
    }
}

void StateMachine::_forceSafe() {
    _ignition.forceSafe();
    logger.close();
    state = STATE_IDLE;
}
