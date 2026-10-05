import sys, types, struct
from unittest.mock import MagicMock, call, patch

# Snapshot sys.modules so the stubs below exist only while ads1262 is imported.
# Leaving the fake `time`/`config` installed broke every later test module in the
# same pytest run (pyserial needs the real time.time; test_config needs real config).
_modules_patch = patch.dict(sys.modules)
_modules_patch.start()

# ── Stub MicroPython hardware modules ────────────────────────────────────
machine = types.ModuleType('machine')
machine.SPI   = MagicMock()
machine.Pin   = MagicMock()
time_mod = types.ModuleType('time')
time_mod.sleep    = MagicMock()
time_mod.sleep_us = MagicMock()
time_mod.ticks_ms = MagicMock(return_value=0)
time_mod.ticks_diff = MagicMock(return_value=0)

for mod_name, mod in [('machine', machine), ('time', time_mod)]:
    sys.modules[mod_name] = mod

# config stub
config = types.ModuleType('config')
for attr, val in {
    'SPI_SCK': 2, 'SPI_MOSI': 3, 'SPI_MISO': 0,
    'ADS_SPI_BAUDRATE': 2_000_000,
    'CMD_RDATA1': 0x12, 'CMD_RREG': 0x20, 'CMD_WREG': 0x40,
    'CMD_START1': 0x08, 'CMD_STOP1': 0x0A,
    'REG_ID': 0x00, 'REG_INTERFACE': 0x02, 'REG_MODE0': 0x03,
    'REG_MODE1': 0x04, 'REG_MODE2': 0x05, 'REG_INPMUX': 0x06, 'REG_REFMUX': 0x0F,
    'REG_IDACMUX': 0x0D, 'REG_IDACMAG': 0x0E,
    'DR_7200': 0x0C, 'DR_400': 0x08,
    'GAIN_32': 0x05, 'GAIN_1': 0x00,
    'LOADCELL_REFMUX': 0x01, 'PRESSURE_REFMUX': 0x00,
    'PRESSURE_MUXP': 0x02, 'PRESSURE_MUXN': 0x0A,
    'PRESSURE_GAIN_CODE': 0x00,
    'DRDY_TIMEOUT_MS': 5,
    'CH_LOADCELL': 0, 'CH_PRESSURE': 1,
    'INTERFACE_CRC_ENABLED': 0x04,
}.items():
    setattr(config, attr, val)
sys.modules['config'] = config

# utils stub with real crc16
def _crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = (crc << 1) ^ 0x1021
            else:
                crc <<= 1
        crc &= 0xFFFF
    return crc

utils_mod = types.ModuleType('utils')
utils_mod.crc16 = _crc16
sys.modules['utils'] = utils_mod

sys.path.insert(0, 'pico_firmware')
from ads1262 import ADS1262

_modules_patch.stop()  # ads1262 keeps its references to the stubs; nothing else sees them

def _make_adc():
    adc = ADS1262.__new__(ADS1262)
    adc.cs_pin    = MagicMock()
    adc.start_pin = MagicMock()
    adc.reset_pin = MagicMock()
    adc.drdy_pin  = MagicMock()
    adc.spi       = MagicMock()
    adc.current_rate_code = 2
    adc.current_channel   = 0
    return adc


def test_verify_id_pass():
    adc = _make_adc()
    adc._read_register = MagicMock(return_value=0x21)
    adc.verify_id()  # must not raise
    print("PASS verify_id accepts 0x21")

def test_verify_id_fail():
    adc = _make_adc()
    adc._read_register = MagicMock(return_value=0xAB)
    try:
        adc.verify_id()
        print("FAIL verify_id should raise RuntimeError on bad ID")
    except RuntimeError as e:
        assert "mismatch" in str(e).lower() or "0xab" in str(e).lower()
        print("PASS verify_id raises RuntimeError on bad ID")

