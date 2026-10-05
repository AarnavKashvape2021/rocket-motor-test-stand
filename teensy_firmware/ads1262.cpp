#include "ads1262.h"

ADS1262::ADS1262(uint8_t spiId, uint8_t csPin, uint8_t startPin,
                 uint8_t resetPin, uint8_t drdyPin)
    : _cs(csPin), _start(startPin), _reset(resetPin), _drdy(drdyPin),
      _currentChannel(CH_LOADCELL), _consecutiveTimeouts(0), _resetCount(0)
{
    (void)spiId;
}

void ADS1262::begin() {
    pinMode(_cs,    OUTPUT); digitalWrite(_cs,    HIGH);
    pinMode(_start, OUTPUT); digitalWrite(_start, LOW);
    pinMode(_reset, OUTPUT); digitalWrite(_reset, HIGH);
    pinMode(_drdy,  INPUT);

    // Teensy 4.1 default SPI bus is already bound to pins 11/12/13.
    // SPI.setMISO/MOSI/SCK() are RP2040-specific and not needed here.
    SPI.begin();

    delay(100);
    hardwareReset();
    delay(100);
    configure();
}

void ADS1262::hardwareReset() {
    digitalWrite(_reset, LOW);
    delayMicroseconds(100);
    digitalWrite(_reset, HIGH);
    delay(1);
}

void ADS1262::_csLow() {
    SPI.beginTransaction(SPISettings(ADS_SPI_BAUDRATE, MSBFIRST, SPI_MODE1));
    digitalWrite(_cs, LOW);
}

void ADS1262::_csHigh() {
    digitalWrite(_cs, HIGH);
    SPI.endTransaction();
}

void ADS1262::_writeReg(uint8_t reg, uint8_t value) {
    _csLow();
    SPI.transfer(ADS_CMD_WREG | (reg & 0x1F));
    SPI.transfer(0x00);
    SPI.transfer(value);
    _csHigh();
}

uint8_t ADS1262::_readReg(uint8_t reg) {
    _csLow();
    SPI.transfer(ADS_CMD_RREG | (reg & 0x1F));
    SPI.transfer(0x00);
    uint8_t val = SPI.transfer(0x00);
    _csHigh();
    return val;
}

void ADS1262::configure() {
    // INTERFACE: STATUS byte only (0x08). CRC bit ineffective on this chip.
    _writeReg(REG_INTERFACE, INTERFACE_STATUS_ONLY);

    // MODE0: per datasheet Table 9-38, CHOP is bits[5:4] (not [2:1] as an earlier
    // comment here claimed) — chop was never actually enabled by 0x02, which just
    // set DELAY[3:0]=0010 (17us). Leave chop off (0x00): plain conversions, no delay.
    _writeReg(REG_MODE0, 0x00);

    // MODE1: FILTER[2:0] bits[7:5] — this register was never written before, so it
    // sat at its POR default (0x80 = FIR mode). FIR only supports 2.5/5/10/20 SPS
    // (datasheet 9.3.10.2), but MODE2.DR is set to 400/7200 SPS elsewhere in this
    // driver — an unsupported FIR+high-rate combination, which is undefined behavior
    // and the likely real cause of the erratic DRDY timing chased this whole session.
    // Sinc1 (000) supports the full 2.5-38400 SPS range used here.
    _writeReg(REG_MODE1, 0x00);

    // MODE2: per datasheet Table 9-40, bit7=BYPASS, bits[6:4]=GAIN[2:0], bits[3:0]=DR[3:0]
    // — the reverse of what this file previously assumed. (DR<<4)|GAIN put DR_7200's
    // 0x0C in the BYPASS+GAIN field (setting BYPASS=1, bypassing the PGA entirely) and
    // GAIN_32's 0x05 in the DR field (meaning "50 SPS", not 7200) — the real, verified
    // root cause of the erratic DRDY timing chased this whole session: the ADC was
    // genuinely, correctly running at 50 SPS the entire time, just not the 7200 SPS
    // every constant and comment in this codebase assumed. GAIN_32, GAIN_1 etc. are
    // 3-bit codes (0-5) so they never set the BYPASS bit when placed in bits[6:4].
    _writeReg(REG_MODE2, (uint8_t)((GAIN_32 << 4) | DR_7200));

    // INPMUX: AIN0(+)/AIN2(−) differential
    _writeReg(REG_INPMUX, (uint8_t)((LOADCELL_MUXP << 4) | LOADCELL_MUXN));

    // REFMUX: REFP0/REFN0 ratiometric for load cell
    _writeReg(REG_REFMUX, LOADCELL_REFMUX);

    _writeReg(REG_IDACMUX, 0xFF);
    _writeReg(REG_IDACMAG, 0x00);

    _currentChannel = CH_LOADCELL;
}

void ADS1262::startContinuous() {
    _csLow(); SPI.transfer(ADS_CMD_START1); _csHigh();
}

void ADS1262::stopContinuous() {
    _csLow(); SPI.transfer(ADS_CMD_STOP1); _csHigh();
}

