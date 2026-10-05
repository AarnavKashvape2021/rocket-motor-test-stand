#include "ads1262.h"

ADS1262::ADS1262(uint8_t spiId, uint8_t csPin, uint8_t startPin,
                 uint8_t resetPin, uint8_t drdyPin)
    : _cs(csPin), _start(startPin), _reset(resetPin), _drdy(drdyPin),
      _currentChannel(CH_LOADCELL)
{
    (void)spiId;
}

void ADS1262::begin() {
    pinMode(_cs,    OUTPUT); digitalWrite(_cs,    HIGH);
    pinMode(_start, OUTPUT); digitalWrite(_start, LOW);
    pinMode(_reset, OUTPUT); digitalWrite(_reset, HIGH);
    pinMode(_drdy,  INPUT);

    SPI.setMISO(SPI_MISO_PIN);
    SPI.setMOSI(SPI_MOSI_PIN);
    SPI.setSCK(SPI_SCK_PIN);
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
    // INTERFACE: STATUS byte (bit3) + CRC-16 (bits[2:1]=10) = 0x0C
    _writeReg(REG_INTERFACE, INTERFACE_STATUS_AND_CRC);

    // MODE0: input chop bits[2:1]=01 = 0x02
    _writeReg(REG_MODE0, 0x02);

    // MODE1: FILTER[2:0] is bits[7:5]. Never written before, so it sat at the
    // POR default 0x80 (FIR). 0x00 = sinc1, matching teensy_firmware c6a4db1.
    _writeReg(REG_MODE1, 0x00);

    // MODE2: per datasheet Table 9-40, bit7=BYPASS, bits[6:4]=GAIN, bits[3:0]=DR.
    // The old (DR << 4) | GAIN put DR_7200's 0x0C into BYPASS+GAIN (PGA bypassed)
    // and GAIN_32's 0x05 into DR (50 SPS) — same bug as teensy_firmware 38cf4da.
    _writeReg(REG_MODE2, (uint8_t)((GAIN_32 << 4) | DR_7200));

    // INPMUX: AIN0/AIN1 differential
    _writeReg(REG_INPMUX, 0x01);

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
    return (_readReg(REG_ID) == 0x21);
}

void ADS1262::sfocal() {
    _csLow(); SPI.transfer(ADS_CMD_SFOCAL1); _csHigh();
    delay(100);
}

AdcSample ADS1262::readData() {
    AdcSample result = {0, 0, false};

    uint32_t start = millis();
    while (digitalRead(_drdy) == HIGH) {
        if (millis() - start > DRDY_TIMEOUT_MS) {
            hardwareReset();
            delay(10);
            configure();
            result.error = true;
            return result;
        }
    }

    // 7 bytes: [STATUS][D3][D2][D1][D0][CRC_H][CRC_L]
    uint8_t buf[7];
    _csLow();
    SPI.transfer(ADS_CMD_RDATA1);
    for (int i = 0; i < 7; i++) buf[i] = SPI.transfer(0x00);
    _csHigh();

    // CRC over bytes 0-4 (STATUS + DATA)
    uint16_t calcCrc = crc16(buf, 5);
    uint16_t recvCrc = ((uint16_t)buf[5] << 8) | buf[6];
    if (calcCrc != recvCrc) {
        result.error = true;
        return result;
    }

    uint32_t raw = ((uint32_t)buf[1] << 24) | ((uint32_t)buf[2] << 16) |
                   ((uint32_t)buf[3] << 8)  |  (uint32_t)buf[4];
    result.raw    = (int32_t)raw;
    result.status = buf[0];
    return result;
}

void ADS1262::setChannel(uint8_t ch) {
    if (ch == CH_LOADCELL) {
        _writeReg(REG_INPMUX, 0x01);
        _writeReg(REG_MODE2, (uint8_t)((GAIN_32 << 4) | DR_7200));
        _writeReg(REG_REFMUX, LOADCELL_REFMUX);
    } else {
        _writeReg(REG_INPMUX, (uint8_t)((PRESSURE_MUXP << 4) | PRESSURE_MUXN));
        _writeReg(REG_MODE2, (uint8_t)((PRESSURE_GAIN_CODE << 4) | DR_7200));
        _writeReg(REG_REFMUX, PRESSURE_REFMUX);
    }
    _currentChannel = ch;
}

void ADS1262::enableDrdyIrq(void (*isr)()) {
    attachInterrupt(digitalPinToInterrupt(_drdy), isr, FALLING);
}

void ADS1262::setDataRate(uint8_t spsCode) {
    if (spsCode >= SPS_CODE_COUNT) return;
    uint8_t drCode = SPS_CODE_MAP[spsCode].drCode;
    uint8_t gain   = (_currentChannel == CH_LOADCELL) ? GAIN_32 : PRESSURE_GAIN_CODE;
    _writeReg(REG_MODE2, (uint8_t)((gain << 4) | drCode));
}

float ADS1262::countsToVolts(int32_t counts) const {
    float gain = (_currentChannel == CH_LOADCELL) ? (float)ADS_PGA_GAIN : 1.0f;
    return ((float)counts / 2147483648.0f) * (ADS_VREF_V / gain);
}
