"""
LED and buzzer status indicator patterns.
All patterns are non-blocking (use ticks_ms, not sleep).
"""
import time
from machine import Pin, PWM
from config import *


class LEDs:
    """LED and buzzer status indicator management."""

    def __init__(self):
        """Initialize LED pins and buzzer."""
        self.led_red = Pin(LED_RED_PIN, Pin.OUT)
        self.led_green = Pin(LED_GREEN_PIN, Pin.OUT)
        self.led_blue = Pin(LED_BLUE_PIN, Pin.OUT)
        self.buzzer = PWM(Pin(BUZZER_PIN))

        self.led_red.value(0)
        self.led_green.value(0)
        self.led_blue.value(0)

        self._state = STATE_IDLE
        self._continuity = CONT_UNKNOWN
        self._battery_mv = 0
        self._last_toggle = time.ticks_ms()
        self._toggle_period_ms = 500

    def update_status(self, state: int, continuity: int, battery_mv: int) -> None:
        """Update LED/buzzer display based on state."""
        self._state = state
        self._continuity = continuity
        self._battery_mv = battery_mv
        self._update_leds()

    def _update_leds(self) -> None:
        """Update LED pattern based on current state and continuity."""
        now = time.ticks_ms()
        elapsed = time.ticks_diff(now, self._last_toggle)

        # Determine LED states and buzzer tone based on state machine
        if self._state == STATE_IDLE:
            if self._continuity == CONT_GOOD:
                self.led_red.value(0)
                self.led_green.value(1)
                self.led_blue.value(1)
                self.buzzer.duty_u16(0)
            else:
                self.led_red.value(0)
                self.led_green.value(elapsed % 1000 < 500)  # Slow blink
                self.led_blue.value(0)
                if self._continuity == CONT_SHORT:
                    self._beep_short()
                else:
                    self.buzzer.duty_u16(0)

        elif self._state == STATE_ARMED:
            self.led_red.value(elapsed % 250 < 125)  # Fast blink 4Hz
            self.led_green.value(0)
            self.led_blue.value(1)
            self._beep_slow()

        elif self._state == STATE_FIRING:
            self.led_red.value(1)
            self.led_green.value(0)
            self.led_blue.value(1)
            self._beep_continuous()

        elif self._state == STATE_COOLDOWN:
            self.led_red.value(0)
            self.led_green.value(elapsed % 1000 < 500)  # Slow blink
            self.led_blue.value(1)
            self.buzzer.duty_u16(0)

        elif self._state == STATE_FAULT:
            self.led_red.value(elapsed % 200 < 100)  # Alternating
            self.led_green.value(not self.led_red.value())
            self.led_blue.value(0)
            self._beep_rapid()

    def _beep_short(self) -> None:
        """Short beep."""
        self.buzzer.freq(2000)
        self.buzzer.duty_u16(30000)

    def _beep_slow(self) -> None:
        """Slow beep (1Hz)."""
        now = time.ticks_ms()
        if (now // 500) % 2 == 0:
            self.buzzer.freq(2000)
            self.buzzer.duty_u16(30000)
        else:
            self.buzzer.duty_u16(0)

    def _beep_fast(self) -> None:
        """Fast beep (4Hz)."""
        now = time.ticks_ms()
        if (now // 125) % 2 == 0:
            self.buzzer.freq(2000)
            self.buzzer.duty_u16(30000)
        else:
            self.buzzer.duty_u16(0)

    def _beep_continuous(self) -> None:
        """Continuous tone."""
        self.buzzer.freq(2000)
        self.buzzer.duty_u16(30000)

    def _beep_rapid(self) -> None:
        """Rapid beeps on fault."""
        now = time.ticks_ms()
        if (now // 100) % 2 == 0:
            self.buzzer.freq(1500)
            self.buzzer.duty_u16(30000)
        else:
            self.buzzer.duty_u16(0)

    def all_off(self) -> None:
        """Turn off all LEDs and buzzer."""
        self.led_red.value(0)
        self.led_green.value(0)
        self.led_blue.value(0)
        self.buzzer.duty_u16(0)
