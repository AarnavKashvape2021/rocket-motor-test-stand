// ads1262.cpp — ADS1262 SPI driver implementation.
// See ads1262.h for protocol notes and RDATA1 byte layout.

#include "ads1262.h"

ADS1262::ADS1262(uint8_t spiId, uint8_t csPin, uint8_t startPin,
                 uint8_t resetPin, uint8_t drdyPin)
    : _cs(csPin), _start(startPin), _reset(resetPin), _drdy(drdyPin), _error(false)
{
    (void)spiId;  // Always uses global SPI (SPI0 on RP2350 GPIO 0-3)
}

void ADS1262::begin() {
    // Configure control pins
    pinMode(_cs,    OUTPUT);
    pinMode(_start, OUTPUT);
    pinMode(_reset, OUTPUT);
    pinMode(_drdy,  INPUT);

    digitalWrite(_cs,    HIGH);  // CS idle HIGH (active LOW)
    digitalWrite(_start, LOW);   // Hold start low until configure() sends START1
    digitalWrite(_reset, HIGH);

    // Configure SPI0 pins for RP2350 GPIO 0-3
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
    delay(1);  // 4096 tCLK startup (~0.6 ms at 7.68 MHz CLKIN, use 1 ms margin)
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
    SPI.transfer(0x00);  // Write 1 register (count = 0 → 1 reg)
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

void ADS1262::configure(uint8_t dataRateCode, uint8_t gainCode) {
    // MODE2: data rate in bits [7:4], PGA gain in bits [2:0]
    _writeReg(REG_MODE2, (uint8_t)((dataRateCode << 4) | gainCode));

    // INPMUX: AIN0 positive (bits[7:4]=0x0), AIN1 negative (bits[3:0]=0x1)
    _writeReg(REG_INPMUX, 0x01);

    // REFMUX: internal 2.5V reference (value 0x00)
    _writeReg(REG_REFMUX, 0x00);

    // INTERFACE: CRC-16 enabled (bits[2:1]=10), no STATUS byte
    // With this setting, RDATA1 returns: DATA(4 bytes) + CRC_H + CRC_L = 6 bytes.
    _writeReg(REG_INTERFACE, INTERFACE_CRC_ENABLED);

    // IDACMUX / IDACMAG: IDACs off
    _writeReg(REG_IDACMUX, 0xFF);
    _writeReg(REG_IDACMAG, 0x00);
}

void ADS1262::startContinuous() {
    _csLow();
    SPI.transfer(ADS_CMD_START1);
    _csHigh();
}

void ADS1262::stopContinuous() {
    _csLow();
    SPI.transfer(ADS_CMD_STOP1);
    _csHigh();
}

int32_t ADS1262::readData() {
    _error = false;

    // Wait for DRDY to go LOW (active LOW = new data ready), 1000 ms timeout
    uint32_t start = millis();
    while (digitalRead(_drdy) == HIGH) {
        if (millis() - start > 1000) {
            _error = true;
            return 0;
        }
    }

    // Issue RDATA1 and read 6 bytes: [DATA3][DATA2][DATA1][DATA0][CRC_H][CRC_L]
    uint8_t buf[6];
    _csLow();
    SPI.transfer(ADS_CMD_RDATA1);
    for (int i = 0; i < 6; i++) {
        buf[i] = SPI.transfer(0x00);
    }
    _csHigh();

    // Verify CRC-16/CCITT of the 4 data bytes
    uint16_t calcCrc = crc16(buf, 4);
    uint16_t recvCrc = ((uint16_t)buf[4] << 8) | buf[5];  // CRC_H then CRC_L
    if (calcCrc != recvCrc) {
        _error = true;
        return 0;
    }

    // Decode signed 32-bit big-endian from bytes 0-3
    uint32_t raw = ((uint32_t)buf[0] << 24) |
                   ((uint32_t)buf[1] << 16) |
                   ((uint32_t)buf[2] << 8)  |
                    (uint32_t)buf[3];
    return (int32_t)raw;
}

void ADS1262::setDataRate(uint8_t spsCode) {
    if (spsCode >= SPS_CODE_COUNT) return;
    uint8_t drCode = SPS_CODE_MAP[spsCode].drCode;
    // Hot-write MODE2 only; conversion continues uninterrupted
    _writeReg(REG_MODE2, (uint8_t)((drCode << 4) | GAIN_32));
}

float ADS1262::countsToVolts(int32_t counts) const {
    // V = (counts / 2^31) * (VREF / GAIN)
    return ((float)counts / 2147483648.0f) * (ADS_VREF_V / (float)ADS_PGA_GAIN);
}
