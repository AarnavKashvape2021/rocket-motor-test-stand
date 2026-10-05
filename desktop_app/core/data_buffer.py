"""
Ring buffer for storing incoming sensor data: thrust, pressure, and thermal.
Thread-safe: CommsThread writes, GUI thread reads.
"""
import math
import numpy as np
from threading import Lock
from core.config_shared import RING_BUFFER_S, ADS_DATA_RATE_SPS

# Each channel gets roughly half the total DRDY rate when alternating
_CH_SPS = ADS_DATA_RATE_SPS // 2


class DataBuffer:
    """Thread-safe ring buffer for thrust (N), pressure (Pa), and thermal (°C) data."""

    def __init__(self, max_seconds: int = RING_BUFFER_S):
        cap = max_seconds * _CH_SPS

        # Thrust channel (CH_LOADCELL) — force in N
        self._ts_thrust  = np.zeros(cap, dtype=np.float64)
        self._fn_thrust  = np.zeros(cap, dtype=np.float32)
        self._wi_thrust  = 0
        self._cnt_thrust = 0

        # Pressure channel (CH_STRAIN) — Pa
        self._ts_press = np.zeros(cap, dtype=np.float64)
        self._pa_press = np.zeros(cap, dtype=np.float32)
        self._wi_press  = 0
        self._cnt_press = 0

        # Latest thermal readings — NaN until first PKT_THERMAL arrives
        self.thermal_mlx_obj = math.nan
        self.thermal_mlx_amb = math.nan
        self.thermal_therm   = math.nan

        self._lock = Lock()

    @property
    def count(self) -> int:
        return self._cnt_thrust

    # ── Write API (called from CommsThread) ──────────────────────────────────

    def append_thrust(self, timestamp_us: int, force_n: float) -> None:
        with self._lock:
            cap = len(self._ts_thrust)
            self._ts_thrust[self._wi_thrust] = timestamp_us / 1e6
            self._fn_thrust[self._wi_thrust] = force_n
            self._wi_thrust = (self._wi_thrust + 1) % cap
            if self._cnt_thrust < cap:
                self._cnt_thrust += 1

    def append_pressure(self, timestamp_us: int, pressure_pa: float) -> None:
        with self._lock:
            cap = len(self._ts_press)
            self._ts_press[self._wi_press] = timestamp_us / 1e6
            self._pa_press[self._wi_press] = pressure_pa
            self._wi_press = (self._wi_press + 1) % cap
            if self._cnt_press < cap:
                self._cnt_press += 1

    def update_thermal(self, mlx_obj: float, mlx_amb: float, therm: float) -> None:
        # Float assignment is atomic in CPython; no lock needed for three scalars
        self.thermal_mlx_obj = mlx_obj
        self.thermal_mlx_amb = mlx_amb
        self.thermal_therm   = therm

    # ── Read API (called from GUI thread) ────────────────────────────────────

    def get_latest_thrust(self, window_s: float) -> tuple:
        ts, fn = self._snapshot('_ts_thrust', '_fn_thrust', '_wi_thrust', '_cnt_thrust')
        return self._window(ts, fn, window_s)

    def get_latest_pressure(self, window_s: float) -> tuple:
        ts, pa = self._snapshot('_ts_press', '_pa_press', '_wi_press', '_cnt_press')
        return self._window(ts, pa, window_s)

    def get_all(self) -> tuple:
        """Return all thrust data in chronological order (used by analysis/exporter)."""
        return self._snapshot('_ts_thrust', '_fn_thrust', '_wi_thrust', '_cnt_thrust')

    def clear(self) -> None:
        with self._lock:
            self._wi_thrust = self._cnt_thrust = 0
            self._wi_press  = self._cnt_press  = 0
            self._ts_thrust.fill(0); self._fn_thrust.fill(0)
            self._ts_press.fill(0);  self._pa_press.fill(0)
            self.thermal_mlx_obj = self.thermal_mlx_amb = self.thermal_therm = math.nan

    # ── Internal helpers ─────────────────────────────────────────────────────

    def _snapshot(self, ts_attr: str, val_attr: str,
                  wi_attr: str, cnt_attr: str) -> tuple:
        """Return a chronological copy of one channel. All reads under the lock."""
        with self._lock:
            ts_arr  = getattr(self, ts_attr)
            val_arr = getattr(self, val_attr)
            wi      = getattr(self, wi_attr)
            cnt     = getattr(self, cnt_attr)
            cap     = len(ts_arr)
            if cnt == 0:
                return np.array([], dtype=np.float64), np.array([], dtype=np.float32)
            if cnt < cap:
                return ts_arr[:cnt].copy(), val_arr[:cnt].copy()
            if wi == 0:
                return ts_arr.copy(), val_arr.copy()
            # Wrapped: copy segments under lock, concatenate after release
            ts_a  = ts_arr[wi:].copy();  ts_b  = ts_arr[:wi].copy()
            val_a = val_arr[wi:].copy(); val_b = val_arr[:wi].copy()
        return np.concatenate([ts_a, ts_b]), np.concatenate([val_a, val_b])

    @staticmethod
    def _window(ts: np.ndarray, vals: np.ndarray, window_s: float) -> tuple:
        if len(ts) == 0:
            return ts, vals
        mask = ts >= ts[-1] - window_s
        return ts[mask], vals[mask]
