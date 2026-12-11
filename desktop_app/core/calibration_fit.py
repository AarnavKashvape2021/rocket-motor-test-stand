# Known-mass calibration fit for the Calibration screen.
# Points are (weighed mass in grams, untared raw counts). A straight-line least-squares fit
# gives counts per gram; the stand wants newtons per count and the raw counts at zero load.
from __future__ import annotations

from dataclasses import dataclass

import numpy as np

G = 9.80665          # m/s^2: grams -> newtons is g * 1e-3 * G


@dataclass
class Fit:
    counts_per_gram: float
    offset_counts: int       # raw counts at zero load: the stand's tare offset
    scale_n_per_count: float
    residuals_g: list[float]
    rms_g: float
    worst_g: float


def fit_calibration(points: list[tuple[float, int]]) -> Fit:
    if len(points) < 2:
        raise ValueError("need at least two points (zero and one known mass)")
    grams = np.array([p[0] for p in points], dtype=float)
    counts = np.array([p[1] for p in points], dtype=float)
    if np.ptp(grams) <= 0:
        raise ValueError("the masses must differ")
    slope, intercept = np.polyfit(grams, counts, 1)
    if slope <= 0:
        raise ValueError("readings do not rise with mass: check the load cell wiring")
    residuals = (counts - intercept) / slope - grams
    return Fit(float(slope), int(round(intercept)), float(G * 1e-3 / slope),
               [float(r) for r in residuals], float(np.sqrt(np.mean(residuals ** 2))),
               float(np.max(np.abs(residuals))))
