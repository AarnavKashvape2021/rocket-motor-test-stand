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
        """
        Initialize ring buffer.

        Args:
            max_seconds: buffer size in seconds
            sps: samples per second
        """
        self.max_seconds = max_seconds
        self.sps = sps
        self.max_samples = max_seconds * sps

        # Pre-allocate numpy arrays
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
            # Convert timestamp
            timestamp_s = timestamp_us / 1e6

            # Apply calibration
            delta = raw_adc - calibration['offset']
            force_n = delta * calibration['scale']

            # Write to circular buffer
            self.timestamps_s[self.write_idx] = timestamp_s
            self.force_n[self.write_idx] = force_n

            self.write_idx = (self.write_idx + 1) % self.max_samples
            if self.count < self.max_samples:
                self.count += 1

    def get_latest(self, window_s: float) -> tuple:
        """
        Get data from the last window_s seconds.

        Returns:
            (timestamps_s, force_n) as numpy arrays
        """
        with self._lock:
            if self.count == 0:
                return np.array([]), np.array([])

            # Get a copy of the circular buffer data
            if self.write_idx == 0 and self.count < self.max_samples:
                # Buffer hasn't wrapped yet
                end_idx = self.count
                data_timestamps = self.timestamps_s[:end_idx].copy()
                data_force = self.force_n[:end_idx].copy()
            elif self.write_idx == 0 and self.count >= self.max_samples:
                # Buffer full and just wrapped
                data_timestamps = self.timestamps_s.copy()
                data_force = self.force_n.copy()
            else:
                # Buffer has wrapped
                data_timestamps = np.concatenate([
                    self.timestamps_s[self.write_idx:self.count],
                    self.timestamps_s[:self.write_idx]
                ]).copy()
                data_force = np.concatenate([
                    self.force_n[self.write_idx:self.count],
                    self.force_n[:self.write_idx]
                ]).copy()

            # Find samples within window
            if len(data_timestamps) == 0:
                return np.array([]), np.array([])

            latest_time = data_timestamps[-1]
            earliest_time = latest_time - window_s

            mask = data_timestamps >= earliest_time
            return data_timestamps[mask], data_force[mask]

    def get_all(self) -> tuple:
        """Get all data in the buffer."""
        with self._lock:
            if self.count == 0:
                return np.array([]), np.array([])

            if self.write_idx == 0 and self.count < self.max_samples:
                end_idx = self.count
                return (self.timestamps_s[:end_idx].copy(),
                        self.force_n[:end_idx].copy())
            else:
                data_timestamps = np.concatenate([
                    self.timestamps_s[self.write_idx:self.count],
                    self.timestamps_s[:self.write_idx]
                ]).copy()
                data_force = np.concatenate([
                    self.force_n[self.write_idx:self.count],
                    self.force_n[:self.write_idx]
                ]).copy()
                return data_timestamps, data_force

    def clear(self) -> None:
        """Clear the buffer."""
        with self._lock:
            self.write_idx = 0
            self.count = 0
            self.timestamps_s.fill(0)
            self.force_n.fill(0)
