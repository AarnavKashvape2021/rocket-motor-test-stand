"""decode_burst.py: recovery of captures recorded with the INTERFACE = 0x08 framing bug.

Before 7c0cc35 the firmware disabled the ADS1262 status byte but still decoded
[STATUS][D1..D4], so each stored sample was D2 D3 D4 X: the true code's low 24 bits
shifted up a byte, plus an undefined trailing byte X. These tests write a burst file
exactly that way from a known signal and check the decoder gets the signal back.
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


def _write_capture(tmp_path, true_sig, sidecar_extra=None, tare_true=-1_090_000):
    frames = []
    seq = 0
    for start in range(0, len(true_sig), db.SAMPLES_PER_FRAME):
        chunk = true_sig[start:start + db.SAMPLES_PER_FRAME]
        stored = [_misaligned(v, trailing=(v * 7 + 3)) for v in chunk]
        header = struct.pack('<IIIHH', db.MAGIC, seq, 1_000_000 + start * 26, len(chunk), 0)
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
