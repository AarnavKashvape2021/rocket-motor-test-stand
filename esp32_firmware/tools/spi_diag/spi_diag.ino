// spi_diag.ino — ADS1262 SPI link error-rate diagnostic. Bench use only.
//
// WHY
//   On the 2026-11-21 bench, 1 boot in 15 halted on the register read-back check
//   (IDACMAG read 0x01, expected 0x00). This sketch measures how often the SPI link
//   corrupts a byte, and whether the read or the write went wrong, at 4, 2 and 1 MHz.
//
// SAFETY
//   Both MOSFET gates are driven LOW first thing and never touched again. LEDs and
//   buzzer are held off. Nothing here can fire.
//
// TESTS (repeated at each SPI clock)
//   1. Register sweep, ADC stopped and ADC converting: read the 9 registers the
//      firmware configures, many times. On a mismatch, re-read: a correct re-read
//      means the READ was corrupted; a wrong value that persists means the register
//      really holds it (the WRITE was corrupted, or the chip state changed).
//   2. Write/read patterns on OFCAL0..2 (offset calibration; restored to 0 after).
//      Registers that hold 0x00 can only show 0->1 errors; this covers both ways.
//   3. Boot cycles: hardware reset -> configure -> START1 -> tare-style MODE2
//      rewrites -> verify, the firmware's own sequence minus the offset calibration and the tare.
//   4. Conversion data with the ADS1262 check byte on: checksum mode (INTERFACE
//      CRC=01), then CRC mode (CRC=10). Counts corrupted sample frames, which the
//      firmware cannot see because it runs with the check byte off. Two formula
//      variants are counted per mode, so a wrong formula shows up as ~100% bad on
//      one variant rather than as a link fault.
//   5. DRDY phase sweep: single register reads started 0..215 us after the DRDY
//      falling edge, with conversion data never read. Shows where in the conversion
//      cycle register-read errors occur.
//   6. STATUS byte in the firmware's own frame (INTERFACE 04h, bench step B3 without
//      an SD card): sticky OR and per-bit counts over DRDY-gated reads.
//
// USE
//   arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware/tools/spi_diag
//   then upload and open the serial monitor at 115200. It runs once (~1-2 min) and
//   prints "[DIAG] done". Re-flash esp32_firmware afterwards.
//
// The pin numbers and register values below MIRROR esp32_firmware/config.h, like the
// other tools/ sketches. If you change a pin there, change it here too.

#include <Arduino.h>
#include <SPI.h>
#include "soc/gpio_reg.h"
#include "soc/soc.h"

// -- Pins (mirror of config.h, PCB rev A) ----------------------------------
constexpr int8_t  PIN_SCK    = 18;
constexpr int8_t  PIN_MISO   = 19;
constexpr int8_t  PIN_MOSI   = 23;
constexpr uint8_t PIN_CS     = 5;
constexpr uint8_t PIN_START  = 22;
constexpr uint8_t PIN_RESET  = 21;
constexpr uint8_t PIN_DRDY   = 4;    // active LOW
constexpr uint8_t PIN_GATE1  = 25;   // MOSFET gate ch1 (J9) — held LOW
constexpr uint8_t PIN_GATE2  = 26;   // MOSFET gate ch2 (J10) — held LOW
constexpr uint8_t PIN_BUZZER = 12;
constexpr uint8_t PIN_LED_R  = 32;
constexpr uint8_t PIN_LED_G  = 33;
constexpr uint8_t PIN_LED_B  = 2;

// -- ADS1262 registers / commands (mirror of config.h) ---------------------
constexpr uint8_t REG_ID        = 0x00;
constexpr uint8_t REG_POWER     = 0x01;
constexpr uint8_t REG_INTERFACE = 0x02;
constexpr uint8_t REG_MODE0     = 0x03;
constexpr uint8_t REG_MODE1     = 0x04;
constexpr uint8_t REG_MODE2     = 0x05;
constexpr uint8_t REG_INPMUX    = 0x06;
constexpr uint8_t REG_OFCAL0    = 0x07;
constexpr uint8_t REG_OFCAL1    = 0x08;
constexpr uint8_t REG_OFCAL2    = 0x09;
constexpr uint8_t REG_IDACMUX   = 0x0D;
constexpr uint8_t REG_IDACMAG   = 0x0E;
constexpr uint8_t REG_REFMUX    = 0x0F;

