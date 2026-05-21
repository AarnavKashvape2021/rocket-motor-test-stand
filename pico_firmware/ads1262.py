"""
ADS1262 32-bit delta-sigma ADC driver for MicroPython on Raspberry Pi Pico 2W.
SPI interface, 7200 SPS default, PGA gain x32, internal 2.5V reference.
CRC verification on every read. Raises ValueError on CRC mismatch.

RDATA1 response with INTERFACE_CRC_ENABLED (0x04):
  Bits[2:1] = 10 → CRC-16 mode, no STATUS byte.
  Wire layout: [DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L] = 6 bytes.
  DATA is signed 32-bit big-endian. CRC computed over the 4 data bytes.
"""
import struct
import time
from machine import SPI, Pin
from config import *
from utils import crc16


class ADS1262:
    """
    ADS1262 ADC driver.
    Communicates via SPI, generates 32-bit signed samples at configurable rate.
    """

    def __init__(self, spi_id: int, cs: int, start: int, reset: int, drdy: int):
        """
        Initialize ADS1262 on given SPI bus.

        Args:
            spi_id: SPI instance (0 or 1)
            cs: Chip select GPIO pin
            start: START/SYNC GPIO pin
            reset: RESET GPIO pin
            drdy: DRDY interrupt GPIO pin
        """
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

        # Track current SPS code so calibration can restore it
        self.current_rate_code = 2  # DR_7200 = SPS code 2

        time.sleep(0.1)
        self.reset()
        time.sleep(0.1)
        self._configure()

    def _spi_write(self, data: bytes) -> None:
        """Write data to ADC via SPI."""
        self.cs_pin.value(0)
        self.spi.write(data)
        self.cs_pin.value(1)

    def _spi_read(self, length: int) -> bytes:
        """Read data from ADC via SPI."""
        self.cs_pin.value(0)
        result = self.spi.read(length)
        self.cs_pin.value(1)
        return result

    def _spi_write_read(self, write_data: bytes, read_length: int) -> bytes:
        """Write command then read response via SPI (CS held low for full transaction)."""
        self.cs_pin.value(0)
        self.spi.write(write_data)
        result = self.spi.read(read_length)
        self.cs_pin.value(1)
        return result

    def reset(self) -> None:
        """Hardware reset of ADS1262."""
        self.reset_pin.value(0)
        time.sleep(0.01)
        self.reset_pin.value(1)
        time.sleep(0.01)

    def _write_register(self, reg: int, value: int) -> None:
        """Write a single register."""
        cmd = CMD_WREG | (reg & 0x1F)
        self._spi_write(bytes([cmd, 0x00, value]))

    def _read_register(self, reg: int) -> int:
        """Read a single register."""
        cmd = CMD_RREG | (reg & 0x1F)
        response = self._spi_write_read(bytes([cmd, 0x00, 0x00]), 1)
        return response[0]

    def _configure(self) -> None:
        """
        Configure ADS1262 for load cell measurement.
        - Internal 2.5V reference
        - PGA gain x32
        - 7200 SPS data rate
        - Differential input AIN0/AIN1
        - Hardware CRC-16 enabled (no STATUS byte)
        """
        # MODE2: set DR and gain
        mode2_value = (DR_7200 << 4) | GAIN_32
        self._write_register(REG_MODE2, mode2_value)

        # INPMUX: AIN0/AIN1 differential
        self._write_register(REG_INPMUX, 0x01)

        # REFMUX: internal 2.5V reference
        self._write_register(REG_REFMUX, 0x00)

        # INTERFACE: CRC-16 enabled (bits[2:1]=10), no STATUS byte
        self._write_register(REG_INTERFACE, INTERFACE_CRC_ENABLED)

        # IDACMUX / IDACMAG: IDACs off
        self._write_register(REG_IDACMUX, 0xFF)
        self._write_register(REG_IDACMAG, 0x00)

        self.current_rate_code = 2  # DR_7200

    def read_data(self) -> int:
        """
        Read one 32-bit ADC sample.
        Waits for DRDY, then reads 6 bytes: DATA(4, big-endian) + CRC_H + CRC_L.
        Returns signed 32-bit integer.

        Raises:
            ValueError: if CRC mismatch.
            RuntimeError: if DRDY timeout.
        """
        # Wait for DRDY to go LOW (active LOW = data ready)
        timeout_ms = 1000
        start = time.ticks_ms()
        while self.drdy_pin.value() == 1:
            if time.ticks_diff(time.ticks_ms(), start) > timeout_ms:
                raise RuntimeError("ADS1262 DRDY timeout")
            time.sleep_us(10)  # yield between polls

        # Read 6 bytes: [DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L]
        cmd = bytes([CMD_RDATA1])
        response = self._spi_write_read(cmd, 6)

        # Verify CRC-16 over the 4 data bytes; chip sends CRC_H then CRC_L
        data_bytes = response[0:4]
        calculated_crc = crc16(data_bytes)
        received_crc = (response[4] << 8) | response[5]

        if calculated_crc != received_crc:
            raise ValueError(f"ADS1262 CRC mismatch: {calculated_crc:04x} != {received_crc:04x}")

        # Decode signed 32-bit big-endian
        raw_32 = struct.unpack('>i', data_bytes)[0]
        return raw_32

    def start_continuous(self) -> None:
        """Start continuous conversion."""
        self._spi_write(bytes([CMD_START1]))

    def stop_continuous(self) -> None:
        """Stop continuous conversion."""
        self._spi_write(bytes([CMD_STOP1]))

    def set_data_rate(self, sps_code: int) -> None:
        """
        Set data rate.

        Args:
            sps_code: 0=400, 1=1200, 2=7200, 3=14400 SPS
        """
        if sps_code not in SPS_CODE_MAP:
            raise ValueError(f"Invalid SPS code: {sps_code}")

        dr_code, _ = SPS_CODE_MAP[sps_code]
        mode2_value = (dr_code << 4) | GAIN_32
        self._write_register(REG_MODE2, mode2_value)
        self.current_rate_code = sps_code
