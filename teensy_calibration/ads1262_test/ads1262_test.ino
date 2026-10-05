// ads1262_test.ino -- Minimal ADS1262 diagnostic for Teensy 4.1
//
// Channels tested (20 SPS, GAIN_1, no CRC, no STATUS byte):
//   LC   : AIN0(+) / AIN2(-)   -- load cell
//   SG   : AIN6(+) / AIN8(-)   -- strain gauge full bridge
//   THERM: AIN4(+) / AINCOM(-) -- NTC thermistor ratiometric
//
// What it does each cycle (20 samples per channel):
//   1. Switch MUX to channel, wait 200 ms for settling
//   2. Read 20 samples, print raw count + % full-scale for each
//   3. Print channel average
//   Then repeat with next channel.
//
// Setup section:
//   - Hardware reset
//   - Writes all registers (INTERFACE=0x00 -- simplest possible)
//   - Reads every register back to confirm writes stuck
//   - Reports DRDY state at 50 ms and 500 ms after START1
//
// Wiring (must match teensy_firmware/config.h):
//   CS=10  MOSI=11  MISO=12  SCK=13  START=25  RESET=26  DRDY=24

#include <Arduino.h>
#include <SPI.h>

// Pin assignments
static const uint8_t CS_PIN    = 10;
static const uint8_t START_PIN = 25;
static const uint8_t RESET_PIN = 26;
static const uint8_t DRDY_PIN  = 24;
static const uint8_t MOSFET_1  = 22;
static const uint8_t MOSFET_2  = 23;

// ADS1262 register addresses
static const uint8_t REG_ID        = 0x00;
static const uint8_t REG_POWER     = 0x01;
static const uint8_t REG_INTERFACE = 0x02;
static const uint8_t REG_MODE0     = 0x03;
static const uint8_t REG_MODE1     = 0x04;
static const uint8_t REG_MODE2     = 0x05;
static const uint8_t REG_INPMUX    = 0x06;
static const uint8_t REG_OFCAL0    = 0x07;
static const uint8_t REG_REFMUX    = 0x0F;
static const uint8_t REG_IDACMUX   = 0x0D;
static const uint8_t REG_IDACMAG   = 0x0E;

// ADS1262 commands
static const uint8_t CMD_WREG   = 0x40;
static const uint8_t CMD_RREG   = 0x20;
static const uint8_t CMD_START1 = 0x08;
static const uint8_t CMD_STOP1  = 0x0A;
static const uint8_t CMD_RDATA1 = 0x12;

// Channel MUX values: (MUXP << 4) | MUXN
// AINCOM = 0x0A
static const uint8_t MUX_LC    = (0x00 << 4) | 0x02;  // AIN0+ / AIN2-
static const uint8_t MUX_SG    = (0x06 << 4) | 0x08;  // AIN6+ / AIN8-
static const uint8_t MUX_THERM = (0x04 << 4) | 0x0A;  // AIN4+ / AINCOM-

// MODE2 for each channel (all at 20 SPS for this test)
// DR_20SPS = 0x04, so MODE2 bits[7:4] = 0x04
// GAIN_1=0x00, GAIN_32=0x05
static const uint8_t MODE2_LOW_GAIN  = (0x04 << 4) | 0x00;  // 20 SPS GAIN_1  (LC/THERM/SG for test)
// production uses GAIN_32 on LC and SG; we use GAIN_1 here so rail voltage doesn't saturate

// ---- SPI helpers ------------------------------------------------------------

static void spiSel() {
    SPI.beginTransaction(SPISettings(500000, MSBFIRST, SPI_MODE1));
    digitalWrite(CS_PIN, LOW);
    delayMicroseconds(2);
}
static void spiDesel() {
    delayMicroseconds(2);
    digitalWrite(CS_PIN, HIGH);
    SPI.endTransaction();
    delayMicroseconds(10);
}
static void writeReg(uint8_t reg, uint8_t val) {
    spiSel();
    SPI.transfer(CMD_WREG | (reg & 0x1F));
    SPI.transfer(0x00);
    SPI.transfer(val);
    spiDesel();
}
static uint8_t readReg(uint8_t reg) {
    spiSel();
    SPI.transfer(CMD_RREG | (reg & 0x1F));
    SPI.transfer(0x00);
    uint8_t v = SPI.transfer(0x00);
    spiDesel();
    return v;
}
static void sendCmd(uint8_t cmd) {
    spiSel();
    SPI.transfer(cmd);
    spiDesel();
}

// ---- ADS1262 helpers --------------------------------------------------------

static void hardwareReset() {
    digitalWrite(RESET_PIN, LOW);
    delay(10);
    digitalWrite(RESET_PIN, HIGH);
    delay(200);
}

static void setChannel(uint8_t mux) {
    writeReg(REG_INPMUX, mux);
    delay(200);  // let filter settle at 20 SPS (5 cycles = 250 ms)
}

