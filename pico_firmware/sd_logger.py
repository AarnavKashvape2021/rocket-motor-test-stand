"""
SD card logger for ORBIT test stand.
Buffers SampleRecords in RAM and flushes to SD card every SD_FLUSH_INTERVAL samples.
Event rows (e.g. IGNITION) are written immediately without buffering.
"""
import uos
from machine import SPI, Pin
from config import (
    SD_SPI_ID, SD_SCK_PIN, SD_MOSI_PIN, SD_MISO_PIN, SD_CS_PIN,
    SD_FLUSH_INTERVAL,
)


class SDLogger:
    CSV_HEADER = "channel,timestamp_us,raw_counts,filtered,status,clip_flag,pga_clip\n"

    def __init__(self):
        self._buf            = []
        self._file           = None
        self._flush_interval = SD_FLUSH_INTERVAL

    def init(self) -> None:
        import sdcard
        spi = SPI(SD_SPI_ID,
                  baudrate=1_000_000,
                  sck=Pin(SD_SCK_PIN),
                  mosi=Pin(SD_MOSI_PIN),
                  miso=Pin(SD_MISO_PIN))
        cs  = Pin(SD_CS_PIN, Pin.OUT)
        sd  = sdcard.SDCard(spi, cs)
        uos.mount(sd, '/sd')

        import time
        filename = "/sd/ORBIT_{}.csv".format(time.ticks_ms())
        self._file = open(filename, 'w')
        self._file.write(self.CSV_HEADER)
        self._file.flush()

    def log_sample(self, record: tuple) -> None:
        self._buf.append(record)
        if len(self._buf) >= self._flush_interval:
            self.flush()

    def log_event(self, label: str, timestamp_us: int) -> None:
        self.flush()
        self._file.write("EVENT,{},{}\n".format(label, timestamp_us))
        self._file.flush()

    def flush(self) -> None:
        if not self._buf or self._file is None:
            return
        for ch, ts, raw, filt, status, clip, pga in self._buf:
            self._file.write(
                "{},{},{},{:.4f},{},{},{}\n".format(
                    ch, ts, raw, filt, status, int(clip), int(pga)
                )
            )
        self._file.flush()
        self._buf.clear()

    def close(self) -> None:
        self.flush()
        if self._file:
            self._file.close()
            self._file = None