def test_read_data_7byte_crc_pass():
    adc = _make_adc()
    adc.drdy_pin.value = MagicMock(return_value=0)  # DRDY already LOW

    # Build a valid 7-byte response: [STATUS][D3][D2][D1][D0][CRC_H][CRC_L]
    status = 0x08  # RDY bit set
    data_bytes = bytes([0x00, 0x00, 0x27, 0x10])  # big-endian 0x00002710 = 10000
    payload = bytes([status]) + data_bytes
    crc = _crc16(payload)
    response = payload + bytes([(crc >> 8) & 0xFF, crc & 0xFF])

    adc._spi_write_read = MagicMock(return_value=response)
    raw, st = adc.read_data()
    assert raw == 10000, f"Expected 10000, got {raw}"
    assert st == 0x08, f"Expected status 0x08, got {st}"
    print(f"PASS read_data 7-byte: raw={raw}, status=0x{st:02x}")

def test_read_data_7byte_crc_fail():
    adc = _make_adc()
    adc.drdy_pin.value = MagicMock(return_value=0)

    # Build a corrupted response (bad CRC)
    response = bytes([0x08, 0x00, 0x00, 0x27, 0x10, 0xFF, 0xFF])
    adc._spi_write_read = MagicMock(return_value=response)
    try:
        adc.read_data()
        print("FAIL: read_data should raise ValueError on CRC mismatch")
    except ValueError:
        print("PASS read_data raises ValueError on CRC mismatch")

def test_set_channel_loadcell():
    adc = _make_adc()
    written = {}
    def fake_write_reg(reg, val):
        written[reg] = val
    adc._write_register = fake_write_reg
    adc.set_channel(0)  # CH_LOADCELL
    assert written.get(0x06) == 0x01, f"INPMUX should be 0x01, got {written.get(0x06):#04x}"
    assert written.get(0x0F) == 0x01, f"REFMUX should be 0x01 (ratiometric), got {written.get(0x0F):#04x}"
    assert adc.current_channel == 0
    print("PASS set_channel(0) writes correct load cell registers")

def test_set_channel_pressure():
    adc = _make_adc()
    written = {}
    def fake_write_reg(reg, val):
        written[reg] = val
    adc._write_register = fake_write_reg
    adc.set_channel(1)  # CH_PRESSURE
    expected_inpmux = (0x02 << 4) | 0x0A  # 0x2A
    assert written.get(0x06) == expected_inpmux, f"INPMUX should be 0x2A, got {written.get(0x06):#04x}"
    assert written.get(0x0F) == 0x00, f"REFMUX should be 0x00 (internal), got {written.get(0x0F):#04x}"
    assert adc.current_channel == 1
    print("PASS set_channel(1) writes correct pressure registers")

def test_configure_mode2_field_order_and_mode1():
    # Datasheet Table 9-40: MODE2 = BYPASS[7] | GAIN[6:4] | DR[3:0].
    # GAIN_32 (0x05) / DR_7200 (0x0C) must give 0x5C, not the swapped 0xC5.
    adc = _make_adc()
    written = {}
    adc._write_register = lambda reg, val: written.__setitem__(reg, val)
    adc._configure()
    assert written.get(0x05) == 0x5C, f"MODE2 should be 0x5C, got {written.get(0x05):#04x}"
    assert written.get(0x04) == 0x00, f"MODE1 should be 0x00 (sinc1), got {written.get(0x04)}"
    print("PASS _configure writes MODE2=0x5C and MODE1=0x00")

def test_set_channel_mode2_field_order():
    adc = _make_adc()
    written = {}
    adc._write_register = lambda reg, val: written.__setitem__(reg, val)
    adc.set_channel(0)
    assert written.get(0x05) == 0x5C, f"load cell MODE2 should be 0x5C, got {written.get(0x05):#04x}"
    adc.set_channel(1)
    assert written.get(0x05) == 0x0C, f"pressure MODE2 should be 0x0C, got {written.get(0x05):#04x}"
    print("PASS set_channel writes MODE2 as (GAIN << 4) | DR")

if __name__ == '__main__':
    test_verify_id_pass()
    test_verify_id_fail()
    test_read_data_7byte_crc_pass()
    test_read_data_7byte_crc_fail()
    test_set_channel_loadcell()
    test_set_channel_pressure()
    test_configure_mode2_field_order_and_mode1()
    test_set_channel_mode2_field_order()
    print("\nAll ADS1262 tests PASS")
