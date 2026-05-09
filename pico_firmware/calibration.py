"""
Two-point linear calibration for load cell.
Stores offset (int32) and scale (float) to Pico flash as JSON.
Cal file path: /cal.json
"""
import json
import os
import time
from ads1262 import ADS1262
from config import *


CAL_FILE = "/cal.json"
CAL_SAMPLE_COUNT = 400    # Samples averaged for tare and span
CAL_RATE_CODE = 0         # Use 400 SPS (code 0) during calibration for lower noise


def load_calibration() -> dict:
    """
    Load calibration from /cal.json.
    Returns {'offset': int32, 'scale': float}.
    If file not found, returns default (uncalibrated) values.
    """
    try:
        with open(CAL_FILE, 'r') as f:
            cal = json.load(f)
            return {
                'offset': int(cal.get('offset', 0)),
                'scale': float(cal.get('scale', 1.0))
            }
    except (OSError, json.JSONDecodeError):
        # File doesn't exist or is corrupted; return defaults
        return {'offset': 0, 'scale': 1.0}


def save_calibration(cal: dict) -> None:
    """Write cal dict to /cal.json. Overwrites existing file."""
    with open(CAL_FILE, 'w') as f:
        json.dump(cal, f)


def perform_tare(adc: ADS1262) -> int:
    """
    Zero the load cell. Collects CAL_SAMPLE_COUNT readings at low SPS
    and returns the average offset (raw ADC counts at 0 load).
    """
    original_rate = 2  # Assume we're running at 7200 SPS normally
    adc.set_data_rate(CAL_RATE_CODE)
    time.sleep(0.5)

    samples = []
    for _ in range(CAL_SAMPLE_COUNT):
        try:
            raw = adc.read_data()
            samples.append(raw)
        except ValueError:
            # CRC error, skip
            pass
    
    adc.set_data_rate(original_rate)

    if not samples:
        raise RuntimeError("Tare failed: no valid samples")

    offset = sum(samples) // len(samples)
    return offset


def perform_span(adc: ADS1262, known_force_n: float, offset: int) -> float:
    """
    Calibrate span using a known weight.
    known_force_n: weight in Newtons (or kg * 9.81).
    offset: the offset from perform_tare() or previous calibration.

    Returns the scale factor (force per count).
    """
    original_rate = 2
    adc.set_data_rate(CAL_RATE_CODE)
    time.sleep(0.5)

    samples = []
    for _ in range(CAL_SAMPLE_COUNT):
        try:
            raw = adc.read_data()
            samples.append(raw)
        except ValueError:
            pass

    adc.set_data_rate(original_rate)

    if not samples:
        raise RuntimeError("Span calibration failed: no valid samples")

    avg_raw = sum(samples) // len(samples)
    delta_counts = avg_raw - offset

    if delta_counts == 0:
        raise RuntimeError("Span calibration failed: delta_counts = 0")

    scale = known_force_n / delta_counts
    return scale


def apply_calibration(raw_counts: int, offset: int, scale: float) -> float:
    """
    Convert raw ADC counts to force in Newtons.

    Args:
        raw_counts: 32-bit signed ADC sample
        offset: calibration offset (from tare)
        scale: scale factor (N/count)

    Returns:
        Force in Newtons
    """
    delta = raw_counts - offset
    force_n = delta * scale
    return force_n
