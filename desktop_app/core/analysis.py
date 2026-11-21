"""
Post-test motor analysis.
All functions operate on numpy arrays (timestamps_s, force_n).
"""
import numpy as np
from scipy.ndimage import median_filter
from core.config_shared import *

# numpy 2.0 renamed trapz -> trapezoid; requirements still allow numpy 1.26.
_trapezoid = getattr(np, "trapezoid", None) or np.trapz

# NAR/TRA motor class boundaries (Newton-seconds)
MOTOR_CLASSES = [
    ('A', 2.5), ('B', 5.0), ('C', 10.0), ('D', 20.0),
    ('E', 40.0), ('F', 80.0), ('G', 160.0), ('H', 320.0),
    ('I', 640.0), ('J', 1280.0), ('K', 2560.0), ('L', 5120.0),
    ('M', 10240.0), ('N', 20480.0), ('O', 40960.0),
]


def smoothed_force(timestamps_s: np.ndarray, force_n: np.ndarray,
                   window_s: float = 0.001) -> np.ndarray:
    """
    Running median over an odd number of samples spanning window_s (minimum 1).

    A median, not a mean: it removes few-sample spikes (igniter switching
    transients, single-sample noise) completely while keeping the burn's
    rising and falling edges where they are. At low sample rates the
    window collapses to 1 sample and the data pass through unchanged.
    """
    force_n = np.asarray(force_n, dtype=float)
    if len(force_n) < 2:
        return force_n.copy()
    dt = float(np.median(np.diff(timestamps_s)))
    n = max(1, int(round(window_s / dt))) if dt > 0 else 1
    n |= 1
    return median_filter(force_n, size=n, mode='nearest')


def detect_burn_window(timestamps_s: np.ndarray, force_n: np.ndarray,
                       threshold_pct: float = BURN_THRESHOLD_PCT,
                       max_gap_s: float = 0.020
                       ) -> tuple[int, int]:
    """
    Detect start and end indices of the burn window.

    The window is the region around the smoothed peak where the smoothed
    force stays above threshold_pct * peak, bridging dips below it that last
    under max_gap_s. Static fire 2 needed both rules: its gate-on spike, 4.3 s
    before ignition, must not open the window, and its thrust dipped to
    -10 N for 3.5 ms during tail-off and then burned for another 77 ms.

    Returns:
        (start_idx, end_idx) indices in the arrays
    """
    if len(force_n) == 0:
        return 0, 0

    sm = smoothed_force(timestamps_s, force_n)
    peak_idx = int(np.argmax(sm))
    if sm[peak_idx] <= 0:
        return 0, 0
    threshold_force = sm[peak_idx] * threshold_pct

    above = np.nonzero(sm > threshold_force)[0]
    dt = float(np.median(np.diff(timestamps_s))) if len(sm) > 1 else 0.0
    max_gap = max(1, int(round(max_gap_s / dt))) if dt > 0 else 1
    # Split the above-threshold samples wherever more than max_gap samples in a
    # row fall below it; the burn is the group that contains the peak.
    splits = np.nonzero(np.diff(above) > max_gap + 1)[0]
    starts = np.r_[above[0], above[splits + 1]]
    ends = np.r_[above[splits], above[-1]]
    group = int(np.searchsorted(starts, peak_idx, side='right')) - 1
    return int(starts[group]), int(ends[group])


def total_impulse(timestamps_s: np.ndarray, force_n: np.ndarray,
                  start_idx: int, end_idx: int) -> float:
    """
    Calculate total impulse (thrust integral) in Newton-seconds.
    Uses trapezoidal integration.
    """
    if start_idx >= end_idx:
        return 0.0

    t = timestamps_s[start_idx:end_idx + 1]
    f = force_n[start_idx:end_idx + 1]

    impulse = _trapezoid(f, t)
    return float(impulse)


def peak_thrust(timestamps_s: np.ndarray, force_n: np.ndarray,
                start_idx: int, end_idx: int) -> tuple[float, float]:
    """
    Get peak thrust and the time at which it occurs.

    The peak is taken from the smoothed force: at 38 kSPS a single sample
    carries about +/-8 N of noise, and one spike would otherwise set it.

    Returns:
        (peak_force_n, peak_time_s)
    """
    if start_idx >= end_idx:
        return 0.0, 0.0

    f = smoothed_force(timestamps_s[start_idx:end_idx + 1], force_n[start_idx:end_idx + 1])
    peak_force = float(np.max(f))
    peak_idx = int(np.argmax(f)) + start_idx
    peak_time_s = float(timestamps_s[peak_idx])

    return peak_force, peak_time_s


def average_thrust(force_n: np.ndarray, start_idx: int, end_idx: int) -> float:
    """Return mean force in Newtons within burn window."""
    if start_idx >= end_idx:
        return 0.0

    f = force_n[start_idx:end_idx + 1]
    return float(np.mean(f))


def burn_time(timestamps_s: np.ndarray, start_idx: int, end_idx: int) -> float:
    """Return burn duration in seconds."""
    if start_idx >= end_idx:
        return 0.0

    t = timestamps_s[start_idx:end_idx + 1]
    return float(t[-1] - t[0])


def classify_motor(impulse_ns: float) -> str:
    """
    Classify motor by total impulse (NAR/TRA classification).

    Returns:
        Motor class letter (e.g., "F", "G", etc.)
    """
    for cls_letter, threshold_ns in MOTOR_CLASSES:
        if impulse_ns < threshold_ns:
            return cls_letter

    return "O+"


def run_full_analysis(timestamps_s: np.ndarray, force_n: np.ndarray) -> dict:
    """
    Run complete analysis on thrust curve.

    Returns:
        Dictionary with all analysis results
    """
    start_idx, end_idx = detect_burn_window(timestamps_s, force_n)

    impulse_ns = total_impulse(timestamps_s, force_n, start_idx, end_idx)
    peak_f, peak_t = peak_thrust(timestamps_s, force_n, start_idx, end_idx)
    avg_f = average_thrust(force_n, start_idx, end_idx)
    burn_s = burn_time(timestamps_s, start_idx, end_idx)
    motor_class = classify_motor(impulse_ns)

    return {
        'total_impulse_ns': impulse_ns,
        'peak_thrust_n': peak_f,
        'peak_thrust_time_s': peak_t,
        'average_thrust_n': avg_f,
        'burn_time_s': burn_s,
        'motor_class': motor_class,
        'burn_start_idx': start_idx,
        'burn_end_idx': end_idx,
    }
