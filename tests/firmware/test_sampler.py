import sys, types
from unittest.mock import MagicMock, patch

# Snapshot sys.modules so the stubs below exist only while sampler is imported.
# The old version attached MagicMocks to the REAL stdlib time module (it is always
# already in sys.modules), which leaked into every later test in the same run.
_modules_patch = patch.dict(sys.modules)
_modules_patch.start()

for mod in ('machine', 'uos'):
    sys.modules[mod] = types.ModuleType(mod)
time_mod = types.ModuleType('time')
time_mod.ticks_us = MagicMock(return_value=1_000_000)
time_mod.ticks_ms = MagicMock(return_value=0)
time_mod.sleep = MagicMock()
sys.modules['time'] = time_mod

config = types.ModuleType('config')
for attr, val in {
    'CH_LOADCELL': 0, 'CH_PRESSURE': 1,
    'MEDIAN_WINDOW': 5, 'ZERO_SAMPLE_COUNT': 200,
    'LOADCELL_LPF_HZ': 100.0, 'PRESSURE_LPF_HZ': 50.0,
    'LOADCELL_CLIP_MIN': -2_147_483_648, 'LOADCELL_CLIP_MAX': 2_147_483_647,
    'PRESSURE_CLIP_MIN': 0, 'PRESSURE_CLIP_MAX': 2_147_483_647,
    'DR_400': 0x08, 'DR_7200': 0x0C,
    'GAIN_32': 0x05, 'GAIN_1': 0x00,
    'LOADCELL_REFMUX': 0x01, 'PRESSURE_REFMUX': 0x00,
    'PRESSURE_MUXP': 0x02, 'PRESSURE_MUXN': 0x0A,
    'PRESSURE_GAIN_CODE': 0x00,
    'DRDY_TIMEOUT_MS': 5,
    'CAL_RATE_CODE': 0,
    'REG_MODE2': 0x05, 'REG_INPMUX': 0x06, 'REG_REFMUX': 0x0F,
}.items():
    setattr(config, attr, val)
sys.modules['config'] = config

ads1262_mod = types.ModuleType('ads1262')
ads1262_mod.ADS1262 = MagicMock
sys.modules['ads1262'] = ads1262_mod

sys.path.insert(0, 'pico_firmware')
from sampler import Sampler

_modules_patch.stop()  # sampler keeps its references to the stubs; nothing else sees them


def _make_sampler(zero_raw=0):
    mock_adc = MagicMock()
    mock_adc.read_data = MagicMock(return_value=(zero_raw, 0x08))
    mock_adc.current_channel = 0
    s = Sampler(mock_adc)
    return s, mock_adc


def test_median_filter_removes_spike():
    s, _ = _make_sampler()
    for v in [100.0, 100.0, 100.0, 100.0]:
        s._median_filter(0, v)
    result = s._median_filter(0, 99999.0)  # spike
    assert result < 1000.0, f"Median should suppress spike, got {result}"
    print("PASS median_filter suppresses spike")

def test_iir_smooths_step():
    s, _ = _make_sampler()
    for _ in range(20):
        s._iir_filter(0, 0.0)
    out = s._iir_filter(0, 1000.0)
    assert 0.0 < out < 1000.0, f"IIR should partially smooth step, got {out}"
    print(f"PASS IIR smooths step: 0->1000 first output={out:.2f}")

def test_iir_converges():
    s, _ = _make_sampler()
    for _ in range(300):
        s._iir_filter(0, 500.0)
    out = s._iir_filter(0, 500.0)
    assert abs(out - 500.0) < 1.0, f"IIR should converge to input, got {out}"
    print("PASS IIR converges to steady-state")

def test_clip_normal():
    s, _ = _make_sampler()
    clipped, flag = s._clip(0, 1000.0)
    assert clipped == 1000.0 and not flag
    print("PASS clip passes normal value unchanged")

def test_clip_pressure_negative():
    s, _ = _make_sampler()
    clipped, flag = s._clip(1, -50.0)
    assert clipped == 0.0 and flag
    print("PASS clip flags negative pressure and clips to 0")

def test_zero_mean_offset():
    mock_adc = MagicMock()
    call_count = [0]
    def fake_read():
        call_count[0] += 1
        return (1000, 0x08)
    mock_adc.read_data = fake_read
    mock_adc.current_channel = 0
    mock_adc.set_data_rate = MagicMock()
    mock_adc.set_channel   = MagicMock()
    mock_adc.sfocal        = MagicMock()
    mock_adc.verify_id     = MagicMock()
    mock_adc.start_continuous = MagicMock()

    s = Sampler.__new__(Sampler)
    s._adc = mock_adc
    s._init_state()
    s._collect_zero_samples()

    assert s._offset[0] == 1000, f"Expected offset 1000, got {s._offset[0]}"
    print("PASS zero-mean offset collected correctly")

if __name__ == '__main__':
    test_median_filter_removes_spike()
    test_iir_smooths_step()
    test_iir_converges()
    test_clip_normal()
    test_clip_pressure_negative()
    test_zero_mean_offset()
    print("\nAll sampler tests PASS")
