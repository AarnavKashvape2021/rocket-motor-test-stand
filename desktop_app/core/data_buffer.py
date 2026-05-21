"""
Ring buffer for storing incoming thrust data.
Backed by numpy arrays for fast append and analysis.
Thread-safe: CommsThread writes, GUI thread reads.
"""
import numpy as np
from threading import Lock
from core.config_shared import *


class DataBuffer:
    """Thread-safe ring buffer for time-series thrust data."""

    def __init__(self, max_seconds: int = RING_BUFFER_S, sps: int = ADS_DATA_RATE_SPS):
        self.max_seconds = max_seconds
        self.sps = sps
        self.max_samples = max_seconds * sps

        self.timestamps_s = np.zeros(self.max_samples, dtype=np.float64)
        self.force_n = np.zeros(self.max_samples, dtype=np.float32)

        self.write_idx = 0
        self.count = 0
        self._lock = Lock()

    def append(self, timestamp_us: int, raw_adc: int, calibration: dict) -> None:
        """
        Append a sample to the buffer.

        Args:
            timestamp_us: microsecond timestamp
            raw_adc: raw 32-bit ADC count
            calibration: {'offset': int, 'scale': float}
        """
        with self._lock:
            timestamp_s = timestamp_us / 1e6
            delta = raw_adc - calibration['offset']
            force_n = delta * calibration['scale']

            self.timestamps_s[self.write_idx] = timestamp_s
            self.force_n[self.write_idx] = force_n

            self.write_idx = (self.write_idx + 1) % self.max_samples
            if self.count < self.max_samples:
                self.count += 1

    def _unwrap(self) -> tuple[np.ndarray, np.ndarray]:
        """
        Return a chronological copy of all valid buffered data.

        Copies raw segments under the lock; concatenation (if needed) happens
        after the lock is released to keep the critical section short.
        """
        with self._lock:
            cnt = self.count
            wi = self.write_idx
            if cnt == 0:
                return np.array([]), np.array([])

            if cnt < self.max_samples:
                # Buffer has not yet wrapped — valid data is in [0:cnt]
                return self.timestamps_s[:cnt].copy(), self.force_n[:cnt].copy()
            elif wi == 0:
                # Full and write pointer just wrapped to start — copy whole arrays
                return self.timestamps_s.copy(), self.force_n.copy()
            else:
                # Wrapped — stitch [wi:] + [:wi]; copy segments under lock,
                # concatenate outside once the lock is released
                ts_tail = self.timestamps_s[wi:].copy()
                ts_head = self.timestamps_s[:wi].copy()
                fn_tail = self.force_n[wi:].copy()
                fn_head = self.force_n[:wi].copy()
                wrapped = True

        # Lock released — now safe to allocate and concatenate
        return (np.concatenate([ts_tail, ts_head]),
                np.concatenate([fn_tail, fn_head]))

    def get_latest(self, window_s: float) -> tuple:
        """
        Get data from the last window_s seconds.

        Returns:
            (timestamps_s, force_n) as numpy arrays
        """
        ts, fn = self._unwrap()
        if len(ts) == 0:
            return ts, fn
        latest_time = ts[-1]
        mask = ts >= (latest_time - window_s)
        return ts[mask], fn[mask]

    def get_all(self) -> tuple:
        """Get all data in the buffer in chronological order."""
        return self._unwrap()

    def clear(self) -> None:
        """Clear the buffer."""
        with self._lock:
            self.write_idx = 0
            self.count = 0
            self.timestamps_s.fill(0)
            self.force_n.fill(0)
