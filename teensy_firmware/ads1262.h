#pragma once
// ads1262.h — ADS1262 32-bit delta-sigma ADC driver.
// SPI interface, dual-channel, STATUS byte only, chop mode, SFOCAL on boot.
//
// INTERFACE = 0x08 (STATUS_ONLY). CRC bit has no effect on this chip.
// RDATA1 response: [STATUS][D3][D2][D1][D0] = 5 bytes.

#include <Arduino.h>
#include <SPI.h>
#include "config.h"

struct AdcSample {
    int32_t raw;
    uint8_t status;
    bool    error;   // true = DRDY timeout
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

    // Read one sample (5-byte frame, blocks on DRDY up to timeoutMs).
    // Default timeoutMs = DRDY_TIMEOUT_MS, sized for 7200 SPS burst fault detection.
    // Pass a larger value at slower data rates — chop mode roughly halves the
    // effective DRDY period, so 400 SPS + chop lands right at the 5 ms default.
    // Returns AdcSample with error=true on DRDY timeout.
    // A single timeout is usually just transient jitter — the ADC keeps converting
    // on its own in continuous mode, so it just returns an error and lets the next
    // DRDY cycle recover naturally. Only after RESET_AFTER_N_TIMEOUTS consecutive
    // misses (a genuine hang, not jitter) does it force hardwareReset()+configure().
    AdcSample readData(uint32_t timeoutMs = DRDY_TIMEOUT_MS);

    // Switch MUX, gain, and reference for the given channel (CH_LOADCELL / CH_STRAIN).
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

    // Diagnostic: read any register back directly (e.g. REG_MODE2 to verify
    // the configured data rate/gain actually took effect on the chip).
    uint8_t readReg(uint8_t reg) { return _readReg(reg); }

    // Diagnostic: number of times readData() escalated to a full hardwareReset()
    // (RESET_AFTER_N_TIMEOUTS consecutive misses) since the last call. Clears on read.
    uint32_t consumeResetCount() { uint32_t n = _resetCount; _resetCount = 0; return n; }

private:
    uint8_t  _cs, _start, _reset, _drdy;
    uint8_t  _currentChannel;
    uint8_t  _consecutiveTimeouts;
    uint32_t _resetCount;

    void    _writeReg(uint8_t reg, uint8_t value);
    uint8_t _readReg(uint8_t reg);
    void    _csLow();
    void    _csHigh();
};