constexpr uint8_t CMD_START1 = 0x08;
constexpr uint8_t CMD_STOP1  = 0x0A;
constexpr uint8_t CMD_RDATA1 = 0x12;
constexpr uint8_t CMD_RREG   = 0x20;
constexpr uint8_t CMD_WREG   = 0x40;

constexpr uint8_t IF_STATUS_ONLY = 0x04;   // what the firmware runs with
constexpr uint8_t IF_CHECKSUM    = 0x05;   // STATUS + checksum byte
constexpr uint8_t IF_CRC         = 0x06;   // STATUS + CRC-8 byte

constexpr uint8_t GAIN_32  = 0x05;
constexpr uint8_t DR_400   = 0x08;
constexpr uint8_t DR_4800  = 0x0B;
constexpr uint8_t SINC4    = 0x60;

struct RegSetting { uint8_t reg; uint8_t value; const char* name; };

// Same table, same order as kRegs in esp32_firmware/ads1262.cpp.
static const RegSetting kRegs[] = {
    {REG_POWER,     0x01,                        "POWER"},
    {REG_INTERFACE, IF_STATUS_ONLY,              "INTERFACE"},
    {REG_MODE0,     0x00,                        "MODE0"},
    {REG_MODE1,     SINC4,                       "MODE1"},
    {REG_MODE2,     (uint8_t)((GAIN_32 << 4) | DR_4800), "MODE2"},
    {REG_INPMUX,    0x23,                        "INPMUX"},
    {REG_REFMUX,    0x09,                        "REFMUX"},
    {REG_IDACMUX,   0xBB,                        "IDACMUX"},
    {REG_IDACMAG,   0x00,                        "IDACMAG"},
};
static constexpr size_t kRegCount = sizeof(kRegs) / sizeof(kRegs[0]);

// Types used in function signatures must precede the first function definition:
// the .ino preprocessor inserts its generated prototypes there.
struct Faults {
    uint32_t ops     = 0;
    uint32_t readErr = 0;   // wrong value, correct on re-read: the read was corrupted
    uint32_t holdErr = 0;   // wrong value that persists: the register holds it
    uint32_t flip01  = 0;   // bits read as 1 where 0 was expected
    uint32_t flip10  = 0;   // bits read as 0 where 1 was expected
    uint32_t bitHits[8] = {0};
    uint8_t  logged  = 0;
};

struct DataStats {
    uint32_t frames    = 0;
    uint32_t timeouts  = 0;
    uint32_t badA      = 0;   // checksum: sum(D1..D4)+9Bh          | CRC: crc8(D1..D4)
    uint32_t badB      = 0;   // checksum: sum(STATUS,D1..D4)+9Bh   | CRC: crc8(D1..D4)^55h
    uint32_t elapsedMs = 0;
    uint8_t  logged    = 0;
};

struct Round {
    uint32_t  hz;
    Faults    stopped, converting, patterns, boot;
    uint32_t  badBoots = 0;
    DataStats chk, crc;
    uint8_t   statusOr = 0;
    uint32_t  statusFrames = 0;
};

// -- SPI primitives: byte-for-byte the firmware's _readReg/_writeReg ---------
static SPIClass    spi(VSPI);
static SPISettings settings(4000000, MSBFIRST, SPI_MODE1);

static inline void csLow()  { spi.beginTransaction(settings); REG_WRITE(GPIO_OUT_W1TC_REG, 1UL << PIN_CS); }
static inline void csHigh() { REG_WRITE(GPIO_OUT_W1TS_REG, 1UL << PIN_CS); spi.endTransaction(); }

static void sendCmd(uint8_t c) { csLow(); spi.transfer(c); csHigh(); }

static void writeReg(uint8_t reg, uint8_t v) {
    csLow();
    spi.transfer(CMD_WREG | (reg & 0x1F));
    spi.transfer(0x00);
    spi.transfer(v);
    csHigh();
}

static uint8_t readReg(uint8_t reg) {
    csLow();
    spi.transfer(CMD_RREG | (reg & 0x1F));
    spi.transfer(0x00);
    const uint8_t v = spi.transfer(0x00);
    csHigh();
    return v;
}

static void hardwareReset() {
    digitalWrite(PIN_RESET, LOW);
    delayMicroseconds(100);
    digitalWrite(PIN_RESET, HIGH);
    delay(15);   // ADC operational 65536 fCLK (~9 ms) after RESET rises (datasheet 9.4.9)
}

