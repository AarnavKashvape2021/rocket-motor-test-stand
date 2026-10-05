"""
ADS1262 32-bit delta-sigma ADC driver for MicroPython on Raspberry Pi Pico 2W.
SPI interface, dual-channel, STATUS byte + CRC-16, chop mode, SFOCAL on boot.

RDATA1 response with INTERFACE_STATUS_AND_CRC (0x0C):
  Wire layout: [STATUS][DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L] = 7 bytes.
  CRC-16 computed over all 5 bytes (STATUS + DATA).
"""
import struct
import time
from machine import SPI, Pin
from config import *
from utils import crc16

_CMD_SFOCAL1 = 0x16  # ADS1262 self offset calibration command


class ADS1262:
    def __init__(self, spi_id: int, cs: int, start: int, reset: int, drdy: int):
        self.cs_pin = Pin(cs, Pin.OUT)
        self.start_pin = Pin(start, Pin.OUT)
        self.reset_pin = Pin(reset, Pin.OUT)
        self.drdy_pin = Pin(drdy, Pin.IN)

        self.cs_pin.value(1)
        self.start_pin.value(0)
        self.reset_pin.value(1)

        self.spi = SPI(
            spi_id,
            baudrate=ADS_SPI_BAUDRATE,
            polarity=0,
            phase=1,
            bits=8,
            firstbit=SPI.MSB,
            sck=Pin(SPI_SCK),
            mosi=Pin(SPI_MOSI),
            miso=Pin(SPI_MISO),
        )

        self.current_rate_code = 2  # DR_7200 = SPS code 2
        self.current_channel = CH_LOADCELL

        time.sleep(0.1)
        self.reset()
        time.sleep(0.1)
        self._configure()

    def _spi_write(self, data: bytes) -> None:
        self.cs_pin.value(0)
        self.spi.write(data)
        self.cs_pin.value(1)

    def _spi_read(self, length: int) -> bytes:
        self.cs_pin.value(0)
        result = self.spi.read(length)
        self.cs_pin.value(1)
        return result

    def _spi_write_read(self, write_data: bytes, read_length: int) -> bytes:
        self.cs_pin.value(0)
        self.spi.write(write_data)
        result = self.spi.read(read_length)
        self.cs_pin.value(1)
        return result

    def reset(self) -> None:
        self.reset_pin.value(0)
        time.sleep(0.01)
        self.reset_pin.value(1)
        time.sleep(0.01)

    def _write_register(self, reg: int, value: int) -> None:
        cmd = CMD_WREG | (reg & 0x1F)
        self._spi_write(bytes([cmd, 0x00, value]))

    def _read_register(self, reg: int) -> int:
        cmd = CMD_RREG | (reg & 0x1F)
        response = self._spi_write_read(bytes([cmd, 0x00, 0x00]), 1)
        return response[0]

    def verify_id(self) -> None:
        chip_id = self._read_register(REG_ID)
        if chip_id != 0x21:
            raise RuntimeError(f"ADS1262 ID mismatch: expected 0x21, got 0x{chip_id:02x}")

    def sfocal(self) -> None:
        self._spi_write(bytes([_CMD_SFOCAL1]))
        time.sleep(0.1)

    def _configure(self) -> None:
        # INTERFACE: STATUS byte (bit3=1) + CRC-16 (bits[2:1]=10) = 0x0C
        self._write_register(REG_INTERFACE, 0x0C)

        # MODE0: input chop (bits[2:1]=01) = 0x02
        self._write_register(REG_MODE0, 0x02)

        # MODE1: FILTER[2:0] is bits[7:5]. Never written before, so it sat at the
        # POR default 0x80 (FIR). 0x00 = sinc1, matching teensy_firmware c6a4db1.
        self._write_register(REG_MODE1, 0x00)

        # MODE2: per datasheet Table 9-40, bit7=BYPASS, bits[6:4]=GAIN, bits[3:0]=DR.
        # The old (DR << 4) | GAIN put DR_7200's 0x0C into BYPASS+GAIN (PGA bypassed)
        # and GAIN_32's 0x05 into DR (50 SPS) — same bug as teensy_firmware 38cf4da.
        self._write_register(REG_MODE2, (GAIN_32 << 4) | DR_7200)

        # INPMUX: AIN0/AIN1 differential (load cell)
        self._write_register(REG_INPMUX, 0x01)

        # REFMUX: REFP0/REFN0 ratiometric for load cell
        self._write_register(REG_REFMUX, LOADCELL_REFMUX)

        # IDACs off
        self._write_register(REG_IDACMUX, 0xFF)
        self._write_register(REG_IDACMAG, 0x00)

        self.current_rate_code = 2
        self.current_channel = CH_LOADCELL

    def read_data(self) -> tuple:
        """
        Read one sample. Returns (raw_32: int, status_byte: int).
        Raises ValueError on CRC mismatch. On DRDY timeout, re-inits and raises RuntimeError.
        """
        start = time.ticks_ms()
        while self.drdy_pin.value() == 1:
            if time.ticks_diff(time.ticks_ms(), start) > DRDY_TIMEOUT_MS:
                self.reset()
                time.sleep(0.01)
                self._configure()
                raise RuntimeError("ADS1262 DRDY timeout — re-init triggered")
            time.sleep_us(10)

        # 7 bytes: [STATUS][D3][D2][D1][D0][CRC_H][CRC_L]
        response = self._spi_write_read(bytes([CMD_RDATA1]), 7)

        status_byte = response[0]
        data_bytes  = response[1:5]
        calc_crc    = crc16(bytes([status_byte]) + data_bytes)
        recv_crc    = (response[5] << 8) | response[6]

        if calc_crc != recv_crc:
            raise ValueError(f"ADS1262 CRC mismatch: {calc_crc:04x} != {recv_crc:04x}")

        raw_32 = struct.unpack('>i', data_bytes)[0]
        return raw_32, status_byte

    def start_continuous(self) -> None:
        self._spi_write(bytes([CMD_START1]))

    def stop_continuous(self) -> None:
        self._spi_write(bytes([CMD_STOP1]))

    def set_channel(self, ch: int) -> None:
        if ch == CH_LOADCELL:
            self._write_register(REG_INPMUX, 0x01)
            self._write_register(REG_MODE2, (GAIN_32 << 4) | DR_7200)
            self._write_register(REG_REFMUX, LOADCELL_REFMUX)
        else:  # CH_PRESSURE
            inpmux = (PRESSURE_MUXP << 4) | PRESSURE_MUXN
            self._write_register(REG_INPMUX, inpmux)
            self._write_register(REG_MODE2, (PRESSURE_GAIN_CODE << 4) | DR_7200)
            self._write_register(REG_REFMUX, PRESSURE_REFMUX)
        self.current_channel = ch

    def enable_drdy_irq(self, callback) -> None:
        self.drdy_pin.irq(handler=callback, trigger=self.drdy_pin.IRQ_FALLING)

    def set_data_rate(self, sps_code: int) -> None:
        if sps_code not in SPS_CODE_MAP:
            raise ValueError(f"Invalid SPS code: {sps_code}")
        dr_code, _ = SPS_CODE_MAP[sps_code]
        gain = GAIN_32 if self.current_channel == CH_LOADCELL else PRESSURE_GAIN_CODE
        self._write_register(REG_MODE2, (gain << 4) | dr_code)
        self.current_rate_code = sps_code
