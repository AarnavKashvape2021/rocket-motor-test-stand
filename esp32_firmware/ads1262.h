#pragma once
// ads1262.h — ADS1262 32-bit delta-sigma ADC driver for ESP32.
//
// Single channel: load cell differential pair on AIN2(+)/AIN3(-), PGA gain 32,
// 4800 SPS through the sinc4 filter, ratiometric to the external reference on AIN0/AIN1
// (PCB rev A: the +5VA excitation rail and GND). All of it is in config.h.
//
// INTERFACE = 0x04 (STATUS byte on, checksum off; datasheet Table 9-37).
// RDATA1 response: [STATUS][D3][D2][D1][D0] = 5 bytes, so the full frame including
// the command byte is 6 bytes. config.h static_asserts that INTERFACE matches this.
//
// TWO READ PATHS
// --------------
// readData()      Self-contained: opens an SPI transaction, waits for DRDY, reads,
//                 closes. Used at boot for taring and register checks.
// readStreaming() Assumes beginStream() has already opened and is HOLDING the SPI
//                 transaction, and that DRDY is already low. Used by the core-0 ADC
//                 task at full rate. Holding the transaction matters: arduino-esp32
//                 routes transferBytes() to the no-lock variant while _inTransaction
//                 is set, which removes a mutex take/give from every sample. (That was
//                 essential at the old 38400 SPS; at 4800 SPS it is just headroom.)
//
// The two must never overlap — nothing else may touch the bus between beginStream()
// and endStream().
//
// DRDY IS POLLED, NOT INTERRUPT-DRIVEN
// ------------------------------------
// The Teensy build used a FALLING-edge ISR to set a flag that loop() picked up. Here
// the ADC task owns core 0 outright, so it polls DRDY directly: lower latency, no ISR
// dispatch overhead at 38 kHz, and no flag-vs-loop race. Polling is self-synchronising
// because DRDY returns HIGH on the first SCLK of the data read, so a wait-for-LOW then
// read loop can never return the same conversion twice.

#include <Arduino.h>
#include <SPI.h>
#include "config.h"

struct AdcSample {
    int32_t raw;
    uint8_t status;
    bool    error;   // true = DRDY timeout, raw/status are meaningless
};

class ADS1262 {
public:
    ADS1262(SPIClass& spi, uint8_t csPin, uint8_t startPin,
            uint8_t resetPin, uint8_t drdyPin);

    // Init SPI bus + pin directions, hardware reset, write the register set.
    // Leaves the ADC configured but STOPPED — call startContinuous() after.
    void begin();

    void configure();
    void startContinuous();
    void stopContinuous();
    void hardwareReset();

    // Verify REG_ID reports an ADS1262. Returns false on mismatch.
    bool verifyId();

    // Read back every register configure() writes (MODE2 at the operational rate, so call
    // it after any setDataRate() detour). Prints each mismatch, or one OK line, and returns
    // the mismatch count. Any mismatch means the sample data cannot be trusted.
    // Stops ADC1 conversions first and leaves them stopped: register reads taken while
    // converting can read bit 0 as 1 (see ads1262.cpp). Call startContinuous() after.
    // Not for use while streaming.
    uint8_t verifyRegisters();

    // ADC1 system offset calibration (SYOCAL1). Measures the live input, i.e. the bridge's
    // own zero offset plus whatever load is on the cell, and stores it in OFCAL, so it acts
    // as a hardware tare. Call once at boot after configure(). Keeps the OFCAL value so
    // recover() can restore it. Leaves ADC1 converting.
    void systemOffsetCal();

    // OFCAL from the last systemOffsetCal(), in 32-bit output counts (1 OFCAL LSB = 256).
    int32_t offsetCalCounts() const;

    // Write MODE2 = (gain << 4) | drCode. Pass a DR_* code from config.h.
    void setDataRate(uint8_t drCode);

    // Self-contained read. Blocks on DRDY up to timeoutUs.
    AdcSample readData(uint32_t timeoutUs = ADS_DRDY_TIMEOUT_US);

    // -- streaming path (core-0 ADC task only) ------------------------------
    void beginStream();
    void endStream();

    // Spin until DRDY goes low. Returns false on timeout.
    bool waitDrdy(uint32_t timeoutUs);

    // Read the 6-byte frame with the transaction already held and DRDY already low.
    void readStreaming(int32_t& raw, uint8_t& status);

    // Recover a wedged ADC: hardware reset, re-apply registers and the saved OFCAL, restart
    // conversions. Safe to call from the streaming path — it closes and reopens the stream itself.
    void recover();

    // -- diagnostics --------------------------------------------------------
    uint8_t  readReg(uint8_t reg) { return _readReg(reg); }
    uint32_t consumeResetCount() { uint32_t n = _resetCount; _resetCount = 0; return n; }
    float    countsToVolts(int32_t counts) const;

private:
    SPIClass&   _spi;
    SPISettings _settings;
    uint8_t     _cs, _start, _reset, _drdy;
    bool        _streaming;
    uint32_t    _resetCount;
    uint8_t     _ofcal[3];     // OFCAL0..2 (LSB first) saved by systemOffsetCal()
    bool        _ofcalSaved;

    void    _writeReg(uint8_t reg, uint8_t value);
    uint8_t _readReg(uint8_t reg);
    void    _sendCmd(uint8_t cmd);
    void    _csLow();
    void    _csHigh();
};
