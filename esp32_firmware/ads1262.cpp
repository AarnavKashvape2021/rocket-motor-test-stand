// ads1262.cpp — ADS1262 driver implementation for ESP32.

#include "ads1262.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

// Direct GPIO bank writes. digitalRead/digitalWrite cost roughly a microsecond each
// on this core, which is 4% of a 26 us sample period spent on pin bit-twiddling.
// Both pins are static_assert'd below GPIO32 in config.h, so the low-bank registers
// are always the right ones.
static inline void gpioFastSet(uint8_t pin) { REG_WRITE(GPIO_OUT_W1TS_REG, 1UL << pin); }
static inline void gpioFastClr(uint8_t pin) { REG_WRITE(GPIO_OUT_W1TC_REG, 1UL << pin); }
static inline bool gpioFastLow(uint8_t pin) { return (REG_READ(GPIO_IN_REG) & (1UL << pin)) == 0; }

ADS1262::ADS1262(SPIClass& spi, uint8_t csPin, uint8_t startPin,
                 uint8_t resetPin, uint8_t drdyPin)
    : _spi(spi),
      _settings(ADS_SPI_BAUDRATE, MSBFIRST, SPI_MODE1),
      _cs(csPin), _start(startPin), _reset(resetPin), _drdy(drdyPin),
      _streaming(false), _resetCount(0)
{
}

void ADS1262::begin() {
    pinMode(_cs,    OUTPUT); digitalWrite(_cs,    HIGH);
    pinMode(_start, OUTPUT); digitalWrite(_start, LOW);
    pinMode(_reset, OUTPUT); digitalWrite(_reset, HIGH);
    pinMode(_drdy,  INPUT);

    // Explicit pin mapping — these are not the VSPI defaults, they are routed
    // through the GPIO matrix. ss = -1 because CS is driven by hand so it can stay
    // low across a whole multi-byte frame.
    _spi.begin(ADS_SPI_SCK_PIN, ADS_SPI_MISO_PIN, ADS_SPI_MOSI_PIN, -1);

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
    if (!_streaming) _spi.beginTransaction(_settings);
    gpioFastClr(_cs);
}

void ADS1262::_csHigh() {
    gpioFastSet(_cs);
    if (!_streaming) _spi.endTransaction();
}

void ADS1262::_sendCmd(uint8_t cmd) {
    _csLow();
    _spi.transfer(cmd);
    _csHigh();
}

void ADS1262::_writeReg(uint8_t reg, uint8_t value) {
    _csLow();
    _spi.transfer(ADS_CMD_WREG | (reg & 0x1F));
    _spi.transfer(0x00);
    _spi.transfer(value);
    _csHigh();
}

uint8_t ADS1262::_readReg(uint8_t reg) {
    _csLow();
    _spi.transfer(ADS_CMD_RREG | (reg & 0x1F));
    _spi.transfer(0x00);
    uint8_t val = _spi.transfer(0x00);
    _csHigh();
    return val;
}

// Every register configure() writes, in write order, with the value it must read back.
// One table for both directions, so the boot read-back can never drift from what was
// written. Static fire 2 fired with INTERFACE wrong and only a printed warning.
struct RegSetting {
    uint8_t     reg;
    uint8_t     value;
    const char* name;
};

static const RegSetting kRegs[] = {
    // POWER first: clears the RESET flag (STATUS bit 0) before anything else, and keeps
    // the internal reference at its default.
    {REG_POWER, ADS_POWER_VALUE, "POWER"},

    // INTERFACE: STATUS byte on, checksum off (0x04) — the frame the read paths decode.
    {REG_INTERFACE, INTERFACE_STATUS_ONLY, "INTERFACE"},

    // MODE0: per datasheet Table 9-38, CHOP is bits[5:4]. Leave chop off and DELAY
    // at zero (0x00) — plain back-to-back conversions. Chop roughly halves the
    // effective DRDY rate, and sinc4 already rejects what chop would.
    {REG_MODE0, 0x00, "MODE0"},

    // MODE1: FILTER[2:0] is bits[7:5]; sensor bias off. The POR default is 0x80 = FIR,
    // which only supports 2.5/5/10/20 SPS (datasheet 9.3.10.2). LOADCELL_FILTER is
    // checked against the data rate in config.h (sinc1-4 only exist up to 7200 SPS).
    {REG_MODE1, LOADCELL_FILTER, "MODE1"},

    // MODE2: bit7=BYPASS, bits[6:4]=GAIN[2:0], bits[3:0]=DR[3:0]. The GAIN_* codes are
    // 3-bit (0-5) so placing them in bits[6:4] never sets BYPASS. Getting this field
    // order backwards is what silently ran the Teensy build at 50 SPS with the PGA
    // bypassed, so it is worth restating: gain goes high, data rate goes low.
    {REG_MODE2, (uint8_t)((LOADCELL_GAIN_CODE << 4) | DR_OPERATIONAL), "MODE2"},

    // INPMUX: AIN0(+)/AIN1(-) differential — the load cell pair.
    {REG_INPMUX, (uint8_t)((LOADCELL_MUXP << 4) | LOADCELL_MUXN), "INPMUX"},

    // REFMUX: AVDD/AVSS, ratiometric with the bridge excitation.
    {REG_REFMUX, LOADCELL_REFMUX, "REFMUX"},

    // Excitation current sources off — the bridge supplies its own.
    {REG_IDACMUX, IDACMUX_NO_CONNECTION, "IDACMUX"},
    {REG_IDACMAG, 0x00, "IDACMAG"},
};

static constexpr size_t kRegCount = sizeof(kRegs) / sizeof(kRegs[0]);

void ADS1262::configure() {
    for (size_t i = 0; i < kRegCount; i++) {
        _writeReg(kRegs[i].reg, kRegs[i].value);
    }
}

