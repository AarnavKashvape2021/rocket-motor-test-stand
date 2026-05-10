#pragma once
// ads1262.h — ADS1262 32-bit delta-sigma ADC driver.
// SPI interface, 7200 SPS default, PGA gain x32, internal 2.5V reference.
// CRC-16 verification on every RDATA1 read; throws on mismatch (caller skips sample).
//
// RDATA1 response with INTERFACE_CRC_ENABLED (0x04):
//   Bits[2:1] = 10 → CRC-16 mode (no STATUS byte).
//   Wire layout: [DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L] = 6 bytes.
//   DATA is signed 32-bit big-endian. CRC computed over the 4 data bytes.

#include <Arduino.h>
#include <SPI.h>
#include "config.h"
#include "crc16.h"

class ADS1262 {
public:
    // spiId is accepted for API symmetry with the MicroPython version but
    // always resolves to the global SPI object (SPI0 on GPIO 0-3).
    ADS1262(uint8_t spiId, uint8_t csPin, uint8_t startPin,
            uint8_t resetPin, uint8_t drdyPin);

    // Initialise SPI, configure pins, hardware reset, write all config registers.
    // Must be called once from setup1() before startContinuous().
    void begin();

    // Configure all ADS1262 registers for load cell measurement.
    // Called internally by begin(); exposed for re-init after a rate change.
    void configure(uint8_t dataRateCode = DR_7200, uint8_t gainCode = GAIN_32);

    // Send START1 command — begins continuous conversion.
    void startContinuous();

    // Send STOP1 command.
    void stopContinuous();

    // Block until DRDY goes LOW (1000 ms timeout).
    // Reads 6 bytes: DATA(4, big-endian signed int32) + CRC_H + CRC_L.
    // Verifies CRC-16/CCITT of the 4 data bytes.
    // Returns raw signed 32-bit count.
    // Throws (sets errorFlag) on CRC mismatch or timeout; caller must check hasError().
    int32_t readData();

    // Returns true if the last readData() call failed (CRC or timeout).
    bool hasError() const { return _error; }
    void clearError()     { _error = false; }

    // Hot-swap data rate: write MODE2 only; conversion continues uninterrupted.
    // spsCode: 0=400, 1=1200, 2=7200, 3=14400
    void setDataRate(uint8_t spsCode);

    // Convert raw ADC counts to differential voltage (V).
    // V = (counts / 2^31) * (VREF / GAIN)
    float countsToVolts(int32_t counts) const;

    // Hardware reset: assert RESET LOW for 100 µs, then HIGH; wait 1 ms startup.
    void hardwareReset();

private:
    uint8_t _cs;
    uint8_t _start;
    uint8_t _reset;
    uint8_t _drdy;
    bool    _error;

    void    _writeReg(uint8_t reg, uint8_t value);
    uint8_t _readReg(uint8_t reg);
    void    _csLow();
    void    _csHigh();
};
