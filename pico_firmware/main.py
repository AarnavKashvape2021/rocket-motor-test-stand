"""
Entry point. Initialises all subsystems and launches dual-core operation.
Core 1: ADS1262 read loop — pushes (timestamp_us, raw_counts) into sample_queue.
Core 0: StateMachine update loop — drains queue, handles BT comms, manages state.
"""
import _thread
import time
import struct
from config import *
from ads1262 import ADS1262
from calibration import load_calibration
from ignition import Ignition
from comms import BTComms
from state_machine import StateMachine
from leds import LEDs
from watchdog import init_watchdog, feed_watchdog


# Shared sample queue between cores (plain list; snapshot-and-clear under lock)
sample_queue = []
_queue_lock = _thread.allocate_lock()


def core1_adc_loop(adc: ADS1262) -> None:
    """
    Core 1 loop: read ADS1262 continuously, append to sample_queue.
    read_data() blocks on DRDY — natural rate limiting, no sleep needed.
    Never touches BT/comms/state machine — only appends to queue.
    """
    try:
        adc.start_continuous()

        while True:
            try:
                raw_counts = adc.read_data()  # blocks until DRDY asserts
                timestamp_us = time.ticks_us()

                _queue_lock.acquire()
                try:
                    if len(sample_queue) < QUEUE_DEPTH:
                        sample_queue.append((timestamp_us, raw_counts))
                finally:
                    _queue_lock.release()
            except ValueError:
                # CRC error; skip this sample
                pass
            except Exception:
                pass
    except Exception:
        pass


def main() -> None:
    """
    Core 0: Main state machine and comms loop.
    Initialize all subsystems, start Core 1, then run state machine update loop.
    """
    init_watchdog()

    adc = ADS1262(0, SPI_CS, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN)
    ignition = Ignition()
    bt = BTComms()
    leds = LEDs()

    state_machine = StateMachine(bt, ignition, leds)

    _thread.start_new_thread(core1_adc_loop, (adc,))

    last_status_time = time.ticks_ms()
    status_interval_ms = 500

    try:
        while True:
            # Snapshot the queue atomically, then release the lock before any BT writes.
            # This prevents BT blocking from starving Core 1.
            _queue_lock.acquire()
            try:
                snapshot = sample_queue[:]
                sample_queue.clear()
                # Peek latest sample for state machine (same critical section)
                adc_sample = snapshot[-1][1] if snapshot else None
            finally:
                _queue_lock.release()

            # Send PKT_DATA for each snapshot entry — lock is NOT held here
            for timestamp_us, raw_counts in snapshot:
                payload = struct.pack(
                    '<IiB',
                    timestamp_us & 0xFFFFFFFF,
                    raw_counts,
                    state_machine.state,
                )
                bt.send_packet(PKT_DATA, payload)

            # Send status heartbeat every 500 ms
            now = time.ticks_ms()
            if time.ticks_diff(now, last_status_time) >= status_interval_ms:
                state_machine._send_status()
                last_status_time = now

            state_machine.update(adc_sample)
            feed_watchdog()
            time.sleep_ms(10)

    except Exception as e:
        ignition.force_safe()
        leds.all_off()
        raise


if __name__ == "__main__":
    main()
