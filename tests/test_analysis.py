"""desktop_app/core/analysis.py: burn detection on full-rate (38.4 kSPS) captures.

Static fire 2 had single-digit-sample igniter transients (+362 N at gate-on, -409 N at
gate-off) seconds before the burn. Thresholding the raw samples at 2% of peak made the
burn "start" at the gate-on spike (5.41 s burn, 131 N average instead of 1.02 s / 685 N).
"""
import sys

import numpy as np

sys.path.insert(0, 'desktop_app')
from core import analysis  # noqa: E402

RATE = 38557.0             # SF2's measured sample rate


def _sf2_like():
    """7 s at 38,557 Hz: flat 700 N burn 4.31-5.33 s, SF2's gate spikes, 2.5 N noise."""
    t = np.arange(int(7.0 * RATE)) / RATE
    f = np.where((t >= 4.31) & (t < 5.33), 700.0, 0.0)
    on = int(0.0166 * RATE)
    f[on:on + 3] += [221, 362, 73]
    off = int(2.0166 * RATE)
    f[off:off + 3] += [-164, -409, -115]
    f = f + np.random.default_rng(0).normal(0, 2.5, f.size)
    return t, f


def test_gate_spikes_do_not_open_the_burn_window():
    t, f = _sf2_like()
    r = analysis.run_full_analysis(t, f)
    assert abs(t[r['burn_start_idx']] - 4.31) < 0.002
    assert abs(r['burn_time_s'] - 1.02) < 0.004
    assert abs(r['average_thrust_n'] - 700) < 5
    assert abs(r['total_impulse_ns'] - 714) < 5


def test_spike_just_before_onset():
    t, f = _sf2_like()
    k = int(4.305 * RATE)
    f[k:k + 3] += 400                                        # 5 ms before the rise
    assert abs(t[analysis.run_full_analysis(t, f)['burn_start_idx']] - 4.31) < 0.002


def test_single_sample_spike_inside_burn_does_not_set_peak():
    t, f = _sf2_like()
    f[int(4.8 * RATE)] += 600
    assert abs(analysis.run_full_analysis(t, f)['peak_thrust_n'] - 700) < 15


def test_low_rate_data_still_works():                        # 100 Hz: window degenerates to 1 sample
    t = np.arange(700) / 100.0
    f = np.where((t >= 4.3) & (t < 5.3), 500.0, 0.0)
    assert abs(analysis.run_full_analysis(t, f)['burn_time_s'] - 0.99) < 0.011


def test_brief_dip_in_tail_off_does_not_end_the_burn():
    # SF2's thrust dipped to -10 N for 3.5 ms at 5.332 s, then tailed off until 5.409 s.
    t, f = _sf2_like()
    f[(t >= 5.20) & (t < 5.2035)] = -10.0
    r = analysis.run_full_analysis(t, f)
    assert abs(r['burn_time_s'] - 1.02) < 0.004