static void configure() { for (const auto& r : kRegs) writeReg(r.reg, r.value); }

static bool waitDrdy(uint32_t timeoutUs) {
    const uint32_t t0 = micros();
    while (REG_READ(GPIO_IN_REG) & (1UL << PIN_DRDY)) {
        if ((uint32_t)(micros() - t0) > timeoutUs) return false;
    }
    return true;
}

// -- Fault bookkeeping -----------------------------------------------------
static void classify(Faults& f, const char* what, uint8_t reg, uint8_t expect, uint8_t got) {
    uint8_t again[3];
    bool recovered = false;
    for (int i = 0; i < 3; i++) {
        again[i] = readReg(reg);
        if (again[i] == expect) recovered = true;
    }
    if (recovered) f.readErr++; else f.holdErr++;

    const uint8_t x = got ^ expect;
    for (int b = 0; b < 8; b++) {
        if (x & (1 << b)) {
            f.bitHits[b]++;
            if (got & (1 << b)) f.flip01++; else f.flip10++;
        }
    }
    if (f.logged < 8) {
        f.logged++;
        Serial.printf("    !! %-9s (0x%02X): got 0x%02X expect 0x%02X; re-read 0x%02X 0x%02X 0x%02X -> %s\n",
                      what, reg, got, expect, again[0], again[1], again[2],
                      recovered ? "READ corrupted" : "REGISTER holds it");
    }
}

static void printFaults(const char* label, const Faults& f, const char* unit) {
    Serial.printf("  %-27s %7lu %s, %lu read-corrupted, %lu held-wrong",
                  label, (unsigned long)f.ops, unit,
                  (unsigned long)f.readErr, (unsigned long)f.holdErr);
    if (f.readErr + f.holdErr) {
        Serial.printf("  [bits 0->1: %lu, 1->0: %lu; by bit 7..0:", (unsigned long)f.flip01,
                      (unsigned long)f.flip10);
        for (int b = 7; b >= 0; b--) Serial.printf(" %lu", (unsigned long)f.bitHits[b]);
        Serial.print("]");
    }
    Serial.println();
}

// -- Test 1: register sweep --------------------------------------------------
static void testRegSweep(Faults& f, uint32_t sweeps) {
    for (uint32_t s = 0; s < sweeps; s++) {
        for (const auto& r : kRegs) {
            const uint8_t got = readReg(r.reg);
            f.ops++;
            if (got != r.value) {
                classify(f, r.name, r.reg, r.value, got);
                writeReg(r.reg, r.value);
            }
        }
        if ((s & 511) == 511) delay(1);
    }
}

// -- Test 2: write/read patterns on OFCAL0..2 --------------------------------
static void testWritePatterns(Faults& f, uint32_t n) {
    static const uint8_t regs[3]   = {REG_OFCAL0, REG_OFCAL1, REG_OFCAL2};
    static const char*   names[3]  = {"OFCAL0", "OFCAL1", "OFCAL2"};
    for (uint32_t i = 0; i < n; i++) {
        uint8_t v;
        switch (i % 5) {
            case 0:  v = 0xFF; break;
            case 1:  v = 0x00; break;
            case 2:  v = 0x55; break;
            case 3:  v = 0xAA; break;
            default: v = (uint8_t)esp_random(); break;
        }
        const uint8_t k = i % 3;
        writeReg(regs[k], v);
        const uint8_t got = readReg(regs[k]);
        f.ops++;
        if (got != v) classify(f, names[k], regs[k], v, got);
        if ((i & 511) == 511) delay(1);
    }
    for (uint8_t k = 0; k < 3; k++) writeReg(regs[k], 0x00);
}

// -- Test 3: boot cycles -----------------------------------------------------
static void testBootCycles(Faults& f, uint32_t cycles, uint32_t& badCycles) {
    for (uint32_t c = 0; c < cycles; c++) {
        hardwareReset();
        configure();
        sendCmd(CMD_START1);
        delay(3);
        // The tare's rate change and restore, done while converting, like bootTare().
        sendCmd(CMD_STOP1);
        writeReg(REG_MODE2, (uint8_t)((GAIN_32 << 4) | DR_400));
        sendCmd(CMD_START1);
        delay(5);
        writeReg(REG_MODE2, (uint8_t)((GAIN_32 << 4) | DR_4800));
        delay(3);

        bool bad = false;
        for (const auto& r : kRegs) {
            const uint8_t got = readReg(r.reg);
            f.ops++;
            if (got != r.value) {
                bad = true;
                classify(f, r.name, r.reg, r.value, got);
                writeReg(r.reg, r.value);
            }
        }
        if (bad) badCycles++;
    }
}

