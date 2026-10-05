// teensy_calibration.ino — ARROW standalone calibration for Teensy 4.1
//
// Calibrates:
//   CH_LOADCELL : AIN0(+) / AIN2(−), GAIN_32, 400 SPS
//   CH_STRAIN   : AIN6(+) / AIN8(−), full Wheatstone bridge
//                 (2 longitudinal + 2 hoop gauges, 4-arm active), GAIN_32
//
// This sketch is STANDALONE — do NOT flash it alongside teensy_firmware.ino.
// After calibration, copy the output block into teensy_firmware/config.h.
//
// ── Workflow ────────────────────────────────────────────────────────────────
//   1. Flash this sketch to Teensy 4.1.
//   2. Open USB Serial (any baud rate).
//   3. Follow the menu:
//        Z  — tare both channels (no load present)
//        L  — load-cell two-point cal (apply known mass when prompted)
//        S  — strain-bridge two-point cal (apply known mass to instrumented member)
//        B  — measure LC + strain simultaneously under the same mass
//        P  — print copy-paste-ready constexpr block for config.h
//        R  — reset all measurements and start over
//        M  — show menu
//   4. Copy the constexpr block printed by P into teensy_firmware/config.h.
//   5. Reflash teensy_firmware.ino for normal operation.
//
// ── Strain bridge note ──────────────────────────────────────────────────────
//   Full Wheatstone bridge — 2 longitudinal (axial) + 2 hoop (circumferential)
//   gauges in alternating arms.  Bridge output:
//     Vout/Vex = (GF/2) × (ε_hoop − ε_axial)
//   Calibration path: apply a known gauge pressure to the motor casing (inert
//   gas pressurisation) → two-point cal gives STRAIN_COUNTS_PER_PA empirically.
//   Fallback: T command computes theoretical sensitivity from geometry + material
//   properties (no pressurisation needed, but less accurate).
//   From chamber pressure P, thin-wall cylinder stresses are derived:
//     σ_hoop  = P × r/t      (circumferential / hoop stress)
//     σ_axial = P × r/(2t)   (longitudinal / axial stress)
//
// ── ADS1262 frame format ─────────────────────────────────────────────────────
//   INTERFACE = 0x08 (STATUS byte only — CRC bit has no effect on this chip)
//   RDATA1 response: [STATUS][D3][D2][D1][D0] = 5 bytes

#include <Arduino.h>
#include <SPI.h>

// ── Safety: MOSFET gate pins held LOW unconditionally in setup() ─────────────
static constexpr uint8_t MOSFET_PIN_1 = 23;
static constexpr uint8_t MOSFET_PIN_2 = 22;

// ── Pin assignments (must match config.h) ────────────────────────────────────
static constexpr uint8_t CS_PIN    = 10;
static constexpr uint8_t START_PIN = 25;
static constexpr uint8_t RESET_PIN = 26;
static constexpr uint8_t DRDY_PIN  = 24;

static constexpr uint8_t LED_RED   = 3;
static constexpr uint8_t LED_GREEN = 4;
static constexpr uint8_t LED_BLUE  = 5;

// ── ADS1262 register addresses ───────────────────────────────────────────────
static constexpr uint8_t REG_INTERFACE = 0x02;
static constexpr uint8_t REG_MODE0     = 0x03;
static constexpr uint8_t REG_MODE2     = 0x05;
static constexpr uint8_t REG_INPMUX    = 0x06;
static constexpr uint8_t REG_IDACMUX   = 0x0D;
static constexpr uint8_t REG_IDACMAG   = 0x0E;
static constexpr uint8_t REG_REFMUX    = 0x0F;

// ── ADS1262 commands ─────────────────────────────────────────────────────────
static constexpr uint8_t CMD_WREG    = 0x40;
static constexpr uint8_t CMD_RREG    = 0x20;
static constexpr uint8_t CMD_START1  = 0x08;
static constexpr uint8_t CMD_STOP1   = 0x0A;
static constexpr uint8_t CMD_RDATA1  = 0x12;
static constexpr uint8_t CMD_SFOCAL1 = 0x16;

