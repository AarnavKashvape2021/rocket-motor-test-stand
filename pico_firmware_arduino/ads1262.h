#pragma once
// ads1262.h — ADS1262 32-bit delta-sigma ADC driver.
// SPI interface, dual-channel, STATUS byte + CRC-16, chop mode, SFOCAL on boot.
//
// RDATA1 response with INTERFACE_STATUS_AND_CRC (0x0C):
//   Wire layout: [STATUS][DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L] = 7 bytes.
//   CRC-16 computed over all 5 bytes (STATUS + DATA).

#include <Arduino.h>
#include <SPI.h>
#include "config.h"
#include "crc16.h"

struct AdcSample {
    int32_t raw;
    uint8_t status;
    bool    error;   // true = CRC mismatch or DRDY timeout
};

class ADS1262 {
public:
    ADS1262(uint8_t spiId, uint8_t csPin, uint8_t startPin,
            uint8_t resetPin, uint8_t drdyPin);

    void begin();
    void configure();
    void startContinuous();
    void stopContinuous();
    void hardwareReset();

    // Read one sample (7-byte frame, blocks on DRDY up to DRDY_TIMEOUT_MS).
    // Returns AdcSample with error=true on CRC mismatch or DRDY timeout.
    // On timeout, triggers hardwareReset() + configure() before returning.
    AdcSample readData();

    // Switch MUX, gain, and reference for the given channel (CH_LOADCELL / CH_PRESSURE).
    void setChannel(uint8_t ch);

    // Attach a FALLING-edge interrupt on DRDY pin; ISR should set a volatile flag.
    void enableDrdyIrq(void (*isr)());

    // Verify REG_ID == 0x21. Returns false if ID mismatch.
    bool verifyId();

    // Send SFOCAL1 command (self offset calibration). Call once at boot after configure().
    void sfocal();

    void setDataRate(uint8_t spsCode);
    float countsToVolts(int32_t counts) const;

    uint8_t currentChannel() const { return _currentChannel; }

private:
    uint8_t _cs, _start, _reset, _drdy;
    uint8_t _currentChannel;

    void    _writeReg(uint8_t reg, uint8_t value);
    uint8_t _readReg(uint8_t reg);
    void    _csLow();
    void    _csHigh();
};