// -- Test 4: conversion data with the check byte -----------------------------
static uint8_t crc8(const uint8_t* d, size_t n) {
    // x^8 + x^2 + x + 1, init 0, no reflection: the long division in datasheet 9.4.7.3.4.
    uint8_t c = 0;
    for (size_t i = 0; i < n; i++) {
        c ^= d[i];
        for (int b = 0; b < 8; b++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
    return c;
}

static void testData(uint8_t iface, uint32_t ms, DataStats& d) {
    sendCmd(CMD_STOP1);
    writeReg(REG_INTERFACE, iface);
    const uint8_t chk = readReg(REG_INTERFACE);
    if (chk != iface) Serial.printf("    !! INTERFACE read 0x%02X after writing 0x%02X\n", chk, iface);
    sendCmd(CMD_START1);
    delay(5);

    const uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < ms) {
        if (!waitDrdy(2000)) { d.timeouts++; continue; }
        uint8_t tx[7] = {CMD_RDATA1, 0, 0, 0, 0, 0, 0};
        uint8_t rx[7] = {0};
        csLow();
        spi.transferBytes(tx, rx, 7);
        csHigh();
        d.frames++;

        const uint8_t* data = rx + 2;
        const uint8_t  got  = rx[6];
        uint8_t a, b;
        if (iface == IF_CHECKSUM) {
            const uint8_t sum4 = (uint8_t)(data[0] + data[1] + data[2] + data[3]);
            a = (uint8_t)(sum4 + 0x9B);
            b = (uint8_t)(sum4 + rx[1] + 0x9B);
        } else {
            a = crc8(data, 4);
            b = (uint8_t)(a ^ 0x55);
        }
        const bool badA = (got != a), badB = (got != b);
        d.badA += badA;
        d.badB += badB;
        if (badA && badB && d.logged < 6) {
            d.logged++;
            Serial.printf("    !! frame %lu: %02X %02X %02X %02X %02X %02X %02X (calc %02X / %02X)\n",
                          (unsigned long)d.frames, rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], a, b);
        }
        // Wait for DRDY to return high so one conversion is never read twice.
        const uint32_t tw = micros();
        while (!(REG_READ(GPIO_IN_REG) & (1UL << PIN_DRDY)) && (uint32_t)(micros() - tw) < 300) {}
    }
    d.elapsedMs = millis() - t0;
    sendCmd(CMD_STOP1);
    writeReg(REG_INTERFACE, IF_STATUS_ONLY);
}

static void printData(const char* label, const DataStats& d, const char* aName, const char* bName) {
    const uint32_t rate = d.elapsedMs ? (uint32_t)((uint64_t)d.frames * 1000 / d.elapsedMs) : 0;
    Serial.printf("  %-27s %7lu frames (%lu/s), %lu DRDY timeouts; bad: %lu %s, %lu %s\n",
                  label, (unsigned long)d.frames, (unsigned long)rate, (unsigned long)d.timeouts,
                  (unsigned long)d.badA, aName, (unsigned long)d.badB, bName);
}

