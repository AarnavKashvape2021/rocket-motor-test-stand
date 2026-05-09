"""
Hardware and software watchdog management.
Hardware WDT: machine.WDT — must be fed every WATCHDOG_TIMEOUT_S seconds.
If not fed → Pico hard resets. MOSFET gate pull-down ensures safe state on reset.
"""
from machine import WDT
from config import *


_wdt: WDT | None = None


def init_watchdog() -> None:
    """Initialise machine.WDT with WATCHDOG_TIMEOUT_S * 1000 ms timeout."""
    global _wdt
    _wdt = WDT(timeout=WATCHDOG_TIMEOUT_S * 1000)


def feed_watchdog() -> None:
    """Feed the watchdog. Must be called regularly (< WATCHDOG_TIMEOUT_S)."""
    global _wdt
    if _wdt:
        _wdt.feed()
