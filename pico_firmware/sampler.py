"""
Dual-channel ADS1262 sampler with filter pipeline.
Owns the ADS1262 instance. Core 1 calls tick() when DRDY asserts.
"""
import time
from collections import namedtuple
from config import *

SampleRecord = namedtuple(
    'SampleRecord',
    ['channel', 'timestamp_us', 'raw', 'filtered', 'status', 'clip_flag', 'pga_clip']
)

_IIR_ALPHA = [
    2 * 3.14159265 * LOADCELL_LPF_HZ / (2 * 3.14159265 * LOADCELL_LPF_HZ + 3600.0),
    2 * 3.14159265 * PRESSURE_LPF_HZ  / (2 * 3.14159265 * PRESSURE_LPF_HZ  + 3600.0),
]


class Sampler:
    def __init__(self, adc):
        self._adc = adc
        self._init_state()
        self._boot_sequence()

    def _init_state(self):
        self._offset      = [0, 0]
        self._iir_state   = [0.0, 0.0]
        self._median_buf  = [[0.0] * MEDIAN_WINDOW, [0.0] * MEDIAN_WINDOW]
        self._median_idx  = [0, 0]

    def _boot_sequence(self):
        self._adc.verify_id()
        self._adc.sfocal()
        self._adc.start_continuous()
        self._collect_zero_samples()

    def _collect_zero_samples(self):
        for ch in (CH_LOADCELL, CH_PRESSURE):
            self._adc.set_channel(ch)
            self._adc.set_data_rate(0)          # 400 SPS for lower noise
            time.sleep(0.5)
            total, count = 0, 0
            for _ in range(ZERO_SAMPLE_COUNT):
                try:
                    raw, _ = self._adc.read_data()
                    total += raw
                    count += 1
                except (ValueError, RuntimeError):
                    pass
            self._offset[ch] = total // count if count else 0
            for _ in range(ZERO_SAMPLE_COUNT):
                self._median_filter(ch, 0.0)
                self._iir_filter(ch, 0.0)
        self._adc.set_channel(CH_LOADCELL)
        self._adc.set_data_rate(2)              # back to 7200 SPS

    def tick(self) -> SampleRecord:
        raw, status = self._adc.read_data()
        ch = self._adc.current_channel
        self._adc.set_channel(CH_PRESSURE if ch == CH_LOADCELL else CH_LOADCELL)
        ts_us = time.ticks_us()

        corrected  = float(raw - self._offset[ch])
        median_out = self._median_filter(ch, corrected)
        iir_out    = self._iir_filter(ch, median_out)
        clipped, clip_flag = self._clip(ch, iir_out)
        pga_clip   = bool(status & 0x30)  # PGAH_ALM | PGAL_ALM

        return SampleRecord(ch, ts_us, raw, clipped, status, clip_flag, pga_clip)

    def _median_filter(self, ch: int, value: float) -> float:
        buf = self._median_buf[ch]
        idx = self._median_idx[ch]
        buf[idx] = value
        self._median_idx[ch] = (idx + 1) % MEDIAN_WINDOW
        return sorted(buf)[MEDIAN_WINDOW // 2]

    def _iir_filter(self, ch: int, value: float) -> float:
        alpha = _IIR_ALPHA[ch]
        self._iir_state[ch] = alpha * value + (1.0 - alpha) * self._iir_state[ch]
        return self._iir_state[ch]

    def _clip(self, ch: int, value: float) -> tuple:
        lo = float(LOADCELL_CLIP_MIN if ch == CH_LOADCELL else PRESSURE_CLIP_MIN)
        hi = float(LOADCELL_CLIP_MAX if ch == CH_LOADCELL else PRESSURE_CLIP_MAX)
        clipped = max(lo, min(hi, value))
        return clipped, (clipped != value)