// ── Channel MUX codes ────────────────────────────────────────────────────────
static constexpr uint8_t MUXP_LC = 0x00;  // AIN0 (+)
static constexpr uint8_t MUXN_LC = 0x02;  // AIN2 (−)
static constexpr uint8_t MUXP_ST = 0x06;  // AIN6 (+)
static constexpr uint8_t MUXN_ST = 0x08;  // AIN8 (−)

// ── Calibration settings ─────────────────────────────────────────────────────
// MODE2: DR_400 (0x08 << 4) | GAIN_32 (0x05) — 400 SPS, x32 PGA (same gain as production)
static constexpr uint8_t  MODE2_CAL     = (0x08 << 4) | 0x05;
static constexpr uint32_t CAL_N         = 2000;   // samples per measurement (~5 s at 400 SPS)
static constexpr uint32_t SETTLE_MS     = 2000;   // settle after channel switch (ms)
static constexpr uint32_t DRDY_TIMEOUT  = 500;    // ms before declaring a sample error
static constexpr float    GRAVITY       = 9.80665f;

// ── Vessel geometry + strain gauge material properties (must match config.h) ─
static constexpr float VESSEL_R  = 0.0315f;   // inner radius (m)
static constexpr float VESSEL_T  = 0.002f;    // wall thickness (m)
static constexpr float GF        = 2.0f;      // gauge factor (foil strain gauges)
static constexpr float NU        = 0.33f;     // Poisson's ratio (6061-T6 Al)
static constexpr float E_PA      = 69e9f;     // Young's modulus (Pa)
static constexpr float ADC_GAIN  = 32.0f;
static constexpr float ADC_VREF  = 5.23f;    // AVDD reference (= VEX, ratiometric)
static constexpr float VEX       = 5.23f;    // excitation voltage for both LC and strain bridge (V)

// ── SPI helpers ───────────────────────────────────────────────────────────────
static void spiSelect() {
    SPI.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE1));
    digitalWrite(CS_PIN, LOW);
}
static void spiDeselect() {
    digitalWrite(CS_PIN, HIGH);
    SPI.endTransaction();
}
static void writeReg(uint8_t reg, uint8_t val) {
    spiSelect();
    SPI.transfer(CMD_WREG | (reg & 0x1F));
    SPI.transfer(0x00);
    SPI.transfer(val);
    spiDeselect();
}
static uint8_t readReg(uint8_t reg) {
    spiSelect();
    SPI.transfer(CMD_RREG | (reg & 0x1F));
    SPI.transfer(0x00);
    uint8_t v = SPI.transfer(0x00);
    spiDeselect();
    return v;
}
static void sendCmd(uint8_t cmd) {
    spiSelect(); SPI.transfer(cmd); spiDeselect();
}

// ── ADS1262 helpers ───────────────────────────────────────────────────────────
static void adsHardwareReset() {
    digitalWrite(RESET_PIN, LOW);
    delayMicroseconds(200);
    digitalWrite(RESET_PIN, HIGH);
    delay(5);
}

static void adsConfigure(uint8_t muxP, uint8_t muxN) {
    writeReg(REG_INTERFACE, 0x08);                 // STATUS byte only (CRC bit ignored by this chip)
    writeReg(REG_MODE0,     0x02);                 // Chop enabled (same as production)
    writeReg(REG_MODE2,     MODE2_CAL);            // 400 SPS, GAIN_32
    writeReg(REG_INPMUX,    (uint8_t)((muxP << 4) | muxN));
    writeReg(REG_REFMUX,    0x24);                 // AVDD/AVSS reference (= VEX = 5.23V, ratiometric)
    writeReg(REG_IDACMUX,   0xFF);
    writeReg(REG_IDACMAG,   0x00);
}

