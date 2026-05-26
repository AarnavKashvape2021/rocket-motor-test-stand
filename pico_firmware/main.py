"""
Entry point. Dual-core operation.
Core 1: DRDY IRQ + Sampler.tick() -> sample_queue
Core 0: drain queue -> BT PKT_DATA + SD log + state machine
"""
import _thread
import time
import struct
from config import *
from ads1262 import ADS1262
from sampler import Sampler
from sd_logger import SDLogger
from calibration import load_calibration, save_zero_offsets
from ignition import Ignition
from comms import BTComms
from state_machine import StateMachine
from leds import LEDs
from watchdog import init_watchdog, feed_watchdog

sample_queue = []
_queue_lock  = _thread.allocate_lock()

_drdy_ready = bytearray(1)  # [0]=1 when DRDY fires

def _drdy_handler(pin):
    _drdy_ready[0] = 1


def core1_adc_loop(sampler):
    sampler._adc.enable_drdy_irq(_drdy_handler)
    while True:
        if _drdy_ready[0]:
            _drdy_ready[0] = 0
            try:
                record = sampler.tick()
                _queue_lock.acquire()
                try:
                    if len(sample_queue) < QUEUE_DEPTH:
                        sample_queue.append(record)
                finally:
                    _queue_lock.release()
            except Exception:
                pass


def main():
    init_watchdog()

    adc      = ADS1262(0, SPI_CS, ADS_START_PIN, ADS_RESET_PIN, ADS_DRDY_PIN)
    ignition = Ignition()
    bt       = BTComms()
    leds     = LEDs()
    logger   = SDLogger()

    sampler  = Sampler(adc)  # runs boot sequence: verify_id, sfocal, zero samples

    save_zero_offsets(sampler._offset[CH_LOADCELL], sampler._offset[CH_PRESSURE])

    logger.init()

    sm = StateMachine(bt, ignition, leds)
    _thread.start_new_thread(core1_adc_loop, (sampler,))

    last_status_time = time.ticks_ms()
    prev_state = STATE_IDLE

    try:
        while True:
            _queue_lock.acquire()
            try:
                snapshot = sample_queue[:]
                sample_queue.clear()
                latest_raw = snapshot[-1].raw if snapshot else None
            finally:
                _queue_lock.release()

            for rec in snapshot:
                payload = struct.pack(
                    '<IifBBB',
                    rec.timestamp_us & 0xFFFFFFFF,
                    rec.raw,
                    rec.filtered,
                    sm.state,
                    rec.channel,
                    rec.status,
                )
                bt.send_packet(PKT_DATA, payload)
                logger.log_sample((
                    rec.channel, rec.timestamp_us, rec.raw,
                    rec.filtered, rec.status, rec.clip_flag, rec.pga_clip,
                ))

            now = time.ticks_ms()
            if time.ticks_diff(now, last_status_time) >= 500:
                sm._send_status()
                last_status_time = now

            if sm.state == STATE_FIRING and prev_state != STATE_FIRING:
                logger.log_event("IGNITION", time.ticks_us())
            prev_state = sm.state

            sm.update(latest_raw)
            feed_watchdog()
            time.sleep_ms(10)

    except KeyboardInterrupt:
        pass
    except Exception as e:
        ignition.force_safe()
        leds.all_off()
        raise
    finally:
        logger.close()
        ignition.force_safe()


if __name__ == "__main__":
    main()