// Read one sample (INTERFACE=0x00: 4 raw data bytes, no STATUS, no CRC).
// Returns INT32_MAX on timeout.
static int32_t readOne() {
    uint32_t t = millis();
    while (digitalRead(DRDY_PIN) == HIGH) {
        if (millis() - t > 200) return INT32_MAX;  // 200 ms timeout (4x 20 SPS period)
    }
    uint8_t buf[4];
    spiSel();
    SPI.transfer(CMD_RDATA1);
    for (int i = 0; i < 4; i++) buf[i] = SPI.transfer(0x00);
    spiDesel();
    // Wait for DRDY to go HIGH again so next poll starts clean
    t = millis();
    while (digitalRead(DRDY_PIN) == LOW && millis() - t < 100) {}
    return (int32_t)(((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
                     ((uint32_t)buf[2] << 8)  |  (uint32_t)buf[3]);
}

static void dumpRegs() {
    Serial.println("  ---- register dump ----");
    struct { uint8_t addr; const char* name; } r[] = {
        {REG_ID,        "ID       "},
        {REG_POWER,     "POWER    "},
        {REG_INTERFACE, "INTERFACE"},
        {REG_MODE0,     "MODE0    "},
        {REG_MODE1,     "MODE1    "},
        {REG_MODE2,     "MODE2    "},
        {REG_INPMUX,    "INPMUX   "},
        {REG_REFMUX,    "REFMUX   "},
        {REG_IDACMUX,   "IDACMUX  "},
        {REG_IDACMAG,   "IDACMAG  "},
    };
    for (auto& x : r) {
        Serial.print("    "); Serial.print(x.name);
        Serial.print(" = 0x"); Serial.println(readReg(x.addr), HEX);
    }
    Serial.println("  -----------------------");
}

// ---- setup ------------------------------------------------------------------

void setup() {
    // Safety first
    pinMode(MOSFET_1, OUTPUT); digitalWrite(MOSFET_1, LOW);
    pinMode(MOSFET_2, OUTPUT); digitalWrite(MOSFET_2, LOW);

    Serial.begin(115200);
    delay(1000);
    Serial.println();
    Serial.println("=========================================================");
    Serial.println("  ADS1262 RAW DIAGNOSTIC  --  Teensy 4.1");
    Serial.println("  INTERFACE=0x00 (no STATUS, no CRC), 20 SPS, GAIN_1");
    Serial.println("  Channels: LC(AIN0/AIN2), SG(AIN6/AIN8), THERM(AIN4/COM)");
    Serial.println("=========================================================");
    Serial.println();

    // SPI + pin init
    pinMode(CS_PIN,    OUTPUT); digitalWrite(CS_PIN,    HIGH);
    pinMode(START_PIN, OUTPUT); digitalWrite(START_PIN, LOW);
    pinMode(RESET_PIN, OUTPUT); digitalWrite(RESET_PIN, HIGH);
    pinMode(DRDY_PIN,  INPUT);
    SPI.begin();
    delay(100);

    // 1. Hardware reset
    Serial.println("[1] Hardware reset...");
    hardwareReset();

    // 2. Read ID
    uint8_t id = readReg(REG_ID);
    Serial.print("[2] ID register = 0x"); Serial.print(id, HEX);
    if      (id == 0xFF) Serial.println("  <-- 0xFF: MISO floating or chip not responding");
    else if (id == 0x00) Serial.println("  <-- 0x00: possible SPI fault or chip in reset");
    else                 Serial.println("  <-- valid chip response");

    // 3. Register state after reset (power-on defaults)
    Serial.println("\n[3] Registers after reset (default state):");
    dumpRegs();

    // 4. Configure
    Serial.println("[4] Writing config registers...");
    //   INTERFACE = 0x00: no STATUS, no CRC -- RDATA1 returns exactly 4 bytes
    //   MODE0     = 0x00: continuous, no chop, no delay
    //   MODE2     = (0x04<<4)|0x00: 20 SPS, GAIN_1
    //   INPMUX    = MUX_LC: start on load cell
    //   REFMUX    = 0x00: internal 2.5V reference
    writeReg(REG_INTERFACE, 0x00);
    writeReg(REG_MODE0,     0x00);
    writeReg(REG_MODE2,     MODE2_LOW_GAIN);
    writeReg(REG_INPMUX,    MUX_LC);
    writeReg(REG_REFMUX,    0x24);   // AVDD/AVSS = 5.23V reference (ratiometric with VEX)
    writeReg(REG_IDACMUX,   0xFF);
    writeReg(REG_IDACMAG,   0x00);

    // 5. Verify every write
    Serial.println("\n[5] Register readback:");
    struct { uint8_t reg; uint8_t exp; const char* name; } chk[] = {
        {REG_INTERFACE, 0x00,          "INTERFACE"},
        {REG_MODE0,     0x00,          "MODE0    "},
        {REG_MODE2,     MODE2_LOW_GAIN,"MODE2    "},
        {REG_INPMUX,    MUX_LC,        "INPMUX   "},
        {REG_REFMUX,    0x24,          "REFMUX   "},
        {REG_IDACMUX,   0xFF,          "IDACMUX  "},
        {REG_IDACMAG,   0x00,          "IDACMAG  "},
    };
    bool allOk = true;
    for (auto& c : chk) {
        uint8_t got = readReg(c.reg);
        bool ok = (got == c.exp);
        if (!ok) allOk = false;
        Serial.print("    "); Serial.print(c.name);
        Serial.print("  wrote=0x"); Serial.print(c.exp, HEX);
        Serial.print("  got=0x");  Serial.print(got, HEX);
        Serial.println(ok ? "  [OK]" : "  *** MISMATCH ***");
    }
    if (!allOk) {
        Serial.println("\n  SPI WRITE FAILURE: registers not sticking.");
        Serial.println("  --> Check MOSI/MISO/CLK/CS wiring and ADS1262 power supply.");
    }

    // 6. START1 and DRDY timing check
    Serial.println("\n[6] START1 sent. Checking DRDY...");
    sendCmd(CMD_START1);
    delay(50);
    Serial.print("    DRDY at  50 ms: ");
    Serial.println(digitalRead(DRDY_PIN) == LOW ? "LOW  (data ready!)" : "HIGH");
    delay(500);
    Serial.print("    DRDY at 550 ms: ");
    bool firstDrdy = (digitalRead(DRDY_PIN) == LOW);
    Serial.println(firstDrdy ? "LOW  (data ready!)" : "HIGH  <-- ADC not converting after 550 ms at 20 SPS -- problem!");

    Serial.println();
    Serial.println("[7] Entering read loop.");
    Serial.println("    20 samples per channel, cycling LC -> SG -> THERM.");
    Serial.println("    Format:  [CH:n] raw=XXXXXXXX  (X.XXX % FS)");
    Serial.println();
}

// ---- loop -------------------------------------------------------------------

struct Channel {
    const char* name;
    uint8_t     mux;
};

static const Channel CHANNELS[] = {
    {"LC   (AIN0+/AIN2-)", MUX_LC   },
    {"SG   (AIN6+/AIN8-)", MUX_SG   },
    {"THERM(AIN4+/COM-) ", MUX_THERM},
};
static const int NUM_CHANNELS = 3;
static const int SAMPLES_PER_CHAN = 20;

void loop() {
    static uint32_t cycleCount = 0;
    cycleCount++;

    for (int ch = 0; ch < NUM_CHANNELS; ch++) {
        Serial.print("\n-- Channel: "); Serial.print(CHANNELS[ch].name);
        Serial.print("  (cycle "); Serial.print(cycleCount); Serial.println(")");

        // Switch MUX
        setChannel(CHANNELS[ch].mux);

        // Verify INPMUX actually changed
        uint8_t gotMux = readReg(REG_INPMUX);
        if (gotMux != CHANNELS[ch].mux) {
            Serial.print("   INPMUX write failed! wrote=0x");
            Serial.print(CHANNELS[ch].mux, HEX);
            Serial.print(" got=0x"); Serial.println(gotMux, HEX);
        }

        // Collect samples
        int64_t  sum    = 0;
        uint32_t ok     = 0;
        uint32_t errors = 0;

        for (int i = 0; i < SAMPLES_PER_CHAN; i++) {
            int32_t raw = readOne();
            if (raw == INT32_MAX) {
                errors++;
                Serial.print("   ["); Serial.print(i);
                Serial.println("] DRDY timeout");
                continue;
            }
            ok++;
            sum += raw;
            float pct = (float)raw / 21474836.48f;  // raw / (2^31/100)
            Serial.print("   ["); Serial.print(i); Serial.print("] raw=");
            Serial.print(raw);
            Serial.print("  ("); Serial.print(pct, 3); Serial.println("% FS)");
        }

        // Summary
        Serial.print("   --> ok="); Serial.print(ok);
        Serial.print("  err="); Serial.print(errors);
        if (ok > 0) {
            int32_t avg = (int32_t)(sum / (int64_t)ok);
            Serial.print("  avg="); Serial.print(avg);
            Serial.print("  ("); Serial.print((float)avg / 21474836.48f, 3); Serial.print("% FS)");
        }
        Serial.println();

        if (errors == SAMPLES_PER_CHAN) {
            Serial.println("   *** ALL SAMPLES ERRORED on this channel ***");
            Serial.print("   DRDY state right now: ");
            Serial.println(digitalRead(DRDY_PIN) == LOW ? "LOW" : "HIGH");
            Serial.println("   INPMUX / INTERFACE registers:");
            Serial.print("     INPMUX=0x");    Serial.println(readReg(REG_INPMUX), HEX);
            Serial.print("     INTERFACE=0x"); Serial.println(readReg(REG_INTERFACE), HEX);
            Serial.print("     MODE2=0x");     Serial.println(readReg(REG_MODE2), HEX);
        }
    }

    // After a full cycle, print a register dump so we can see drift
    Serial.println();
    Serial.print("[cycle "); Serial.print(cycleCount); Serial.println("] end-of-cycle register dump:");
    dumpRegs();
}