// Switch channel while ADC keeps running (same as production firmware — no STOP1).
// Re-write INTERFACE+MODE2 on every switch in case any previous command reset them.
static void adsSetChannel(uint8_t muxP, uint8_t muxN) {
    writeReg(REG_INTERFACE, 0x08);
    writeReg(REG_MODE2,  MODE2_CAL);
    writeReg(REG_REFMUX, 0x24);
    writeReg(REG_INPMUX, (uint8_t)((muxP << 4) | muxN));
    delay(SETTLE_MS);
}

// ── Single sample read ────────────────────────────────────────────────────────
// INTERFACE=0x08: response is [STATUS][D3][D2][D1][D0] = 5 bytes, no CRC.
// Returns INT32_MAX on DRDY timeout.
static int32_t readSample() {
    uint32_t t = millis();
    while (digitalRead(DRDY_PIN) == HIGH) {
        if (millis() - t > DRDY_TIMEOUT) return INT32_MAX;
    }
    uint8_t buf[5];
    spiSelect();
    SPI.transfer(CMD_RDATA1);
    for (int i = 0; i < 5; i++) buf[i] = SPI.transfer(0x00);
    spiDeselect();
    // buf[0] = STATUS, buf[1..4] = data MSB first
    return (int32_t)(((uint32_t)buf[1] << 24) | ((uint32_t)buf[2] << 16) |
                     ((uint32_t)buf[3] << 8)  |  (uint32_t)buf[4]);
}

// ── Average CAL_N samples, print progress dots ────────────────────────────────
static int32_t collectMean(uint32_t n) {
    int64_t  sum = 0;
    uint32_t ok  = 0, err = 0;
    for (uint32_t i = 0; i < n; i++) {
        int32_t s = readSample();
        if (s == INT32_MAX) { err++; continue; }
        sum += s;
        ok++;
        if ((i % 200) == 0) Serial.print('.');
    }
    Serial.println();
    Serial.print("  ok="); Serial.print(ok);
    Serial.print("  err="); Serial.println(err);
    return (ok > 0) ? (int32_t)(sum / (int64_t)ok) : 0;
}

// ── Calibration state ─────────────────────────────────────────────────────────
// INT32_MIN used as "not yet measured" sentinel.
static int32_t lc_zero     = INT32_MIN;
static int32_t lc_loaded   = INT32_MIN;
static float   lc_mass_kg  = 0.0f;

static int32_t st_zero       = INT32_MIN;
static int32_t st_loaded     = INT32_MIN;
static float   st_pressure_pa = 0.0f;   // calibration pressure in Pa
static bool    st_theoretical = false;  // true = theoretical cal, no physical pressure

