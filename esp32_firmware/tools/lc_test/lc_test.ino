// lc_test.ino — Standalone load-cell bring-up test for the ESP32 + ADS1262.
//
// PURPOSE
//   Just reads the load cell at PGA gain 32 and streams force to the Arduino
//   Serial Plotter at 10 Hz. No SD, no dual-core, no state machine — this is only
//   for checking that the cell is alive and deflects sensibly when you push on it.
//
//   The ADS1262 free-runs at 1200 SPS here; each 10 Hz point is the mean of the
//   ~120 conversions in that 100 ms window, so the trace is smooth enough to watch
//   by hand while still using the real gain-32 signal chain.
//
// USE
//   1. Tools > Board  : "DOIT ESP32 DEVKIT V1"
//   2. Flash this sketch (it is the only .ino in this folder).
//   3. Tools > Serial Plotter, set baud to 115200.
//   4. Leave the cell unloaded for the boot tare (~1 s), then press on it.
//
//   The plotter shows one series, force_N. With DO_TARE the trace sits at 0 with no
//   load; press and it should move cleanly in one direction and return to ~0.
//
// The pin numbers and ADS register values below MIRROR esp32_firmware/config.h. This
// sketch is deliberately self-contained (like tools/throughput_test) so it compiles
// on its own; if you change a pin in config.h, change it here too.

#include <Arduino.h>
#include <SPI.h>

// -- Pins (mirror of config.h, PCB rev A) ----------------------------------
constexpr int8_t  PIN_SCK   = 18;
constexpr int8_t  PIN_MISO  = 19;
constexpr int8_t  PIN_MOSI  = 23;
constexpr uint8_t PIN_CS    = 5;
constexpr uint8_t PIN_START = 22;
constexpr uint8_t PIN_RESET = 21;
constexpr uint8_t PIN_DRDY  = 4;    // active LOW
// MOSFET gates (mirror of config.h MOSFET_GATE_PIN / _2). Never fired here; driven LOW
// in setup() so the ignition outputs never float while this sketch runs.
constexpr uint8_t PIN_GATE1 = 25;
constexpr uint8_t PIN_GATE2 = 26;

// -- ADS1262 registers / commands (mirror of config.h) ---------------------
constexpr uint8_t REG_INTERFACE = 0x02;
constexpr uint8_t REG_MODE0     = 0x03;
constexpr uint8_t REG_MODE1     = 0x04;
constexpr uint8_t REG_MODE2     = 0x05;
constexpr uint8_t REG_INPMUX    = 0x06;
constexpr uint8_t REG_IDACMUX   = 0x0D;
constexpr uint8_t REG_IDACMAG   = 0x0E;
constexpr uint8_t REG_REFMUX    = 0x0F;

constexpr uint8_t CMD_RESET  = 0x06;
constexpr uint8_t CMD_START1 = 0x08;
constexpr uint8_t CMD_RDATA1 = 0x12;
constexpr uint8_t CMD_WREG   = 0x40;   // | (reg & 0x1F)

constexpr uint8_t GAIN_32 = 0x05;      // MODE2 bits[6:4]
constexpr uint8_t DR_1200 = 0x09;      // MODE2 bits[3:0]

// STATUS byte alarm bits (first byte of every RDATA1 frame).
constexpr uint8_t STATUS_REF_ALM      = 0x10;
constexpr uint8_t STATUS_PGA_ALM_MASK = 0x0E;  // PGAL | PGAH | PGAD

// -- Signal chain constants (mirror of config.h) ---------------------------
constexpr float ADS_VREF_V            = 5.00f;   // +5VA on AIN0/AIN1 = excitation (ratiometric)
constexpr int   ADS_PGA_GAIN          = 32;
constexpr float LOADCELL_CAPACITY_KG  = 300.0f;
constexpr float LOADCELL_SENS_MV_PER_V = 2.000f; // mV/V at rated capacity

// Theoretical newtons-per-count (same derivation as decode_burst.py):
//   cell full-scale force / counts produced at the cell's full-scale output voltage.
// This is ONLY correct if the physical cell really is LOADCELL_CAPACITY_KG at
// LOADCELL_SENS_MV_PER_V. It scales linearly with capacity: a 300 kg assumption on a
// small bench cell overreads force by (300 / real_capacity_kg). Use it only as a
// starting guess — override with CAL_N_PER_COUNT below once you have a real 2-point cal.
constexpr float CELL_FS_N      = LOADCELL_CAPACITY_KG * 9.80665f;
constexpr float CELL_FS_V      = LOADCELL_SENS_MV_PER_V * ADS_VREF_V / 1000.0f;
constexpr float ADC_FS_V       = ADS_VREF_V / (float)ADS_PGA_GAIN;
constexpr float COUNTS_AT_FS   = 2147483648.0f * (CELL_FS_V / ADC_FS_V);
constexpr float N_PER_COUNT    = CELL_FS_N / COUNTS_AT_FS;