// -- Test 5: where in the conversion cycle do read errors happen? -------------
// With the ADC converting and no conversion data read, DOUT/DRDY "stays low and is
// pulsed high for 16 fCLK cycles" (~2.2 us) before each new conversion (datasheet
// 9.4.6). Single reads of IDACMAG (0x00) are started a fixed delay after the DRDY
// falling edge; if that pulse is what sets bit 0, errors cluster at one delay.
static void testDrdyPhase(uint32_t reps) {
    constexpr uint32_t kMaxDelay = 216;
    static uint16_t errs[kMaxDelay];
    memset(errs, 0, sizeof(errs));
    const uint32_t drdyMask = 1UL << PIN_DRDY;

    sendCmd(CMD_START1);
    delay(5);

    // Conversion period and read duration, for reading the histogram.
    uint32_t tEdge0 = 0, edges = 0, missed = 0;
    for (int i = 0; i < 101; i++) {
        const uint32_t t0 = micros();
        while (!(REG_READ(GPIO_IN_REG) & drdyMask) && (uint32_t)(micros() - t0) < 1000) {}
        while ((REG_READ(GPIO_IN_REG) & drdyMask) && (uint32_t)(micros() - t0) < 2000) {}
        if (i == 0) tEdge0 = micros(); else edges++;
    }
    const float periodUs = (float)(micros() - tEdge0) / (float)edges;
    const uint32_t r0 = micros();
    for (int i = 0; i < 100; i++) readReg(REG_IDACMAG);
    const float readUs = (float)(micros() - r0) / 100.0f;

    uint32_t total = 0, bad = 0;
    for (uint32_t d = 0; d < kMaxDelay; d++) {
        for (uint32_t k = 0; k < reps; k++) {
            const uint32_t t0 = micros();
            bool ok = true;
            while (!(REG_READ(GPIO_IN_REG) & drdyMask)) { if ((uint32_t)(micros() - t0) > 1000) { ok = false; break; } }
            while (ok && (REG_READ(GPIO_IN_REG) & drdyMask)) { if ((uint32_t)(micros() - t0) > 2000) { ok = false; break; } }
            if (!ok) { missed++; continue; }
            if (d) delayMicroseconds(d);
            const uint8_t got = readReg(REG_IDACMAG);
            total++;
            if (got != 0x00) { errs[d]++; bad++; }
        }
    }

    Serial.printf("  %-27s %7lu reads, %lu wrong, %lu edges missed; period %.1f us, one read %.1f us\n",
                  "DRDY phase sweep", (unsigned long)total, (unsigned long)bad,
                  (unsigned long)missed, periodUs, readUs);
    Serial.print("  errors by read-start delay after DRDY fell (us:count):");
    for (uint32_t d = 0; d < kMaxDelay; d++) if (errs[d]) Serial.printf(" %lu:%u", (unsigned long)d, errs[d]);
    Serial.println();
}

// -- Test 6: the STATUS byte in the firmware's own frame (bench step B3) -----
// INTERFACE = 04h, exactly what esp32_firmware runs: [cmd][STATUS][D1..D4]. configure()
// cleared POWER.RESET, so bit 0 should stay 0. Bit 6 (ADC1 new data) should appear.
// REF_ALM (bit 4) and EXTCLK (bit 5) should not. PGA alarms (bits 1-3) are expected
// only while the load-cell inputs are open.
static void testStatusByte(uint32_t ms, uint8_t& orAll, uint32_t& frames) {
    sendCmd(CMD_STOP1);
    writeReg(REG_INTERFACE, IF_STATUS_ONLY);
    sendCmd(CMD_START1);
    delay(5);

    uint32_t bits[8] = {0};
    orAll = 0;
    frames = 0;
    const uint32_t drdyMask = 1UL << PIN_DRDY;
    const uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < ms) {
        if (!waitDrdy(2000)) continue;
        uint8_t tx[6] = {CMD_RDATA1, 0, 0, 0, 0, 0};
        uint8_t rx[6] = {0};
        csLow();
        spi.transferBytes(tx, rx, 6);
        csHigh();
        const uint8_t s = rx[1];
        orAll |= s;
        frames++;
        for (int b = 0; b < 8; b++) if (s & (1 << b)) bits[b]++;
        const uint32_t tw = micros();
        while (!(REG_READ(GPIO_IN_REG) & drdyMask) && (uint32_t)(micros() - tw) < 300) {}
    }

    Serial.printf("  %-27s %7lu frames, sticky 0x%02X%s%s%s%s%s\n", "STATUS byte (INTERFACE 04h)",
                  (unsigned long)frames, orAll,
                  (orAll & 0x40) ? "  ADC1-new" : "  (no ADC1-new bit!)",
                  (orAll & 0x01) ? "  RESET!" : "",
                  (orAll & 0x0E) ? "  PGA_ALM" : "",
                  (orAll & 0x10) ? "  REF_ALM!" : "",
                  (orAll & 0x20) ? "  EXTCLK!" : "");
    Serial.print("  frames with each STATUS bit set, bit 7..0:");
    for (int b = 7; b >= 0; b--) Serial.printf(" %lu", (unsigned long)bits[b]);
    Serial.println();
}

// -- Driver ------------------------------------------------------------------
static Round rounds[3] = {{4000000}, {2000000}, {1000000}};