// ── Results printer ───────────────────────────────────────────────────────────
static void printResults() {
    Serial.println();
    Serial.println("// ═══════════════════════════════════════════════════════════════════════");
    Serial.println("// ARROW CALIBRATION RESULTS — paste into teensy_firmware/config.h");
    Serial.println("// ═══════════════════════════════════════════════════════════════════════");
    Serial.println("//");
    Serial.println("// These empirical values replace the runtime auto-zero in sampler.cpp.");
    Serial.println("// To activate: set _offset[CH_LOADCELL] = LOADCELL_ZERO_COUNTS and");
    Serial.println("//              _offset[CH_STRAIN]   = STRAIN_ZERO_COUNTS  at boot,");
    Serial.println("// instead of calling _collectZeroSamples().");
    Serial.println("//");

    // ── Load cell ─────────────────────────────────────────────────────────────
    Serial.println("// ── Load cell ──────────────────────────────────────────────────────────");
    if (lc_zero != INT32_MIN) {
        Serial.print("constexpr int32_t LOADCELL_ZERO_COUNTS  = ");
        Serial.print(lc_zero); Serial.println("L;");
    } else {
        Serial.println("// LOADCELL_ZERO_COUNTS  : not measured (run Z)");
    }

    if (lc_zero != INT32_MIN && lc_loaded != INT32_MIN) {
        float delta  = (float)(lc_loaded - lc_zero);
        float forceN = lc_mass_kg * GRAVITY;
        float ctsPN  = delta / forceN;
        Serial.print("constexpr float   LOADCELL_COUNTS_PER_N = ");
        Serial.print(ctsPN, 2); Serial.println("f;");
        Serial.print("// Cal point: zero="); Serial.print(lc_zero);
        Serial.print("  loaded="); Serial.print(lc_loaded);
        Serial.print("  Δ="); Serial.print((int32_t)delta);
        Serial.print("  mass="); Serial.print(lc_mass_kg * 1000.0f, 1);
        Serial.print(" g  F="); Serial.print(forceN, 3); Serial.println(" N");
        // Sanity check: theoretical sensitivity
        float mvv_sp = 2.000f;  // datasheet mV/V sensitivity (LOADCELL_SENSITIVITY_MV)
        float theory = (mvv_sp / 1000.0f) * VEX * ADC_GAIN / ADC_VREF * 2147483648.0f / (300.0f * GRAVITY);
        Serial.print("// Theory at spec sensitivity: "); Serial.print(theory, 1);
        Serial.print(" counts/N  measured: "); Serial.print(ctsPN, 1);
        Serial.print(" counts/N  ratio="); Serial.println(ctsPN / theory, 4);
    } else {
        Serial.println("// LOADCELL_COUNTS_PER_N : not measured (run L or B)");
    }
    Serial.println("//");

    // ── Strain bridge ─────────────────────────────────────────────────────────
    Serial.println("// ── Strain bridge (full Wheatstone, 2 longitudinal + 2 hoop) ──────────");
    if (st_zero != INT32_MIN) {
        Serial.print("constexpr int32_t STRAIN_ZERO_COUNTS   = ");
        Serial.print(st_zero); Serial.println("L;");
    } else {
        Serial.println("// STRAIN_ZERO_COUNTS   : not measured (run Z)");
    }

    float ctsPPA = 0.0f;

    if (st_zero != INT32_MIN && st_loaded != INT32_MIN && !st_theoretical) {
        // ── Empirical: two-point pressure calibration ─────────────────────────
        float delta = (float)(st_loaded - st_zero);
        ctsPPA = delta / st_pressure_pa;
        Serial.print("constexpr float   STRAIN_COUNTS_PER_PA = ");
        Serial.print(ctsPPA, 4); Serial.println("f;  // empirical");
        Serial.print("// Cal point: zero="); Serial.print(st_zero);
        Serial.print("  loaded="); Serial.print(st_loaded);
        Serial.print("  Δ="); Serial.print((int32_t)delta);
        Serial.print("  P="); Serial.print(st_pressure_pa / 1000.0f, 3); Serial.println(" kPa");
        float mvv_per_pa = (delta / 2147483648.0f) * ADC_VREF / ADC_GAIN * 1000.0f /
                           (st_pressure_pa * VEX);
        Serial.print("// Bridge sensitivity: "); Serial.print(mvv_per_pa * 1e6f, 4);
        Serial.println(" µV/V per kPa");

    } else if (st_theoretical) {
        // ── Theoretical: from geometry + material properties ──────────────────
        // Full 4-arm bridge (2 hoop + 2 axial, alternating arms):
        //   Vout/Vex = (GF/2) × (ε_hoop − ε_axial) = (GF/2) × Pr(1+ν)/(2Et)
        //   counts   = Vout × Gain / Vref × 2^31
        //            = Vex/Vref × GF × r(1+ν) × Gain / (4Et) × 2^31 × P
        ctsPPA = VEX / ADC_VREF * GF * VESSEL_R * (1.0f + NU) *
                 ADC_GAIN / (4.0f * E_PA * VESSEL_T) * 2147483648.0f;
        Serial.print("constexpr float   STRAIN_COUNTS_PER_PA = ");
        Serial.print(ctsPPA, 4); Serial.println("f;  // theoretical");
        Serial.print("// Theory: GF="); Serial.print(GF);
        Serial.print("  r="); Serial.print(VESSEL_R * 1000.0f, 1); Serial.print("mm");
        Serial.print("  t="); Serial.print(VESSEL_T * 1000.0f, 1); Serial.print("mm");
        Serial.print("  E="); Serial.print(E_PA / 1e9f, 0); Serial.print("GPa");
        Serial.print("  ν="); Serial.print(NU);
        Serial.print("  Vex="); Serial.print(VEX, 2); Serial.println("V");

    } else {
        Serial.println("// STRAIN_COUNTS_PER_PA : not measured (run S for empirical, T for theoretical)");
    }

    // ── Stress formulas ───────────────────────────────────────────────────────
    if (ctsPPA > 0.0f) {
        float r_over_t  = VESSEL_R / VESSEL_T;          // σ_hoop  = P × r/t
        float r_over_2t = VESSEL_R / (2.0f * VESSEL_T); // σ_axial = P × r/(2t)
        Serial.println("//");
        Serial.println("// ── Thin-wall stress equations (paste into analysis) ─────────────────");
        Serial.print("// Geometry: r="); Serial.print(VESSEL_R * 1000.0f, 1);
        Serial.print("mm  t="); Serial.print(VESSEL_T * 1000.0f, 1); Serial.println("mm");
        Serial.print("//   σ_hoop  (Pa) = P_Pa × "); Serial.print(r_over_t, 3);
        Serial.println("   // = P × r/t");
        Serial.print("//   σ_axial (Pa) = P_Pa × "); Serial.print(r_over_2t, 3);
        Serial.println("   // = P × r/(2t)");
        Serial.println("//   P_Pa = (raw_counts − STRAIN_ZERO_COUNTS) / STRAIN_COUNTS_PER_PA");
        Serial.println("//");
        Serial.println("// Chamber pressure preview:");
        float pressures[] = {0.5e6f, 1.0e6f, 2.0e6f, 3.0e6f, 5.0e6f};
        for (int i = 0; i < 5; i++) {
            float P = pressures[i];
            Serial.print("//   P="); Serial.print(P / 1e6f, 1); Serial.print(" MPa");
            Serial.print("  → σ_hoop="); Serial.print(P * r_over_t / 1e6f, 2); Serial.print(" MPa");
            Serial.print("  σ_axial="); Serial.print(P * r_over_2t / 1e6f, 2); Serial.print(" MPa");
            Serial.print("  Δcounts≈"); Serial.println((int32_t)(P * ctsPPA));
        }
    }

    Serial.println("// ═══════════════════════════════════════════════════════════════════════");
    Serial.println();
}

