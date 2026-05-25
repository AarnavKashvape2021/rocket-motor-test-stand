import sys, types

# Stub MicroPython-only modules before importing config
for mod in ('machine', 'time', 'struct', '_thread', 'uos'):
    if mod not in sys.modules:
        sys.modules[mod] = types.ModuleType(mod)

sys.path.insert(0, 'pico_firmware')
import config

def test_mosfet_moved():
    assert config.MOSFET_GATE_PIN == 7, f"Expected 7, got {config.MOSFET_GATE_PIN}"
    print("PASS MOSFET_GATE_PIN == 7")

def test_sd_pins():
    assert config.SD_SPI_ID   == 1
    assert config.SD_SCK_PIN  == 10
    assert config.SD_MOSI_PIN == 11
    assert config.SD_MISO_PIN == 8
    assert config.SD_CS_PIN   == 9
    print("PASS SD card pins correct")

def test_channel_indices():
    assert config.CH_LOADCELL == 0
    assert config.CH_PRESSURE == 1
    print("PASS channel indices 0/1")

def test_pressure_inpmux():
    mux = (config.PRESSURE_MUXP << 4) | config.PRESSURE_MUXN
    assert mux == 0x2A, f"Expected 0x2A, got 0x{mux:02x}"
    print("PASS INPMUX pressure = 0x2A")

def test_filter_params():
    assert config.MEDIAN_WINDOW      == 5
    assert config.SD_FLUSH_INTERVAL  == 500
    assert config.DRDY_TIMEOUT_MS    == 5
    assert config.ZERO_SAMPLE_COUNT  == 200
    print("PASS filter/SD params")

def test_pressure_clip_min_zero():
    assert config.PRESSURE_CLIP_MIN == 0
    print("PASS pressure clip min == 0")

if __name__ == '__main__':
    test_mosfet_moved()
    test_sd_pins()
    test_channel_indices()
    test_pressure_inpmux()
    test_filter_params()
    test_pressure_clip_min_zero()
    print("\nAll config tests PASS")