static void runRound(Round& r) {
    settings = SPISettings(r.hz, MSBFIRST, SPI_MODE1);
    Serial.printf("\n[DIAG] ===== SPI %.1f MHz =====\n", r.hz / 1e6);

    hardwareReset();
    configure();
    const uint8_t id = readReg(REG_ID);
    // Same acceptance as ADS1262::verifyId(): DEV_ID 000, and not 0x00 (a stuck-low line).
    Serial.printf("  ID = 0x%02X (%s)\n", id, (id != 0x00 && (id & 0xE0) == 0) ? "ADS1262" : "UNEXPECTED");

    sendCmd(CMD_STOP1);
    delay(2);
    testRegSweep(r.stopped, 10000);
    printFaults("reg sweep, ADC stopped", r.stopped, "reads");

    sendCmd(CMD_START1);
    delay(5);
    testRegSweep(r.converting, 10000);
    printFaults("reg sweep, ADC converting", r.converting, "reads");

    testWritePatterns(r.patterns, 20000);
    printFaults("OFCAL write/read, conv.", r.patterns, "pairs");

    testBootCycles(r.boot, 200, r.badBoots);
    printFaults("boot cycles (200)", r.boot, "reads");
    Serial.printf("  %-27s %lu of 200 cycles had a mismatch\n", "", (unsigned long)r.badBoots);

    testData(IF_CHECKSUM, 5000, r.chk);
    printData("data, checksum mode", r.chk, "sum+9Bh", "sum(incl STATUS)+9Bh");
    testData(IF_CRC, 5000, r.crc);
    printData("data, CRC mode", r.crc, "CRC-8", "CRC-8^55h");

    testDrdyPhase(30);

    testStatusByte(2000, r.statusOr, r.statusFrames);
}

void setup() {
    // SAFETY FIRST: gates LOW before anything else.
    pinMode(PIN_GATE1, OUTPUT); digitalWrite(PIN_GATE1, LOW);
    pinMode(PIN_GATE2, OUTPUT); digitalWrite(PIN_GATE2, LOW);
    pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW);
    pinMode(PIN_LED_R, OUTPUT);  digitalWrite(PIN_LED_R, LOW);
    pinMode(PIN_LED_G, OUTPUT);  digitalWrite(PIN_LED_G, LOW);
    pinMode(PIN_LED_B, OUTPUT);  digitalWrite(PIN_LED_B, LOW);

    Serial.begin(115200);
    delay(300);
    Serial.println("\n[DIAG] ===== ADS1262 SPI link diagnostic =====");
    Serial.println("[DIAG] gates LOW; buzzer and LEDs off");

    pinMode(PIN_CS, OUTPUT);    digitalWrite(PIN_CS, HIGH);
    pinMode(PIN_START, OUTPUT); digitalWrite(PIN_START, LOW);
    pinMode(PIN_RESET, OUTPUT); digitalWrite(PIN_RESET, HIGH);
    pinMode(PIN_DRDY, INPUT);
    spi.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
    delay(100);

    const uint32_t t0 = millis();
    for (auto& r : rounds) runRound(r);

    Serial.println("\n[DIAG] ===== summary (errors / operations) =====");
    Serial.println("  clock   reg-stopped     reg-converting  OFCAL-write     boot-cycles  data-chk  data-crc");
    for (const auto& r : rounds) {
        Serial.printf("  %.0f MHz   %lu+%lu/%lu   %lu+%lu/%lu   %lu+%lu/%lu   %lu/200   %lu/%lu   %lu/%lu\n",
                      r.hz / 1e6,
                      (unsigned long)r.stopped.readErr, (unsigned long)r.stopped.holdErr, (unsigned long)r.stopped.ops,
                      (unsigned long)r.converting.readErr, (unsigned long)r.converting.holdErr, (unsigned long)r.converting.ops,
                      (unsigned long)r.patterns.readErr, (unsigned long)r.patterns.holdErr, (unsigned long)r.patterns.ops,
                      (unsigned long)r.badBoots,
                      (unsigned long)r.chk.badA, (unsigned long)r.chk.frames,
                      (unsigned long)r.crc.badA, (unsigned long)r.crc.frames);
    }
    Serial.println("  (reg columns: read-corrupted + held-wrong / reads)");
    for (const auto& r : rounds) {
        Serial.printf("  %.0f MHz   STATUS sticky 0x%02X over %lu frames\n", r.hz / 1e6,
                      r.statusOr, (unsigned long)r.statusFrames);
    }
    Serial.printf("[DIAG] done in %lu s. Re-flash esp32_firmware.\n", (unsigned long)((millis() - t0) / 1000));
}

void loop() {
    delay(1000);
}