// ── Serial I/O helpers ────────────────────────────────────────────────────────
static char waitKey() {
    while (Serial.available()) Serial.read();
    while (!Serial.available()) delay(50);
    char c = (char)Serial.read();
    return (c >= 'a' && c <= 'z') ? c - 32 : c;
}

// Read a decimal number terminated by newline. Returns -1 on timeout or bad input.
static float readFloat() {
    while (Serial.available()) Serial.read();
    char    buf[16]; uint8_t idx = 0;
    uint32_t t = millis();
    while (millis() - t < 30000) {
        if (Serial.available()) {
            char c = (char)Serial.read();
            if (c == '\r') continue;
            if (c == '\n' || c == ' ') break;
            if (idx < 15) { buf[idx++] = c; Serial.print(c); }
        }
    }
    Serial.println();
    buf[idx] = '\0';
    return (idx > 0) ? (float)atof(buf) : -1.0f;
}

// ── Menu printer ─────────────────────────────────────────────────────────────
static void printMenu() {
    Serial.println();
    Serial.println("  Z  tare both channels (no load on either sensor)");
    Serial.println("  L  load cell calibration  (enter mass in grams, apply to load cell)");
    Serial.println("  S  strain bridge empirical (enter gauge pressure kPa, pressurise casing)");
    Serial.println("  T  strain bridge theoretical (no load — uses geometry + material props)");
    Serial.println("  P  print results  (copy-paste constexpr block + stress table)");
    Serial.println("  R  reset all measurements");
    Serial.println("  M  show menu");
    Serial.print  ("> ");
}