bool ADS1262::verifyId() {
    uint8_t id = _readReg(REG_ID);
    Serial.print("(got 0x"); Serial.print(id, HEX); Serial.print(") ");
    // Datasheet Table 9-35: DEV_ID[2:0] = 000 for ADS1262 (bits [7:5])
    // REV_ID[4:0] can change between silicon revisions without notice
    return (id & 0xE0) == 0x00;
}

void ADS1262::sfocal() {
    // ADS1262 requires the ADC to be actively converting before SFOCAL1 is issued.
    // Sequence matches calibration sketch: START1 → one cycle → SFOCAL1 → wait → START1.
    _csLow(); SPI.transfer(ADS_CMD_START1);  _csHigh();
    delay(50);
    _csLow(); SPI.transfer(ADS_CMD_SFOCAL1); _csHigh();
    delay(500);   // SFOCAL1 stops the ADC when complete
    _csLow(); SPI.transfer(ADS_CMD_START1);  _csHigh();
    delay(100);
}

AdcSample ADS1262::readData(uint32_t timeoutMs) {
    AdcSample result = {0, 0, false};

    uint32_t start = millis();
    while (digitalRead(_drdy) == HIGH) {
        if (millis() - start > timeoutMs) {
            _consecutiveTimeouts++;
            if (_consecutiveTimeouts >= RESET_AFTER_N_TIMEOUTS) {
                // Genuine hang, not jitter — the ADC hasn't recovered on its own
                // over several consecutive misses. Force it back to a known state.
                _resetCount++;
                hardwareReset();
                delay(10);
                configure();
                startContinuous();  // must restart after reset — configure() leaves ADC stopped
                delay(30);          // let it actually settle before the next attempt
                _consecutiveTimeouts = 0;
            }
            // else: likely transient jitter — the ADC keeps converting on its own in
            // continuous mode, so just report the miss and let the next DRDY cycle
            // recover naturally. No reset (that would be a bigger disturbance than
            // the miss itself, and was previously causing a self-sustaining cascade).
            result.error = true;
            return result;
        }
    }
    _consecutiveTimeouts = 0;  // got a real reading — reset the failure streak

    // 5 bytes: [STATUS][D3][D2][D1][D0]
    uint8_t buf[5];
    _csLow();
    SPI.transfer(ADS_CMD_RDATA1);
    for (int i = 0; i < 5; i++) buf[i] = SPI.transfer(0x00);
    _csHigh();

    uint32_t raw = ((uint32_t)buf[1] << 24) | ((uint32_t)buf[2] << 16) |
                   ((uint32_t)buf[3] << 8)  |  (uint32_t)buf[4];
    result.raw    = (int32_t)raw;
    result.status = buf[0];
    return result;
}

void ADS1262::setChannel(uint8_t ch) {
    // MODE2 field order is (GAIN << 4) | DR — see the comment in configure().
    if (ch == CH_LOADCELL) {
        _writeReg(REG_INPMUX, (uint8_t)((LOADCELL_MUXP << 4) | LOADCELL_MUXN));
        _writeReg(REG_MODE2, (uint8_t)((GAIN_32 << 4) | DR_7200));
        _writeReg(REG_REFMUX, LOADCELL_REFMUX);
    } else if (ch == CH_STRAIN) {
        _writeReg(REG_INPMUX, (uint8_t)((STRAIN_MUXP << 4) | STRAIN_MUXN));
        _writeReg(REG_MODE2, (uint8_t)((STRAIN_GAIN_CODE << 4) | DR_7200));
        _writeReg(REG_REFMUX, STRAIN_REFMUX);
    } else {  // CH_THERMISTOR
        _writeReg(REG_INPMUX, (uint8_t)((THERM_MUXP << 4) | THERM_MUXN));
        _writeReg(REG_MODE2, (uint8_t)((THERM_GAIN_CODE << 4) | DR_7200));
        _writeReg(REG_REFMUX, THERM_REFMUX);
    }
    _currentChannel = ch;
}

void ADS1262::enableDrdyIrq(void (*isr)()) {
    attachInterrupt(digitalPinToInterrupt(_drdy), isr, FALLING);
}

void ADS1262::setDataRate(uint8_t spsCode) {
    if (spsCode >= SPS_CODE_COUNT) return;
    uint8_t drCode = SPS_CODE_MAP[spsCode].drCode;
    uint8_t gain;
    if      (_currentChannel == CH_LOADCELL)   gain = GAIN_32;
    else if (_currentChannel == CH_STRAIN)     gain = STRAIN_GAIN_CODE;
    else                                        gain = THERM_GAIN_CODE;
    // MODE2 field order is (GAIN << 4) | DR — see the comment in configure().
    _writeReg(REG_MODE2, (uint8_t)((gain << 4) | drCode));
}

float ADS1262::countsToVolts(int32_t counts) const {
    float gain = (_currentChannel == CH_LOADCELL) ? (float)ADS_PGA_GAIN : 1.0f;
    return ((float)counts / 2147483648.0f) * (ADS_VREF_V / gain);
}
