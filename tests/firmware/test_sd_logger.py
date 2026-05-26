import sys, types, io
from unittest.mock import MagicMock, patch

for mod in ('machine', 'uos'):
    if mod not in sys.modules:
        sys.modules[mod] = types.ModuleType(mod)

# Provide minimal stubs for machine.SPI and machine.Pin
machine_mod = sys.modules['machine']
if not hasattr(machine_mod, 'SPI'):
    machine_mod.SPI = MagicMock()
if not hasattr(machine_mod, 'Pin'):
    machine_mod.Pin = MagicMock()

config = types.ModuleType('config')
config.SD_SPI_ID   = 1
config.SD_SCK_PIN  = 10
config.SD_MOSI_PIN = 11
config.SD_MISO_PIN = 8
config.SD_CS_PIN   = 9
config.SD_FLUSH_INTERVAL = 5  # small for testing
sys.modules['config'] = config

sys.path.insert(0, 'pico_firmware')


def _make_logger_with_mock_file():
    from sd_logger import SDLogger
    logger = SDLogger.__new__(SDLogger)
    logger._buf  = []
    logger._file = io.StringIO()
    logger._flush_interval = 5
    return logger


def test_buffer_does_not_flush_early():
    logger = _make_logger_with_mock_file()
    from sd_logger import SDLogger
    flush_calls = [0]
    original_flush = SDLogger.flush
    def counting_flush(self):
        flush_calls[0] += 1
        original_flush(self)
    SDLogger.flush = counting_flush

    for i in range(4):
        logger.log_sample((0, i * 1000, i, float(i), 0x08, False, False))

    assert flush_calls[0] == 0, f"Should not flush before {logger._flush_interval} samples"
    print("PASS buffer holds samples before flush threshold")
    SDLogger.flush = original_flush


def test_auto_flush_at_threshold():
    logger = _make_logger_with_mock_file()
    flushed = [False]
    original_flush = type(logger).flush
    def mock_flush(self):
        flushed[0] = True
        self._buf.clear()
    type(logger).flush = mock_flush

    for i in range(5):  # SD_FLUSH_INTERVAL = 5
        logger.log_sample((0, i * 1000, i, float(i), 0x08, False, False))

    assert flushed[0], "Should auto-flush at threshold"
    assert len(logger._buf) == 0
    print("PASS auto-flush triggers at threshold")
    type(logger).flush = original_flush


def test_flush_writes_csv_rows():
    logger = _make_logger_with_mock_file()
    logger._buf = [
        (0, 1000, 100, 99.5, 0x08, False, False),
        (1, 2000, 200, 198.1, 0x08, False, False),
    ]
    logger.flush()
    content = logger._file.getvalue()
    assert '1000' in content
    assert '2000' in content
    print("PASS flush writes rows to file")


def test_log_event_writes_immediately():
    logger = _make_logger_with_mock_file()
    logger.log_event("IGNITION", 9999_000)
    content = logger._file.getvalue()
    assert 'EVENT' in content
    assert 'IGNITION' in content
    assert '9999000' in content
    print("PASS log_event writes EVENT row immediately")


def test_close_flushes_remaining():
    logger = _make_logger_with_mock_file()
    logger._buf = [(0, 1000, 50, 49.0, 0x08, False, False)]
    # Wrap close() to capture content before the StringIO is closed
    written = []
    original_close_file = logger._file.close
    def capturing_close():
        written.append(logger._file.getvalue())
        original_close_file()
    logger._file.close = capturing_close
    logger.close()
    content = written[0]
    assert '1000' in content
    print("PASS close() flushes remaining buffer")


if __name__ == '__main__':
    test_buffer_does_not_flush_early()
    test_auto_flush_at_threshold()
    test_flush_writes_csv_rows()
    test_log_event_writes_immediately()
    test_close_flushes_remaining()
    print("\nAll SD logger tests PASS")