// ── setup ─────────────────────────────────────────────────────────────────────
void setup() {
    // SAFETY FIRST: MOSFET gates LOW before anything else.
    pinMode(MOSFET_PIN_1, OUTPUT); digitalWrite(MOSFET_PIN_1, LOW);
    pinMode(MOSFET_PIN_2, OUTPUT); digitalWrite(MOSFET_PIN_2, LOW);

    // LEDs: blue on during init to show we're alive
    pinMode(LED_RED,   OUTPUT); digitalWrite(LED_RED,   LOW);
    pinMode(LED_GREEN, OUTPUT); digitalWrite(LED_GREEN, LOW);
    pinMode(LED_BLUE,  OUTPUT); digitalWrite(LED_BLUE,  HIGH);

    Serial.begin(115200);
    delay(500);
    Serial.println();
    Serial.println("=====================================================");
    Serial.println("  ARROW Calibration Tool — Teensy 4.1");
    Serial.println("  400 SPS / GAIN_32 / STATUS+CRC");
    Serial.println("=====================================================");

    // Init SPI + ADS1262
    pinMode(CS_PIN,    OUTPUT); digitalWrite(CS_PIN,    HIGH);
    pinMode(START_PIN, OUTPUT); digitalWrite(START_PIN, LOW);
    pinMode(RESET_PIN, OUTPUT); digitalWrite(RESET_PIN, HIGH);
    pinMode(DRDY_PIN,  INPUT);
    SPI.begin();
    delay(100);

    adsHardwareReset();
    delay(100);
    adsConfigure(MUXP_LC, MUXN_LC);  // start on load cell channel

    // ADS1262 requires the ADC to be actively converting before SFOCAL1 is issued.
    // Sequence: START1 → one conversion cycle → SFOCAL1 → wait → START1 again.
    sendCmd(CMD_START1);
    delay(50);              // allow ≥1 conversion at 400 SPS (2.5 ms per cycle)
    sendCmd(CMD_SFOCAL1);   // self-offset calibration while ADC is running
    delay(500);             // SFOCAL1 needs ~4 cycles; 500 ms is conservative
    sendCmd(CMD_START1);    // restart: SFOCAL1 stops the ADC after completion
    delay(100);

    uint8_t id = readReg(0x00);
    Serial.print("ADS1262 ID: 0x"); Serial.print(id, HEX);
    Serial.println(((id & 0xE0) == 0x00) ? "  [OK]" : "  [WARN — check SPI]");

    Serial.print("CAL_N="); Serial.print(CAL_N);
    Serial.print("  (~"); Serial.print((CAL_N + 399) / 400); Serial.println(" s per measurement)");

    // Blue off, green on = ready
    digitalWrite(LED_BLUE,  LOW);
    digitalWrite(LED_GREEN, HIGH);

    printMenu();
}