// -- Calibration ------------------------------------------------------------
// TWO-POINT CALIBRATION (do this once for your actual cell):
//   1. Set CAL_MODE = 1, flash, open Serial MONITOR (not plotter) at 115200.
//   2. Leave the cell unloaded — the tare handles zero automatically.
//   3. Put a KNOWN mass on it (e.g. a 1.000 kg weight) and read the steady
//      "counts:" value (this is already tared, so it's delta from zero).
//   4. CAL_N_PER_COUNT = known_mass_kg * 9.80665 / counts
//      e.g. 1.000 kg -> 458,000 counts  =>  9.80665 / 458000 = 2.141e-5
//   5. Put that number below, set CAL_MODE = 0, reflash. force_N is now real.
#define CAL_MODE 0
constexpr float CAL_N_PER_COUNT = N_PER_COUNT;   // <-- replace with your calibrated value

// -- Test parameters --------------------------------------------------------
constexpr uint32_t SPI_HZ         = 4000000;      // matches ADS_SPI_BAUDRATE
constexpr uint32_t OUTPUT_HZ      = 10;
constexpr uint32_t WINDOW_MS      = 1000 / OUTPUT_HZ;
constexpr uint32_t DRDY_TIMEOUT_US = 50000;       // generous — 1200 SPS = 833 us period
constexpr bool     DO_TARE        = true;
constexpr uint32_t TARE_SAMPLES   = 1200;         // ~1 s of averaging at 1200 SPS

SPIClass ads(VSPI);
SPISettings adsSettings(SPI_HZ, MSBFIRST, SPI_MODE1);
double tareCounts = 0.0;

// ---------------------------------------------------------------------------
static inline void csLow()  { digitalWrite(PIN_CS, LOW); }
static inline void csHigh() { digitalWrite(PIN_CS, HIGH); }

void sendCmd(uint8_t cmd) {
    ads.beginTransaction(adsSettings);
    csLow(); ads.transfer(cmd); csHigh();
    ads.endTransaction();
}

void writeReg(uint8_t reg, uint8_t val) {
    ads.beginTransaction(adsSettings);
    csLow();
    ads.transfer(CMD_WREG | (reg & 0x1F));
    ads.transfer(0x00);
    ads.transfer(val);
    csHigh();
    ads.endTransaction();
}

void configureADC() {
    writeReg(REG_INTERFACE, 0x04);                       // STATUS byte on, no checksum (Table 9-37;
                                                         // 0x08 = TIMEOUT, status OFF -> data shifted)
    writeReg(REG_MODE0, 0x00);                           // no chop, no delay
    writeReg(REG_MODE1, 0x00);                           // sinc1 filter
    writeReg(REG_MODE2, (uint8_t)((GAIN_32 << 4) | DR_1200));
    writeReg(REG_INPMUX, 0x32);                          // AIN3(+) / AIN2(-): load cell J2, inverted
                                                         // so thrust reads positive; keep in step
                                                         // with LOADCELL_INVERTED in config.h
    writeReg(REG_REFMUX, 0x09);                          // external ref AIN0/AIN1 (+5VA/GND)
    writeReg(REG_IDACMUX, 0xBB);                         // IDACs to "no connection" (0xFF is reserved)
    writeReg(REG_IDACMAG, 0x00);
}

// Poll DRDY (active LOW). Returns false on timeout.
bool waitDrdy(uint32_t timeoutUs) {
    const uint32_t start = micros();
    while (digitalRead(PIN_DRDY) != LOW) {
        if ((uint32_t)(micros() - start) > timeoutUs) return false;
    }
    return true;
}

