"""desktop_app/core/exporter.py: .eng (RASP) export that OpenRocket and others can load.

A RASP header is seven whitespace-separated fields:
    name diameter_mm length_mm delays propellant_kg total_kg manufacturer
followed by "time thrust" points from ignition, ending at zero thrust.
The parser below is written from that format, not from the exporter.
"""
import sys

import numpy as np
import pytest

sys.path.insert(0, 'desktop_app')
from core import analysis, exporter  # noqa: E402

RATE = 4800.0              # the stand's capture rate since the sinc4 change


def _burn(dip: bool = False):
    """3 s at 4800 Hz: gate-on spike at 0.2 s, flat 500 N burn 1.0-2.0 s, -5 N zero shift after."""
    t = np.arange(int(3.0 * RATE)) / RATE
    f = np.where((t >= 1.0) & (t < 2.0), 500.0, 0.0)
    f[t >= 2.0] = -5.0
    k = int(0.2 * RATE)
    f[k:k + 3] += 300.0
    if dip:                # 15 ms at -10 N: bridged into the burn by analysis (< 20 ms)
        f[(t >= 1.5) & (t < 1.515)] = -10.0
    return t, f


def _export(tmp_path, t, f, **kw):
    args = dict(motor_name='TEST', diameter_mm=54, length_mm=300,
                propellant_mass_g=400, total_mass_g=1200)
    args.update(kw)
    return exporter.export_eng(tmp_path, t, f, analysis.run_full_analysis(t, f), **args)


def _read_eng(path):
    """(header fields, [(t, thrust)]) with ';' comments stripped."""
    lines = [ln.split(';', 1)[0].strip() for ln in path.read_text().splitlines()]
    lines = [ln for ln in lines if ln]
    return lines[0].split(), [tuple(map(float, ln.split())) for ln in lines[1:]]


# ---- header -------------------------------------------------------------------------

def test_header_is_the_seven_rasp_fields_in_kg(tmp_path):
    h, _ = _read_eng(_export(tmp_path, *_burn()))
    assert len(h) == 7
    assert h[0] == 'TEST'
    assert (float(h[1]), float(h[2])) == (54.0, 300.0)
    assert h[3] == 'P'                              # static test: plugged, no delay charge
    assert float(h[4]) == pytest.approx(0.400)      # propellant, kg
    assert float(h[5]) == pytest.approx(1.200)      # the caller's loaded mass, not prop + 100 g
    assert h[6]                                     # manufacturer present


def test_name_with_spaces_stays_one_header_field(tmp_path):
    h, _ = _read_eng(_export(tmp_path, *_burn(), motor_name='SF2 J641'))
    assert len(h) == 7
    assert h[3] == 'P'


def test_total_mass_below_propellant_mass_is_rejected(tmp_path):
    with pytest.raises(ValueError):
        _export(tmp_path, *_burn(), propellant_mass_g=400, total_mass_g=300)


# ---- thrust curve -------------------------------------------------------------------

def test_curve_is_the_burn_from_ignition_to_zero(tmp_path):
    _, p = _read_eng(_export(tmp_path, *_burn()))
    times = [ti for ti, _ in p]
    thrust = [fi for _, fi in p]
    assert all(b > a for a, b in zip(times, times[1:]))
    assert 0.0 <= times[0] < 0.010                  # t = 0 at ignition, not capture start
    assert times[-1] == pytest.approx(1.0, abs=0.001)
    assert thrust[-1] == 0.0                        # RASP curves end at zero thrust
    impulse = np.trapezoid([0.0] + thrust, [0.0] + times) if hasattr(np, 'trapezoid') \
        else np.trapz([0.0] + thrust, [0.0] + times)
    assert impulse == pytest.approx(500.0, rel=0.01)   # 500 N for 1.0 s


def test_curve_never_goes_negative(tmp_path):
    _, p = _read_eng(_export(tmp_path, *_burn(dip=True)))
    assert min(fi for _, fi in p) >= 0.0


def test_full_rate_capture_is_resampled(tmp_path):
    _, p = _read_eng(_export(tmp_path, *_burn()))
    assert len(p) <= 200                            # the burn alone is 4800 raw samples


def test_no_burn_is_an_error(tmp_path):
    t = np.arange(int(RATE)) / RATE
    with pytest.raises(ValueError):
        _export(tmp_path, t, np.zeros_like(t))
