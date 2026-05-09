"""
Ignition MOSFET control and continuity checking.
MOSFET gate pin (MOSFET_GATE_PIN) must default LOW on Pico boot.
A 10kΩ pull-down on the gate ensures safe state during boot/reset.
"""
import time
from machine import Pin, ADC, Timer
from config import *


class Ignition:
    """MOSFET control and continuity checking."""

    def __init__(self):
        """Initialize ignition subsystem."""
        # MOSFET gate: start LOW (safe)
        self.gate = Pin(MOSFET_GATE_PIN, Pin.OUT)
        self.gate.value(0)

        # Continuity ADC on pin 26 (ADC0)
        self.continuity_adc = ADC(Pin(CONTINUITY_PIN))

        # Safety flags
        self._is_firing = False
        self._fire_timer = None

    def check_continuity(self) -> int:
        """
        Read continuity ADC and classify.

        Returns:
            CONT_GOOD, CONT_OPEN, CONT_SHORT, or CONT_UNKNOWN
        """
        try:
            # Read ADC multiple times and average
            readings = [self.continuity_adc.read_u16() for _ in range(10)]
            avg = sum(readings) // len(readings)

            # Map 16-bit ADC to 12-bit equivalent for thresholds
            adc_12bit = avg >> 4

            if adc_12bit > CONTINUITY_OPEN_MIN:
                return CONT_OPEN
            elif adc_12bit < CONTINUITY_SHORT_MAX:
                return CONT_SHORT
            elif CONTINUITY_GOOD_MIN <= adc_12bit <= CONTINUITY_GOOD_MAX:
                return CONT_GOOD
            else:
                return CONT_UNKNOWN
        except Exception:
            return CONT_UNKNOWN

    def fire(self, pulse_ms: int) -> None:
        """
        Fire the igniter for pulse_ms milliseconds.
        Pulls gate HIGH to activate MOSFET.

        Args:
            pulse_ms: fire duration in milliseconds
        """
        if self._is_firing:
            return  # Already firing

        self._is_firing = True
        self.gate.value(1)

        # Schedule automatic stop after pulse_ms
        if self._fire_timer:
            self._fire_timer.deinit()

        self._fire_timer = Timer(-1)
        self._fire_timer.init(
            mode=Timer.ONE_SHOT,
            period=pulse_ms,
            callback=lambda t: self._stop_fire()
        )

    def _stop_fire(self) -> None:
        """Internal: stop firing and set gate LOW."""
        self.gate.value(0)
        self._is_firing = False
        if self._fire_timer:
            self._fire_timer.deinit()
            self._fire_timer = None

    def force_safe(self) -> None:
        """
        Emergency safe: pull gate LOW immediately.
        Called on watchdog timeout, BT disconnect, exception, etc.
        """
        self._stop_fire()
        self.gate.value(0)

    def is_firing(self) -> bool:
        """Check if currently firing."""
        return self._is_firing
