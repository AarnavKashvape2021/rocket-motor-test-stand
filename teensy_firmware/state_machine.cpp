// state_machine.cpp — Standalone button-driven ignition state machine.

#include "state_machine.h"
#include "watchdog.h"
#include "sd_logger.h"
extern SDLogger logger;

StateMachine::StateMachine(Ignition& ignition, LEDs& leds)
    : state(STATE_IDLE),
      _ignition(ignition), _leds(leds),
      _countdownStartMs(0),
      _lastButtonReading(HIGH),  // INPUT_PULLUP: unpressed = HIGH
      _debounceEndMs(0),
      _buttonState(HIGH)
{
}

void StateMachine::update(bool hasRaw, int32_t latestRaw) {
    (void)hasRaw;
    (void)latestRaw;

    feedWatchdog();
    _ignition.update();
    _leds.updateStatus(state, CONT_GOOD, 0);

    uint32_t now = millis();

    // 50 ms button debounce — detect falling edge (press = LOW with INPUT_PULLUP)
    bool raw = digitalRead(BUTTON_PIN);
    if (raw != _lastButtonReading) {
        _debounceEndMs     = now + 50;
        _lastButtonReading = raw;
    }
    bool pressed = false;
    if (now >= _debounceEndMs && raw != _buttonState) {
        _buttonState = raw;
        if (_buttonState == LOW) pressed = true;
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
                state = STATE_FIRING;
                _ignition.fire(DEFAULT_FIRE_PULSE_MS);
                Serial.println("[ARROW] FIRE");
            }
            break;
        }

        case STATE_FIRING:
            if (!_ignition.isFiring()) {
                // Normal completion: flush log and return to idle for next test
                logger.flush();
                state = STATE_IDLE;
                Serial.println("[ARROW] fire complete — returning to idle");
            }
            break;
    }
}

void StateMachine::_forceSafe() {
    _ignition.forceSafe();
    logger.close();
    state = STATE_IDLE;
}