uint8_t ADS1262::verifyRegisters() {
    // Stop conversions first. While ADC1 converts and its data go unread, DOUT/DRDY
    // pulses high for 16 fCLK (~2.2 us) before each new conversion (datasheet 9.4.6).
    // A register read whose last bit lands on that pulse reads bit 0 as 1. Measured
    // on the bench with tools/spi_diag: 0.5-0.75% of reads at 4800 SPS, independent of
    // SPI clock, enough to halt about 1 boot in 15 with nothing wrong. With conversions
    // stopped: 0 errors in 270,000 reads. The wait covers a conversion already in
    // progress when STOP1 arrives (two periods at the slowest rate used, 400 SPS).
    _sendCmd(ADS_CMD_STOP1);
    delay(5);

    uint8_t mismatches = 0;
    for (size_t i = 0; i < kRegCount; i++) {
        const uint8_t got = _readReg(kRegs[i].reg);
        if (got != kRegs[i].value) {
            Serial.printf("[ADC] !! %s=0x%02X expect 0x%02X\n", kRegs[i].name, got, kRegs[i].value);
            mismatches++;
        }
    }
    if (mismatches == 0) {
        Serial.printf("[ADC] register check OK (%u registers)\n", (unsigned)kRegCount);
    }
    return mismatches;
}

void ADS1262::startContinuous() { _sendCmd(ADS_CMD_START1); }
void ADS1262::stopContinuous()  { _sendCmd(ADS_CMD_STOP1);  }

bool ADS1262::verifyId() {
    uint8_t id = _readReg(REG_ID);
    Serial.print("(got 0x"); Serial.print(id, HEX); Serial.print(") ");
    // Datasheet Table 9-35: DEV_ID[2:0] = 000 for ADS1262 (bits [7:5]).
    // REV_ID[4:0] can change between silicon revisions without notice.
    // 0x00 is refused as well: it is what a DIN or DOUT line stuck low reads. Bench B4
    // (2026-11-21): with DIN pulled, every register read 0x00 and the DEV_ID test alone
    // passed it. A real part with REV_ID 0 would also be refused; that fails safe, and
    // the value is printed above. 0xFF (a line stuck high) already fails DEV_ID.
    return id != 0x00 && (id & 0xE0) == 0x00;
}

void ADS1262::sfocal() {
    // The ADS1262 must already be converting before SFOCAL1 is accepted.
    // Sequence: START1 -> settle -> SFOCAL1 -> wait for completion -> START1.
    _sendCmd(ADS_CMD_START1);
    delay(50);
    _sendCmd(ADS_CMD_SFOCAL1);
    delay(500);   // SFOCAL1 stops the ADC when it completes
    _sendCmd(ADS_CMD_START1);
    delay(100);
}

void ADS1262::setDataRate(uint8_t drCode) {
    _writeReg(REG_MODE2, (uint8_t)((LOADCELL_GAIN_CODE << 4) | (drCode & 0x0F)));
}

void ADS1262::beginStream() {
    if (_streaming) return;
    _spi.beginTransaction(_settings);
    _streaming = true;
}

void ADS1262::endStream() {
    if (!_streaming) return;
    _streaming = false;
    _spi.endTransaction();
}

bool ADS1262::waitDrdy(uint32_t timeoutUs) {
    const uint32_t start = micros();
    while (!gpioFastLow(_drdy)) {
        if ((uint32_t)(micros() - start) > timeoutUs) return false;
    }
    return true;
}

void ADS1262::readStreaming(int32_t& raw, uint8_t& status) {
    // One 6-byte burst rather than six single-byte transfers: the ESP32 SPI FIFO
    // takes the whole frame in a single hardware transaction, which is the
    // difference between comfortably fitting in 26 us and not.
    uint8_t tx[6] = {ADS_CMD_RDATA1, 0, 0, 0, 0, 0};
    uint8_t rx[6] = {0};

    gpioFastClr(_cs);
    _spi.transferBytes(tx, rx, 6);
    gpioFastSet(_cs);

    status = rx[1];
    raw = (int32_t)(((uint32_t)rx[2] << 24) | ((uint32_t)rx[3] << 16) |
                    ((uint32_t)rx[4] << 8)  |  (uint32_t)rx[5]);
}

AdcSample ADS1262::readData(uint32_t timeoutUs) {
    AdcSample result = {0, 0, false};

    if (!waitDrdy(timeoutUs)) {
        result.error = true;
        return result;
    }

    uint8_t tx[6] = {ADS_CMD_RDATA1, 0, 0, 0, 0, 0};
    uint8_t rx[6] = {0};

    _csLow();
    _spi.transferBytes(tx, rx, 6);
    _csHigh();

    result.status = rx[1];
    result.raw = (int32_t)(((uint32_t)rx[2] << 24) | ((uint32_t)rx[3] << 16) |
                           ((uint32_t)rx[4] << 8)  |  (uint32_t)rx[5]);
    return result;
}

void ADS1262::recover() {
    // Called after RESET_AFTER_N_TIMEOUTS consecutive DRDY misses — a genuine hang
    // rather than jitter. configure() leaves the ADC stopped, so conversions must be
    // restarted explicitly, and the part needs settle time before the next read or
    // the reset's own aftermath triggers the next miss (a cascade seen on the Teensy).
    const bool wasStreaming = _streaming;
    endStream();

    _resetCount++;
    hardwareReset();
    delay(10);
    configure();
    startContinuous();
    delay(30);

    if (wasStreaming) beginStream();
}

float ADS1262::countsToVolts(int32_t counts) const {
    return ((float)counts / 2147483648.0f) * (ADS_VREF_V / (float)ADS_PGA_GAIN);
}
