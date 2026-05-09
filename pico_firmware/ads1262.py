"""
ADS1262 32-bit delta-sigma ADC driver for MicroPython on Raspberry Pi Pico 2W.
SPI interface, 7200 SPS default, PGA gain x32, internal 2.5V reference.
CRC verification on every read. Raises ValueError on CRC mismatch.
"""
import struct
import time
from machine import SPI, Pin
from config import *


def crc16(data: bytes) -> int:
    """
    CRC-16/CCITT (poly=0x1021, init=0xFFFF).
    Identical to desktop implementation.
    """
    crc = 0xFFFF
    for byte in data:
        crc ^= (byte << 8)
        for _ in range(8):
            crc <<= 1
            if crc & 0x10000:
                crc ^= 0x1021
            crc &= 0xFFFF
    return crc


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
        """Write then read via SPI."""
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
        - Hardware CRC enabled
        """
        # MODE2: set DR and gain
        mode2_value = (DR_7200 << 4) | GAIN_32
        self._write_register(REG_MODE2, mode2_value)

        # INPMUX: AIN0/AIN1 differential
        self._write_register(REG_INPMUX, 0x01)

        # REFMUX: internal 2.5V reference
        self._write_register(REG_REFMUX, 0x00)

        # INTERFACE: enable CRC
        self._write_register(REG_INTERFACE, INTERFACE_CRC_ENABLED)

    def read_data(self) -> int:
        """
        Read one 32-bit ADC sample.
        Waits for DRDY, then reads 3 data bytes + 2 CRC bytes.
        Returns signed 32-bit integer.

        Raises:
            ValueError: if CRC mismatch.
        """
        # Wait for DRDY to go LOW
        timeout = 1000  # ms
        start = time.ticks_ms()
        while self.drdy_pin.value() == 1:
            if time.ticks_diff(time.ticks_ms(), start) > timeout:
                raise RuntimeError("ADS1262 DRDY timeout")

        # Read 3 bytes of data + 2 bytes of CRC
        cmd = bytes([CMD_RDATA1])
        response = self._spi_write_read(cmd, 5)

        # Parse: 3 bytes data (MSB first), 2 bytes CRC
        data_bytes = response[0:3]
        crc_bytes = response[3:5]

        # Verify CRC over the 3 data bytes
        calculated_crc = crc16(data_bytes)
        received_crc = (crc_bytes[1] << 8) | crc_bytes[0]

        if calculated_crc != received_crc:
            raise ValueError(f"ADS1262 CRC mismatch: {calculated_crc:04x} != {received_crc:04x}")

        # Convert 3 bytes to signed 32-bit integer
        # Data is 24-bit signed, so extend to 32-bit
        raw_24 = (data_bytes[0] << 16) | (data_bytes[1] << 8) | data_bytes[2]

        # Sign extend from 24-bit to 32-bit
        if raw_24 & 0x800000:
            raw_32 = raw_24 | 0xFF000000
            raw_32 = struct.unpack('i', struct.pack('I', raw_32))[0]
        else:
            raw_32 = raw_24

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