// Read one conversion. Returns false on DRDY timeout. status is the STATUS byte.
bool readSample(int32_t& raw, uint8_t& status) {
    if (!waitDrdy(DRDY_TIMEOUT_US)) return false;
    uint8_t tx[6] = {CMD_RDATA1, 0, 0, 0, 0, 0};
    uint8_t rx[6] = {0};
    ads.beginTransaction(adsSettings);
    csLow();
    ads.transferBytes(tx, rx, 6);
    csHigh();
    ads.endTransaction();
    status = rx[1];
    raw = (int32_t)(((uint32_t)rx[2] << 24) | ((uint32_t)rx[3] << 16) |
                    ((uint32_t)rx[4] << 8)  |  (uint32_t)rx[5]);
    return true;
}

void setup() {
    // SAFETY: gates LOW before anything else.
    pinMode(PIN_GATE1, OUTPUT); digitalWrite(PIN_GATE1, LOW);
    pinMode(PIN_GATE2, OUTPUT); digitalWrite(PIN_GATE2, LOW);

    Serial.begin(115200);
    delay(200);

    pinMode(PIN_CS,    OUTPUT); digitalWrite(PIN_CS,    HIGH);
    pinMode(PIN_START, OUTPUT); digitalWrite(PIN_START, LOW);
    pinMode(PIN_RESET, OUTPUT); digitalWrite(PIN_RESET, HIGH);
    pinMode(PIN_DRDY,  INPUT);

    ads.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);   // CS driven by hand

    delay(100);
    digitalWrite(PIN_RESET, LOW);  delayMicroseconds(100);
    digitalWrite(PIN_RESET, HIGH); delay(10);

    configureADC();
    sendCmd(CMD_START1);
    delay(50);

    Serial.println("# lc_test — ADS1262 load cell, gain 32, 1200 SPS -> 10 Hz");
    Serial.print("# N_per_count = "); Serial.println(N_PER_COUNT, 10);

    if (DO_TARE) {
        double sum = 0.0;
        uint32_t n = 0, misses = 0;
        for (uint32_t i = 0; i < TARE_SAMPLES; i++) {
            int32_t raw; uint8_t st;
            if (readSample(raw, st)) { sum += raw; n++; }
            else misses++;
        }
        tareCounts = (n > 0) ? sum / (double)n : 0.0;
        Serial.print("# tare offset = "); Serial.print(tareCounts, 1);
        Serial.print(" counts ("); Serial.print((float)(tareCounts * N_PER_COUNT), 2);
        Serial.print(" N), samples="); Serial.print(n);
        Serial.print(", drdy_misses="); Serial.println(misses);
    }
    Serial.println("# unloaded trace should sit near 0; press the cell to deflect.");
}

void loop() {
    double sum = 0.0;
    uint32_t n = 0, refCount = 0, pgaCount = 0;
    uint8_t statusOr = 0;

    const uint32_t windowStart = millis();
    while ((uint32_t)(millis() - windowStart) < WINDOW_MS) {
        int32_t raw; uint8_t st;
        if (readSample(raw, st)) {
            sum += raw;
            n++;
            statusOr |= st;
            if (st & STATUS_REF_ALM)      refCount++;
            if (st & STATUS_PGA_ALM_MASK) pgaCount++;
        }
    }

    const float avgCounts = (n > 0) ? (float)(sum / (double)n) : (float)tareCounts;
    const float tared     = avgCounts - (float)tareCounts;
    const float force_N   = tared * CAL_N_PER_COUNT;

#if CAL_MODE
    // Serial MONITOR: calibration + alarm diagnosis. Put a KNOWN mass on the cell and
    // read 'counts'; then CAL_N_PER_COUNT = mass_kg * 9.80665 / counts. statusOr is the
    // OR of every STATUS byte this window; ref/pga show how many of the ~120 samples
    // raised the reference alarm / a PGA alarm — that tells us WHICH alarm is firing.
    Serial.print("counts:");     Serial.print(tared, 0);
    Serial.print("  status=0x"); if (statusOr < 16) Serial.print('0'); Serial.print(statusOr, HEX);
    Serial.print("  ref=");      Serial.print(refCount); Serial.print('/'); Serial.print(n);
    Serial.print("  pga=");      Serial.print(pgaCount); Serial.print('/'); Serial.print(n);
    Serial.print("  force_N=");  Serial.println(force_N, 2);
#else
    // Serial Plotter: force_N plus a 0/1 alarm flag so a clipped/ref-alarm reading is
    // visible on the same trace without spamming text.
    const bool alarm = (refCount || pgaCount || n == 0);
    Serial.print("force_N:"); Serial.print(force_N, 2);
    Serial.print("\talarm:"); Serial.println(alarm ? 1 : 0);
#endif
}