// ── loop ──────────────────────────────────────────────────────────────────────
void loop() {
    char cmd = waitKey();
    Serial.println(cmd);

    switch (cmd) {

        // ── Z: Tare both channels ────────────────────────────────────────────
        case 'Z': {
            Serial.println("Remove ALL load from both load cell and strain structure, then press any key...");
            waitKey();

            Serial.print("Zeroing load cell  [LC]");
            adsSetChannel(MUXP_LC, MUXN_LC);
            lc_zero = collectMean(CAL_N);
            Serial.print("  LC zero = "); Serial.println(lc_zero);

            Serial.print("Zeroing strain bridge [ST]");
            adsSetChannel(MUXP_ST, MUXN_ST);
            st_zero = collectMean(CAL_N);
            Serial.print("  ST zero = "); Serial.println(st_zero);

            adsSetChannel(MUXP_LC, MUXN_LC);  // park on LC
            Serial.println("Tare complete.");
            break;
        }

        // ── L: Load cell two-point cal ────────────────────────────────────────
        case 'L': {
            if (lc_zero == INT32_MIN) {
                Serial.println("Run Z (tare) first."); break;
            }
            Serial.println("Enter calibration mass in grams, press Enter:");
            Serial.print("mass_g > ");
            float g = readFloat();
            if (g <= 0.0f) { Serial.println("Invalid mass."); break; }
            lc_mass_kg = g / 1000.0f;
            Serial.print("Mass = "); Serial.print(g, 1); Serial.print(" g  =  ");
            Serial.print(lc_mass_kg, 4); Serial.print(" kg  =  ");
            Serial.print(lc_mass_kg * GRAVITY, 3); Serial.println(" N");

            Serial.println("Apply mass to load cell, then press any key...");
            waitKey();
            Serial.print("Measuring LC under load");
            adsSetChannel(MUXP_LC, MUXN_LC);
            lc_loaded = collectMean(CAL_N);
            Serial.print("  LC loaded = "); Serial.print(lc_loaded);
            Serial.print("  Δ = "); Serial.println(lc_loaded - lc_zero);
            break;
        }

        // ── S: Strain bridge — empirical pressure calibration ─────────────────
        case 'S': {
            if (st_zero == INT32_MIN) {
                Serial.println("Run Z (tare) first."); break;
            }
            Serial.println("Empirical strain cal: pressurize motor casing with inert gas.");
            Serial.println("Enter known GAUGE pressure in kPa, press Enter:");
            Serial.println("(e.g. 100 = 1 bar = 100 kPa)");
            Serial.print("pressure_kPa > ");
            float kpa = readFloat();
            if (kpa <= 0.0f) { Serial.println("Invalid pressure."); break; }
            st_pressure_pa  = kpa * 1000.0f;
            st_theoretical  = false;
            Serial.print("Calibration pressure: "); Serial.print(kpa, 2);
            Serial.print(" kPa  =  "); Serial.print(st_pressure_pa / 1e6f, 4); Serial.println(" MPa");

            Serial.println("Apply that pressure to the casing now, then press any key...");
            waitKey();
            Serial.print("Measuring strain bridge under pressure");
            adsSetChannel(MUXP_ST, MUXN_ST);
            st_loaded = collectMean(CAL_N);
            Serial.print("  ST loaded = "); Serial.print(st_loaded);
            Serial.print("  Δ = "); Serial.println(st_loaded - st_zero);
            adsSetChannel(MUXP_LC, MUXN_LC);
            break;
        }

        // ── T: Strain bridge — theoretical calibration (no pressurisation needed)
        case 'T': {
            if (st_zero == INT32_MIN) {
                Serial.println("Run Z (tare) first."); break;
            }
            st_theoretical = true;
            st_loaded      = st_zero + 1;  // dummy — not used when st_theoretical=true
            st_pressure_pa = 0.0f;
            Serial.println("Theoretical sensitivity computed from:");
            Serial.print("  GF="); Serial.print(GF);
            Serial.print("  r="); Serial.print(VESSEL_R * 1000.0f, 1); Serial.print(" mm");
            Serial.print("  t="); Serial.print(VESSEL_T * 1000.0f, 1); Serial.print(" mm");
            Serial.print("  E="); Serial.print(E_PA / 1e9f, 0); Serial.print(" GPa");
            Serial.print("  v="); Serial.print(NU);
            Serial.print("  Vex="); Serial.print(VEX, 2); Serial.println(" V");
            Serial.println("(Edit VEX at top of sketch if your supply differs from 5.23 V)");
            Serial.println("Run P to see results.");
            break;
        }

        case 'P': printResults();                             break;

        case 'R': {
            lc_zero = lc_loaded = INT32_MIN; lc_mass_kg    = 0.0f;
            st_zero = st_loaded = INT32_MIN; st_pressure_pa = 0.0f; st_theoretical = false;
            Serial.println("All measurements cleared.");
            break;
        }

        case 'M': break;  // reprints menu below

        default:
            Serial.print("Unknown: '"); Serial.print(cmd); Serial.println("'");
    }

    printMenu();
}
