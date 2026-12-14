"""decode_burst.py: recovery of captures recorded with the INTERFACE = 0x08 framing bug.

Before 7c0cc35 the firmware disabled the ADS1262 status byte but still decoded
[STATUS][D1..D4], so each stored sample was D2 D3 D4 X: the true code's low 24 bits
shifted up a byte, plus a trailing byte X. X is D1 again: the ADC repeats the data bytes
while SCLK continues. These tests write a burst file exactly that way from a known
signal and check the decoder gets the signal back.
"""
import csv
import json
import struct
import sys

sys.path.insert(0, 'esp32_firmware/tools')
import decode_burst as db

SCALE = 2.1406e-5        # N/count, ~DEFAULT_N_PER_COUNT
RATE = 38400


def _misaligned(true_counts: int, trailing: int) -> int:
    """What the buggy firmware stored: (D2 D3 D4 X) as a signed int32."""
    u = ((true_counts & 0xFFFFFF) << 8) | (trailing & 0xFF)
    return u - (1 << 32) if u >= (1 << 31) else u


def _true_signal() -> list[int]:
    """Negative baseline, then a ramp to ~+600 N that crosses several 2^24 wraps, then back."""
    base = -1_090_000                       # about -0.8 %FS, inside the cell's zero balance
    sig = [base + (i % 7) * 40 for i in range(1500)]
    peak = base + 28_000_000                # about +600 N above zero: ~1.7 wraps
    ramp = 2000
    sig += [base + (peak - base) * i // ramp for i in range(ramp)]
    sig += [peak - (peak - base) * i // ramp for i in range(ramp)]
    sig += [base] * 600
    return sig


def _status_flags(chunk) -> int:
    """Frame flags as the buggy firmware set them: its 'STATUS' byte was really D1."""
    flags = 0
    for v in chunk:
        d1 = (v >> 24) & 0xFF
        if d1 & 0x10:
            flags |= 0x0008          # BURST_FLAG_REF_ALM
        if d1 & 0x0E:
            flags |= 0x0001          # BURST_FLAG_PGA_CLIP
    return flags


def _write_capture(tmp_path, true_sig, sidecar_extra=None, tare_true=-1_090_000,
                   corrupt_flags_frame=None, t_step_us=26454):
    frames = []
    seq = 0
    for start in range(0, len(true_sig), db.SAMPLES_PER_FRAME):
        chunk = true_sig[start:start + db.SAMPLES_PER_FRAME]
        # With STATUS off the ADC repeats the data bytes, so the 6th byte clocked is D1.
        stored = [_misaligned(v, trailing=(v >> 24) & 0xFF) for v in chunk]
        flags = _status_flags(chunk)
        if seq == corrupt_flags_frame:
            flags ^= 0x0008
        # Default spacing is SF2's measured one: the ADC ran at 38,557 SPS, not 38,400.
        header = struct.pack('<IIIHH', db.MAGIC, seq, 1_000_000 + seq * t_step_us, len(chunk), flags)
        body = struct.pack(f'<{len(stored)}i', *stored)
        body += b'\x00' * (db.FRAME_BYTES - db.HEADER_BYTES - len(body))
        frames.append(header + body)
        seq += 1
    bin_path = tmp_path / 'BURST_0005.bin'
    bin_path.write_bytes(b''.join(frames))

    # The firmware's boot tare averaged misaligned reads too.
    meta = {
        'sample_rate_sps': RATE,
        'tare_offset_counts': _misaligned(tare_true, 0x80),
        'scale_n_per_count': SCALE,
    }
    meta.update(sidecar_extra or {})
    bin_path.with_suffix('.json').write_text(json.dumps(meta))
    return bin_path


def _read_rows(path):
    with path.open(newline='') as fh:
        return list(csv.DictReader(fh))


def test_recovers_true_counts_across_wraps(tmp_path):
    true_sig = _true_signal()
    bin_path = _write_capture(tmp_path, true_sig)
    out = tmp_path / 'out.csv'

    assert db.decode(bin_path, out, raw_only=False, recover_misaligned=True) == 0

    rows = _read_rows(out)
    assert [int(r['raw_counts']) for r in rows] == true_sig
    # Force is referenced to the recovered tare, so the baseline reads ~0 N.
    assert abs(float(rows[0]['force_n'])) < 0.01
    peak_n = max(float(r['force_n']) for r in rows)
    assert abs(peak_n - 28_000_000 * SCALE) < 0.01


def test_warns_when_capture_predates_fix(tmp_path, capsys):
    bin_path = _write_capture(tmp_path, _true_signal())
    db.decode(bin_path, tmp_path / 'out.csv', raw_only=True, recover_misaligned=False)
    assert '--recover-misaligned' in capsys.readouterr().err


def test_refuses_recovery_on_fixed_capture(tmp_path, capsys):
    bin_path = _write_capture(tmp_path, _true_signal(), sidecar_extra={'ads_interface': 4})
    rc = db.decode(bin_path, tmp_path / 'out.csv', raw_only=True, recover_misaligned=True)
    assert rc == 2
    assert 'ads_interface' in capsys.readouterr().err


def test_fixed_capture_decodes_unchanged(tmp_path):
    bin_path = tmp_path / 'BURST_0006.bin'
    samples = [-1_090_000, 5, 123_456_789]
    header = struct.pack('<IIIHH', db.MAGIC, 0, 0, len(samples), 0)
    body = struct.pack('<3i', *samples)
    bin_path.write_bytes(header + body + b'\x00' * (db.FRAME_BYTES - db.HEADER_BYTES - len(body)))
    bin_path.with_suffix('.json').write_text(json.dumps(
        {'sample_rate_sps': RATE, 'tare_offset_counts': 0, 'scale_n_per_count': SCALE,
         'ads_interface': 4}))
    out = tmp_path / 'out.csv'
    assert db.decode(bin_path, out, raw_only=True) == 0
    assert [int(r['raw_counts']) for r in _read_rows(out)] == samples


def test_recovers_step_larger_than_half_wrap(tmp_path):
    base = -1_090_000
    sig = [base] * 50 + [base + 19_000_000] + [base] * 50   # one-sample +407 N spike, > 2^23
    out = tmp_path / 'out.csv'
    assert db.decode(_write_capture(tmp_path, sig), out, raw_only=True, recover_misaligned=True) == 0
    assert [int(r['raw_counts']) for r in _read_rows(out)] == sig


def test_recovery_without_sidecar(tmp_path):
    sig = _true_signal()
    bin_path = _write_capture(tmp_path, sig)
    bin_path.with_suffix('.json').unlink()
    out = tmp_path / 'out.csv'
    assert db.decode(bin_path, out, raw_only=True, recover_misaligned=True) == 0
    assert [int(r['raw_counts']) for r in _read_rows(out)] == sig


def test_flag_self_check_passes(tmp_path, capsys):
    db.decode(_write_capture(tmp_path, _true_signal()), tmp_path / 'o.csv', raw_only=True,
              recover_misaligned=True)
    assert 'status flags match on 6/6 frames' in capsys.readouterr().err


def test_flag_self_check_reports_disagreement(tmp_path, capsys):
    bin_path = _write_capture(tmp_path, _true_signal(), corrupt_flags_frame=2)
    db.decode(bin_path, tmp_path / 'o.csv', raw_only=True, recover_misaligned=True)
    assert '!! status flags disagree on 1 frame' in capsys.readouterr().err


def test_timestamps_monotonic_with_fast_adc(tmp_path):       # SF2: 1020 samples per 26454 us
    out = tmp_path / 'o.csv'
    db.decode(_write_capture(tmp_path, _true_signal()), out, raw_only=True, recover_misaligned=True)
    t = [float(r['t_s']) for r in _read_rows(out)]
    assert all(b > a for a, b in zip(t, t[1:]))
    assert abs((len(t) - 1) / (t[-1] - t[0]) - 38557) < 5


def test_rate_ignores_dropped_frame(tmp_path):
    frames = [(0, 0, 1020), (1, 26454, 1020), (3, 79362, 1020), (4, 105816, 1020)]
    assert abs(db.measured_rate(frames, 38400.0) - 1020 / 0.026454) < 1


def test_time_survives_micros_wrap(tmp_path):
    frames = [(0, 0xFFFFFFFF - 10_000, 1020), (1, (0xFFFFFFFF - 10_000 + 26454) & 0xFFFFFFFF, 1020)]
    assert abs(db.measured_rate(frames, 38400.0) - 1020 / 0.026454) < 1


def test_measured_rate_falls_back_with_one_frame():
    assert db.measured_rate([(0, 5, 1020)], 38400.0) == 38400.0


def test_tare_window_uses_median(tmp_path):
    out = tmp_path / 'o.csv'
    db.decode(_write_capture(tmp_path, _true_signal()), out, raw_only=False,
              recover_misaligned=True, tare_window=(0.0, 0.03))
    assert abs(float(_read_rows(out)[0]['force_n'])) < 0.01


def test_scale_override(tmp_path):
    out = tmp_path / 'o.csv'
    db.decode(_write_capture(tmp_path, _true_signal()), out, raw_only=False,
              recover_misaligned=True, scale=2 * SCALE)
    assert abs(max(float(r['force_n']) for r in _read_rows(out)) - 2 * 28_000_000 * SCALE) < 0.02


def test_tare_window_with_no_samples_is_an_error(tmp_path, capsys):
    rc = db.decode(_write_capture(tmp_path, _true_signal()), tmp_path / 'o.csv', raw_only=False,
                   recover_misaligned=True, tare_window=(50.0, 60.0))
    assert rc == 2
    assert 'no samples in --tare-window' in capsys.readouterr().err


def _fixed_capture(tmp_path, sidecar_extra, n_frames=3, t0_us=1_000_000, step_us=211_619):
    """A post-fix (ads_interface 4) capture at 4800 SPS: constant raw 1000 counts."""
    frames = []
    for seq in range(n_frames):
        header = struct.pack('<IIIHH', db.MAGIC, 100 + seq, (t0_us + seq * step_us) & 0xFFFFFFFF,
                             db.SAMPLES_PER_FRAME, 0)
        frames.append(header + struct.pack(f'<{db.SAMPLES_PER_FRAME}i', *([1000] * db.SAMPLES_PER_FRAME)))
    bin_path = tmp_path / 'BURST_0056.bin'
    bin_path.write_bytes(b''.join(frames))
    meta = {'sample_rate_sps': 4800, 'tare_offset_counts': 0, 'scale_n_per_count': SCALE,
            'ads_interface': 4}
    meta.update(sidecar_extra)
    bin_path.with_suffix('.json').write_text(json.dumps(meta))
    return bin_path


def test_reports_gate_times_from_sidecar(tmp_path, capsys):
    bin_path = _fixed_capture(tmp_path, {'first_frame_t_us': 1_000_000,
                                         'fire_start_t_us': 1_083_200, 'gate_pulse_ms': 2000})
    assert db.decode(bin_path, tmp_path / 'o.csv', raw_only=True) == 0
    err = capsys.readouterr().err
    assert 'gate on at t=0.0832 s' in err
    assert 'off at t=2.0832 s' in err


def test_reports_cut_pulse_and_fired_channels(tmp_path, capsys):
    # PCB rev A sidecar: an abort cut the 2000 ms pulse 500 ms in; only J9 was fired.
    bin_path = _fixed_capture(tmp_path, {'fire_start_t_us': 1_083_200, 'gate_pulse_ms': 2000,
                                         'pulse_cut_t_us': 1_583_200, 'fire_channels': 1})
    assert db.decode(bin_path, tmp_path / 'o.csv', raw_only=True) == 0
    err = capsys.readouterr().err
    assert 'gate on at t=0.0832 s, off at t=0.5832 s' in err
    assert 'pulse CUT' in err
    assert 'fired J9' in err and 'J10' not in err


def test_full_pulse_when_cut_time_is_zero(tmp_path, capsys):
    bin_path = _fixed_capture(tmp_path, {'fire_start_t_us': 1_083_200, 'gate_pulse_ms': 2000,
                                         'pulse_cut_t_us': 0, 'fire_channels': 3})
    assert db.decode(bin_path, tmp_path / 'o.csv', raw_only=True) == 0
    err = capsys.readouterr().err
    assert 'off at t=2.0832 s (2000 ms pulse)' in err
    assert 'pulse CUT' not in err
    assert 'fired J9 + J10' in err


def test_t0_at_fire_shifts_time_to_gate_on(tmp_path):
    bin_path = _fixed_capture(tmp_path, {'fire_start_t_us': 1_083_200, 'gate_pulse_ms': 2000})
    out = tmp_path / 'o.csv'
    assert db.decode(bin_path, out, raw_only=True, t0_at_fire=True) == 0
    t = [float(r['t_s']) for r in _read_rows(out)]
    assert abs(t[0] - (-0.0832)) < 1e-6
    assert all(b > a for a, b in zip(t, t[1:]))


def test_gate_time_survives_micros_wrap(tmp_path, capsys):
    first = 0xFFFFFFFF - 50_000                    # frame stamped 50 ms before the wrap
    fire = (first + 83_200) & 0xFFFFFFFF           # gate on 83.2 ms later, after the wrap
    bin_path = _fixed_capture(tmp_path, {'fire_start_t_us': fire, 'gate_pulse_ms': 2000},
                              t0_us=first)
    assert db.decode(bin_path, tmp_path / 'o.csv', raw_only=True) == 0
    assert 'gate on at t=0.0832 s' in capsys.readouterr().err


def test_t0_at_fire_needs_fire_time_in_sidecar(tmp_path, capsys):
    bin_path = _fixed_capture(tmp_path, {})
    rc = db.decode(bin_path, tmp_path / 'o.csv', raw_only=True, t0_at_fire=True)
    assert rc == 2
    assert 'fire_start_t_us' in capsys.readouterr().err
