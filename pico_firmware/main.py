"""
Entry point. Initialises all subsystems and launches dual-core operation.
Core 1: ADS1262 read loop — pushes (timestamp_us, raw_counts) into sample_queue.
Core 0: StateMachine update loop — drains queue, handles BT comms, manages state.
"""
import _thread
import time
import struct
from machine import SPI, Pin, Timer
from config import *
from ads1262 import ADS1262
from calibration import load_calibration
from ignition import Ignition
from comms import BTComms, build_packet
from state_machine import StateMachine
from leds import LEDs
from watchdog import init_watchdog, feed_watchdog


# Shared sample queue between cores
sample_queue = []
_queue_lock = _thread.allocate_lock()


def core1_adc_loop(adc: ADS1262) -> None:
    """
    Core 1 loop: read ADS1262 continuously, append to sample_queue.
    Never touches BT/comms/state machine — only appends to queue.
    """
    try:
        adc.start_continuous()
        
        while True:
            try:
                raw_counts = adc.read_data()
                timestamp_us = time.ticks_us()
                
                # Append to queue with lock
                _queue_lock.acquire()
                try:
                    if len(sample_queue) < QUEUE_DEPTH:
                        sample_queue.append((timestamp_us, raw_counts))
                finally:
                    _queue_lock.release()
                
                # Small delay to prevent Core 0 starvation
                time.sleep_ms(1)
            except ValueError:
                # CRC error; skip this sample
                pass
            except Exception:
                # Unexpected error; try to continue
                pass
    except Exception:
        pass


def main() -> None:
    """
    Core 0: Main state machine and comms loop.
    Initialize all subsystems, start Core 1, then run state machine update loop.
    """
    # Initialize watchdog first (safety)
    init_watchdog()

    # Initialize subsystems
    adc = ADS1262(0, SPI_CS, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN)
    ignition = Ignition()
    bt = BTComms()
    leds = LEDs()

    # Initialize state machine
    state_machine = StateMachine(bt, ignition, leds)

    # Start Core 1 ADC loop
    _thread.start_new_thread(core1_adc_loop, (adc,))

    # Main Core 0 loop: process state machine and send data
    last_status_time = time.ticks_ms()
    status_interval_ms = 500

    try:
        while True:
            # Drain sample queue and send PKT_DATA for each
            _queue_lock.acquire()
            try:
                while sample_queue:
                    timestamp_us, raw_counts = sample_queue.pop(0)

                    # Send PKT_DATA in the shared wire order:
                    # [timestamp_us:uint32 LE][raw_adc:int32 LE][state:uint8]
                    payload = struct.pack(
                        '<IiB',
                        timestamp_us & 0xFFFFFFFF,
                        raw_counts,
                        state_machine.state,
                    )
                    bt.send_packet(PKT_DATA, payload)
            finally:
                _queue_lock.release()

            # Send status heartbeat every 500ms
            now = time.ticks_ms()
            if time.ticks_diff(now, last_status_time) >= status_interval_ms:
                state_machine._send_status()
                last_status_time = now

            # Update state machine
            adc_sample = None
            _queue_lock.acquire()
            try:
                if sample_queue:
                    adc_sample = sample_queue[-1][1]  # Latest sample
            finally:
                _queue_lock.release()
            state_machine.update(adc_sample)

            # Feed watchdog
            feed_watchdog()

            # Small delay to prevent busy-loop
            time.sleep_ms(10)

    except Exception as e:
        # Emergency safe on uncaught exception
        ignition.force_safe()
        leds.all_off()
        raise


if __name__ == "__main__":
    main()
