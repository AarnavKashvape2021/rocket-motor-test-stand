"""
Post-test motor analysis.
All functions operate on numpy arrays (timestamps_s, force_n).
"""
import numpy as np
from scipy.signal import find_peaks
from core.config_shared import *

# NAR/TRA motor class boundaries (Newton-seconds)
MOTOR_CLASSES = [
    ('A', 2.5), ('B', 5.0), ('C', 10.0), ('D', 20.0),
    ('E', 40.0), ('F', 80.0), ('G', 160.0), ('H', 320.0),
    ('I', 640.0), ('J', 1280.0), ('K', 2560.0), ('L', 5120.0),
    ('M', 10240.0), ('N', 20480.0), ('O', 40960.0),
]


def detect_burn_window(timestamps_s: np.ndarray, force_n: np.ndarray,
                       threshold_pct: float = BURN_THRESHOLD_PCT
                       ) -> tuple[int, int]:
    """
    Detect start and end indices of the burn window.
    Burn starts/ends at threshold_pct * peak_force.

    Returns:
        (start_idx, end_idx) indices in the arrays
    """
    if len(force_n) == 0:
        return 0, 0

    peak_force = np.max(force_n)
    threshold_force = peak_force * threshold_pct

    # Find first and last indices above threshold
    above_threshold = force_n >= threshold_force
    indices = np.where(above_threshold)[0]

    if len(indices) == 0:
        return 0, 0

    return int(indices[0]), int(indices[-1])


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

    impulse = np.trapz(f, t)
    return float(impulse)


def peak_thrust(force_n: np.ndarray, start_idx: int, end_idx: int) -> tuple[float, float]:
    """
    Get peak thrust and its timestamp offset.

    Returns:
        (peak_force_n, time_offset_s)
    """
    if start_idx >= end_idx:
        return 0.0, 0.0

    f = force_n[start_idx:end_idx + 1]
    peak_force = float(np.max(f))
    peak_idx = int(np.argmax(f)) + start_idx

    return peak_force, peak_idx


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

    Args:
        impulse_ns: total impulse in Newton-seconds

    Returns:
        Motor class letter (e.g., "F", "G", etc.)
    """
    for cls_letter, threshold_ns in MOTOR_CLASSES:
        if impulse_ns < threshold_ns:
            return cls_letter

    # Beyond O class
    return "O+"


def run_full_analysis(timestamps_s: np.ndarray, force_n: np.ndarray) -> dict:
    """
    Run complete analysis on thrust curve.

    Returns:
        Dictionary with all analysis results
    """
    start_idx, end_idx = detect_burn_window(timestamps_s, force_n)

    impulse_ns = total_impulse(timestamps_s, force_n, start_idx, end_idx)
    peak_f, _ = peak_thrust(force_n, start_idx, end_idx)
    avg_f = average_thrust(force_n, start_idx, end_idx)
    burn_s = burn_time(timestamps_s, start_idx, end_idx)
    motor_class = classify_motor(impulse_ns)

    return {
        'total_impulse_ns': impulse_ns,
        'peak_thrust_n': peak_f,
        'average_thrust_n': avg_f,
        'burn_time_s': burn_s,
        'motor_class': motor_class,
        'burn_start_idx': start_idx,
        'burn_end_idx': end_idx,
    }
