// throughput_test.ino — ADS1262 -> SD sustained-rate bring-up test for the ARROW
// ESP32 stand. Standalone: no ignition, no state machine, no LEDs. Flash it, watch
// the serial output, confirm the acquisition chain holds 38400 SPS before trusting
// the real firmware with a motor.
//
// Sketch folder is under esp32_firmware/tools/ so the Arduino build of
// esp32_firmware itself never picks it up (only the sketch root and src/ are compiled).
//
// ==============================================================================
// WHAT THE EARLIER VERSION OF THIS TEST GOT WRONG
// ==============================================================================
// A previous run reported 29,442 SPS captured against an expected 38,400 — roughly
// 34 us per sample against a 26 us budget. Four causes, in descending order of cost:
//
// 1. attachInterrupt() was called from setup(). The ESP32 binds a GPIO interrupt to
//    the core that installs the ISR service, and Arduino's setup() runs on core 1 —
//    so every DRDY edge interrupted the SD-writing core and then needed a cross-core
//    wake to reach the task pinned to core 0. In ISR mode below, attachInterrupt() is
//    called from inside adcTask so the interrupt lands on the right core.
// 2. Five separate SPI.transfer() calls. At 8 MHz a byte is 1 us but each call pays
//    fixed register-setup overhead. One transferBytes() is a single hardware
//    transaction and saves roughly 8 us per sample.
// 3. digitalWrite/digitalRead in the hot path — replaced with direct GPIO bank writes.
// 4. MODE1 was never written, leaving the FIR filter (POR default 0x80) paired with
//    DR=38400. FIR is only defined for 2.5/5/10/20 SPS; that combination is undefined
//    behaviour and has bitten this codebase before.
//
// ==============================================================================
// TWO MODES — this is the point of the test
// ==============================================================================
// USE_ISR_MODE 1 : DRDY falling-edge interrupt -> task notification. ~38400 context
//                  switches a second, and vulnerable to duplicate reads if the DRDY
//                  line rings, because an edge is an event that can be counted twice.
// USE_ISR_MODE 0 : the ADC task busy-polls the DRDY *level* on a dedicated core.
//                  Immune to ringing by construction — extra edges are not events,
//                  and after a read DRDY is high so the loop simply waits. This is
//                  what esp32_firmware itself does.
//
// Run both. The difference in achieved SPS is the measurement.
//
// ==============================================================================
// A CORRECTION, LOGGED HERE SO IT DOESN'T GET RE-DISCOVERED THE HARD WAY
// ==============================================================================
// An earlier version of this test used STATUS byte bit 6 (the "ADC1 data new since
// last read" flag) to detect duplicate/stale reads, on the theory that a ringing
// DRDY line in ISR mode could fire the read path twice for one conversion. On a real
// board this reported ~99% of reads as "not new" even while the achieved rate sat at
// 100.6% of the 38400 SPS nominal with zero drops and zero timeouts — which is not
// possible if that many reads were genuinely stale. The two facts contradict each
// other, so the flag, not the hardware, was wrong.
//
// The datasheet (SBAS661C 9.4.6, "Conversion Data Software Polling") explains why:
// this bit is documented as an ALTERNATIVE to DRDY for callers who read back-to-back
// with no gating at all, so they can tell whether they outran the ADC. It says
// nothing about its value when reads ARE DRDY-gated, which is what both modes here
// do. Empirically it reads 0 on nearly every DRDY-gated read regardless of whether
// the data is actually fresh, which makes it useless for this firmware's access
// pattern. It has been removed from the pass/fail logic below. See the matching note
// on STATUS_ADC1 in esp32_firmware/config.h.
//
// !! 2026-10: that "reads 0" observation is VOID. INTERFACE was written 0x08, which
// disables the status byte, so rx[1] was the data MSB, not STATUS (and the sticky
// REF/PGA alarms below were data bits too). Now 0x04; re-measure before trusting it.
//
// Ringing-induced duplicates in ISR mode are now inferred instead from two things
// that ARE valid regardless of read method: spuriousWakes (task woke but DRDY had
// already gone back high — a directly-observed pin condition) and possibleDupValue
// (two consecutive raw conversions came back byte-identical, which real analog noise
// makes unlikely unless the input is railed — check the PGA/REF alarm bits before
// trusting this one, since a floating or disconnected input railing is a far more
// common cause of repeated values than a ringing line).

#include <SPI.h>
#include <SD.h>
#include <FS.h>
#include "esp_task_wdt.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

// ===========================================================================
// CONFIGURATION
// ===========================================================================
#define USE_ISR_MODE   0     // 0 = level poll (matches the firmware), 1 = edge ISR
#define RECORD_SECONDS 5

// Input selection. The load cell pair is the real signal path and the one worth
// qualifying. The internal temperature sensor needs no external wiring, which makes
// it a convenient smoke test — but see the gain note below.
#define INPMUX_LOADCELL 0x23   // AIN2(+) / AIN3(-): load cell J2 on PCB rev A
#define INPMUX_TEMPSENS 0xBB   // internal temperature sensor

#define INPMUX_SEL  INPMUX_LOADCELL
#define REFMUX_SEL  0x09       // external ref AIN0/AIN1 = +5VA/GND, ratiometric. Use 0x00
                               // (internal 2.5 V ref) if you switch INPMUX_SEL to the
                               // temperature sensor.
#define GAIN_CODE   0x05       // 0x05 = gain 32, 0x00 = gain 1
#define DR_CODE     0x0F       // 38400 SPS — ADS1262 maximum
#define EXPECTED_SPS 38400.0f

// !! If you select INPMUX_TEMPSENS, also set GAIN_CODE to 0x00. The sensor puts out
// ~122 mV, and at gain 32 against a 2.5 V reference full scale is only +/-78 mV — every
// sample rails at 0x7FFFFFFF. Railed output is a constant, which makes a duplicate read
// byte-identical to a real one and destroys the only visual evidence of a ringing DRDY
// line. At gain 1 the LSB noise makes genuine samples differ.

// ADS1262 pins (VSPI) — mirror of config.h, PCB rev A
static const int SCK_PIN   = 18;
static const int MISO_PIN  = 19;
static const int MOSI_PIN  = 23;
static const int CS_PIN    = 5;
static const int START_PIN = 22;
static const int RST_PIN   = 21;
static const int DRDY_PIN  = 4;
static const uint32_t ADS_SPI_HZ = 8000000;   // datasheet maximum

// MOSFET gates (mirror of config.h MOSFET_GATE_PIN / MOSFET_GATE_PIN_2). This sketch
// never fires; it drives both gates LOW so the ignition outputs never float.
static const int GATE1_PIN = 25;
static const int GATE2_PIN = 26;

// SD card pins (HSPI) — mirror of config.h, PCB rev A
static const int SD_SCK  = 14;
static const int SD_MISO = 27;
static const int SD_MOSI = 13;
static const int SD_CS   = 15;
static const uint32_t SD_SPI_HZ = 8000000;
SPIClass spiSD(HSPI);

// The fast GPIO helpers below use the low bank registers, which cover GPIO0..31 only.
static_assert(CS_PIN   < 32, "CS_PIN must be GPIO0..31");
static_assert(DRDY_PIN < 32, "DRDY_PIN must be GPIO0..31");

#define NUM_BUFFERS    16
#define BUFFER_SAMPLES 1024
#define BUFFER_BYTES   (BUFFER_SAMPLES * 4)

struct DataBuffer { uint8_t bytes[BUFFER_BYTES]; };

static DataBuffer    buffers[NUM_BUFFERS];
static QueueHandle_t emptyQueue;
static QueueHandle_t fullQueue;
static TaskHandle_t  adcTaskHandle;

static volatile bool     isRecording = false;
static volatile uint32_t totalSamplesCaptured = 0;
static volatile uint32_t partialSamples  = 0;  // left in the unshipped buffer at stop
static volatile uint32_t droppedSamples  = 0;  // no empty buffer was available
static volatile uint32_t staleFlagCount  = 0;  // STATUS ADC1 bit was 0 — see the header
                                                // note; NOT reliable evidence of a
                                                // duplicate under DRDY gating, kept only
                                                // as a raw curiosity, never for pass/fail.
static volatile uint32_t possibleDupValue = 0; // consecutive raw samples were byte-
                                                // identical — weak duplicate evidence,
                                                // cross-check against the alarm bits
static volatile uint32_t spuriousWakes   = 0;  // woke with DRDY high (ISR mode only)
static volatile uint32_t drdyTimeouts    = 0;
static volatile uint8_t  statusOr        = 0;  // sticky OR of every STATUS byte
static volatile uint32_t maxWriteUs      = 0;

// ---------------------------------------------------------------------------
// Direct GPIO bank access — digitalWrite/digitalRead are ~1 us each here, which is
// 4% of a 26 us sample period spent on pin bit-twiddling.
// ---------------------------------------------------------------------------
static inline void csLow()   { REG_WRITE(GPIO_OUT_W1TC_REG, 1UL << CS_PIN); }
static inline void csHigh()  { REG_WRITE(GPIO_OUT_W1TS_REG, 1UL << CS_PIN); }
static inline bool drdyLow() { return (REG_READ(GPIO_IN_REG) & (1UL << DRDY_PIN)) == 0; }

#if USE_ISR_MODE
void IRAM_ATTR drdy_isr() {
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(adcTaskHandle, &woken);
    if (woken) portYIELD_FROM_ISR();
}
#endif

// ---------------------------------------------------------------------------
// ADS1262 register helpers. Both assume the SPI transaction is already held open.
// ---------------------------------------------------------------------------
static void writeRegister(uint8_t reg, uint8_t val) {
    csLow();
    SPI.transfer(0x40 | (reg & 0x1F));
    SPI.transfer(0x00);
    SPI.transfer(val);
    csHigh();
    delay(2);
}

static uint8_t readRegister(uint8_t reg) {
    csLow();
    SPI.transfer(0x20 | (reg & 0x1F));
    SPI.transfer(0x00);
    uint8_t v = SPI.transfer(0x00);
    csHigh();
    return v;
}

// ---------------------------------------------------------------------------
// COLLECTOR TASK — pinned to core 0
// ---------------------------------------------------------------------------
static void adcTask(void*) {
#if USE_ISR_MODE
    // Registered HERE, not in setup(). This task runs on core 0, so the GPIO ISR
    // service is installed on core 0 and DRDY edges no longer interrupt the
    // SD-writing core and pay a cross-core wake.
    attachInterrupt(digitalPinToInterrupt(DRDY_PIN), drdy_isr, FALLING);
#endif

    DataBuffer* currentBuffer = nullptr;
    int index = 0;
    uint8_t  prevData[4] = {0, 0, 0, 0};
    bool     havePrev = false;

    for (;;) {
        if (!isRecording) {
            // Recording just stopped — surrender the partial buffer's count so the
            // accounting below can tell "still in RAM" apart from "dropped".
            if (currentBuffer != nullptr) {
                partialSamples = index / 4;
                currentBuffer  = nullptr;
                index = 0;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }

#if USE_ISR_MODE
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10)) == 0) { drdyTimeouts = drdyTimeouts + 1; continue; }
        // Woke but the line is already high: a ringing edge, not a conversion.
        if (!drdyLow()) { spuriousWakes = spuriousWakes + 1; continue; }
#else
        // Level poll. DRDY stays low until the data is read, so this cannot return
        // the same conversion twice however badly the line rings.
        const uint32_t t0 = micros();
        while (!drdyLow()) {
            if (!isRecording) break;
            if ((uint32_t)(micros() - t0) > 2000) { drdyTimeouts = drdyTimeouts + 1; break; }
        }
        if (!drdyLow()) continue;
#endif

        if (currentBuffer == nullptr) {
            if (xQueueReceive(emptyQueue, &currentBuffer, 0) != pdTRUE) {
                droppedSamples = droppedSamples + 1;   // counted, unlike the original
                continue;
            }
            index = 0;
        }

        // [cmd][STATUS][D3][D2][D1][D0] in one hardware transaction.
        uint8_t tx[6] = {0x12, 0, 0, 0, 0, 0};
        uint8_t rx[6];
        csLow();
        SPI.transferBytes(tx, rx, 6);
        csHigh();

        // rx[1] bit 6 ("ADC1 data new") is NOT used for duplicate detection — see the
        // file header note and config.h's STATUS_ADC1 comment for why it reads 0 on
        // almost every DRDY-gated read regardless of freshness. Tallied only as a raw
        // curiosity so that fact stays visible rather than silently disappearing.
        if ((rx[1] & 0x40) == 0) staleFlagCount = staleFlagCount + 1;
        statusOr = statusOr | rx[1];

        // Weak duplicate signal that IS valid regardless of read method: two
        // back-to-back conversions returning the exact same 32-bit code. Real analog
        // noise makes this unlikely on a live signal; a railed/floating input makes it
        // likely for entirely benign reasons, so cross-check against statusOr's PGA/REF
        // alarm bits before reading this as evidence of anything.
        if (havePrev &&
            rx[2] == prevData[0] && rx[3] == prevData[1] &&
            rx[4] == prevData[2] && rx[5] == prevData[3]) {
            possibleDupValue = possibleDupValue + 1;
        }
        prevData[0] = rx[2]; prevData[1] = rx[3]; prevData[2] = rx[4]; prevData[3] = rx[5];
        havePrev = true;

        currentBuffer->bytes[index++] = rx[2];
        currentBuffer->bytes[index++] = rx[3];
        currentBuffer->bytes[index++] = rx[4];
        currentBuffer->bytes[index++] = rx[5];
        totalSamplesCaptured = totalSamplesCaptured + 1;

        if (index >= BUFFER_BYTES) {
            xQueueSend(fullQueue, &currentBuffer, 0);
            currentBuffer = nullptr;
            index = 0;
        }
    }
}

void setup() {
    // SAFETY: gates LOW before anything else (see GATE1_PIN).
    pinMode(GATE1_PIN, OUTPUT); digitalWrite(GATE1_PIN, LOW);
    pinMode(GATE2_PIN, OUTPUT); digitalWrite(GATE2_PIN, LOW);

    Serial.begin(115200);
    delay(2000);
    Serial.println("\n===== ADS1262 throughput test =====");
    Serial.printf("mode: %s\n", USE_ISR_MODE ? "edge ISR + task notify" : "level poll (core 0)");

    // The level-poll task never yields core 0, so core 0's idle task is starved by
    // design. Arduino ships with CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0=y and a 5 s
    // timeout, which would reset the board partway through a 5 s capture. Drop idle
    // monitoring for the duration of the test.
    const esp_task_wdt_config_t twdt = {
        .timeout_ms = 30000, .idle_core_mask = 0, .trigger_panic = false,
    };
    if (esp_task_wdt_init(&twdt) == ESP_ERR_INVALID_STATE) esp_task_wdt_reconfigure(&twdt);

    emptyQueue = xQueueCreate(NUM_BUFFERS, sizeof(DataBuffer*));
    fullQueue  = xQueueCreate(NUM_BUFFERS, sizeof(DataBuffer*));
    for (int i = 0; i < NUM_BUFFERS; i++) {
        DataBuffer* ptr = &buffers[i];
        xQueueSend(emptyQueue, &ptr, 0);
    }

    spiSD.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (!SD.begin(SD_CS, spiSD, SD_SPI_HZ)) {
        Serial.println("SD mount FAILED — check wiring/format");
        while (1) delay(1000);
    }
    Serial.printf("SD ok, %lu MB\n", (unsigned long)(SD.cardSize() / (1024ULL * 1024ULL)));

    pinMode(CS_PIN,    OUTPUT); digitalWrite(CS_PIN,    HIGH);
    pinMode(START_PIN, OUTPUT); digitalWrite(START_PIN, LOW);
    pinMode(RST_PIN,   OUTPUT); digitalWrite(RST_PIN,   HIGH);
    pinMode(DRDY_PIN,  INPUT);
    delay(10);

    // Pulse RESET so the part starts from known register defaults rather than
    // whatever a previous sketch left behind.
    digitalWrite(RST_PIN, LOW);
    delayMicroseconds(100);
    digitalWrite(RST_PIN, HIGH);
    delay(100);

    SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, -1);   // CS driven by hand
    SPI.beginTransaction(SPISettings(ADS_SPI_HZ, MSBFIRST, SPI_MODE1));

    writeRegister(0x02, 0x04);                             // INTERFACE: STATUS byte on, no checksum
                                                           // (0x08 was TIMEOUT with STATUS OFF —
                                                           //  datasheet Table 9-37)
    writeRegister(0x03, 0x00);                             // MODE0: no chop, no delay
    writeRegister(0x04, 0x00);                             // MODE1: sinc1 (NOT the FIR default)
    writeRegister(0x05, (GAIN_CODE << 4) | DR_CODE);       // MODE2: gain high, rate low
    writeRegister(0x06, INPMUX_SEL);
    writeRegister(0x0F, REFMUX_SEL);

    // Read back rather than assume. A silent MODE2 field-order mistake is what ran an
    // earlier build of this project at 50 SPS with the PGA bypassed.
    const uint8_t expect2 = (GAIN_CODE << 4) | DR_CODE;
    Serial.printf("ID    =0x%02X\n", readRegister(0x00));
    Serial.printf("MODE1 =0x%02X (expect 0x00 sinc1)\n", readRegister(0x04));
    Serial.printf("MODE2 =0x%02X (expect 0x%02X)\n", readRegister(0x05), expect2);
    Serial.printf("INPMUX=0x%02X  REFMUX=0x%02X\n", readRegister(0x06), readRegister(0x0F));

    // Priority stays below 22: esp_timer's service task is priority 22 and pinned to
    // core 0 on this core's sdkconfig, and a busy-polling task above it would starve it.
    xTaskCreatePinnedToCore(adcTask, "ADC", 4096, NULL, 19, &adcTaskHandle, 0);

    Serial.println("-----------------------------------");
}

void loop() {
    if (SD.exists("/data.bin")) SD.remove("/data.bin");
    File dataFile = SD.open("/data.bin", FILE_WRITE);
    if (!dataFile) { Serial.println("open failed"); delay(5000); return; }

    totalSamplesCaptured = 0;
    partialSamples = 0; droppedSamples = 0; staleFlagCount = 0; possibleDupValue = 0;
    spuriousWakes = 0;  drdyTimeouts = 0;  maxWriteUs = 0; statusOr = 0;

    Serial.printf("Recording %d s...\n", RECORD_SECONDS);
    isRecording = true;
    digitalWrite(START_PIN, HIGH);

    const uint32_t startTime = millis();
    DataBuffer* readyBuffer;

    while (millis() - startTime < (uint32_t)RECORD_SECONDS * 1000UL) {
        if (xQueueReceive(fullQueue, &readyBuffer, pdMS_TO_TICKS(10)) == pdTRUE) {
            const uint32_t w0 = micros();
            dataFile.write(readyBuffer->bytes, BUFFER_BYTES);
            const uint32_t dt = micros() - w0;
            if (dt > maxWriteUs) maxWriteUs = dt;
            xQueueSend(emptyQueue, &readyBuffer, 0);
        }
    }

    isRecording = false;
    digitalWrite(START_PIN, LOW);
    delay(50);   // let the ADC task release its partial buffer

    while (xQueueReceive(fullQueue, &readyBuffer, 0) == pdTRUE) {
        dataFile.write(readyBuffer->bytes, BUFFER_BYTES);
        xQueueSend(emptyQueue, &readyBuffer, 0);
    }
    dataFile.close();

    dataFile = SD.open("/data.bin", FILE_READ);
    const uint32_t written = dataFile ? (dataFile.size() / 4) : 0;
    if (dataFile) dataFile.close();

    const uint32_t captured = totalSamplesCaptured;
    const float    capSPS   = (float)captured / RECORD_SECONDS;
    const float    pct      = 100.0f * capSPS / EXPECTED_SPS;

    Serial.println();
    Serial.printf("captured        : %lu  (%.0f SPS, %.1f%% of %.0f)\n",
                  (unsigned long)captured, capSPS, pct, EXPECTED_SPS);
    Serial.printf("written to SD   : %lu\n", (unsigned long)written);
    Serial.printf("held in RAM     : %lu (unshipped partial buffer)\n",
                  (unsigned long)partialSamples);
    Serial.printf("dropped (no buf): %lu\n", (unsigned long)droppedSamples);
    Serial.printf("spurious wakes  : %lu  (ISR mode only)\n", (unsigned long)spuriousWakes);
    Serial.printf("possible dups   : %lu  (consecutive identical raw values — weak signal,\n"
                  "                         see 'STATUS sticky' below before trusting this)\n",
                  (unsigned long)possibleDupValue);
    Serial.printf("STATUS-not-new  : %lu  (NOT diagnostic under DRDY gating — see file header;\n"
                  "                         printed only so the number doesn't vanish silently)\n",
                  (unsigned long)staleFlagCount);
    Serial.printf("drdy timeouts   : %lu\n", (unsigned long)drdyTimeouts);
    Serial.printf("max SD write    : %lu us\n", (unsigned long)maxWriteUs);
    Serial.printf("STATUS sticky   : 0x%02X%s%s%s\n", statusOr,
                  (statusOr & 0x10) ? "  REF_ALM!" : "",
                  (statusOr & 0x0E) ? "  PGA_ALM!" : "",
                  (statusOr & 0x20) ? "  EXTCLK!"  : "");
    Serial.println();

    // Accounting: every captured sample is either on the card or still in the partial
    // buffer. Anything else is unexplained loss.
    if (captured != written + partialSamples) {
        Serial.printf("ACCOUNTING MISMATCH: %ld samples unaccounted for\n",
                      (long)captured - (long)written - (long)partialSamples);
    }

    // The internal oscillator is 7.3728 MHz to a couple of percent, so a healthy part
    // can legitimately land anywhere in roughly 37.6k-39.2k SPS. The original +/-100 SPS
    // window flagged perfectly good boards as faulty.
    //
    // possibleDupValue and STATUS alarms are reported as separate WARN lines, never as
    // FAIL — both have common benign explanations (a railed/disconnected input repeats
    // its output legitimately; see the file header) and neither is strong enough
    // evidence on its own to fail a run that otherwise hit full rate with zero loss.
    const bool rateOk = (capSPS > EXPECTED_SPS * 0.97f);

    if (droppedSamples == 0 && spuriousWakes == 0 && rateOk) {
        Serial.println("PASS: full rate, no drops, no spurious wakes.");
    } else if (droppedSamples > 0) {
        Serial.println("FAIL: buffers ran dry — the SD card could not keep up.");
        Serial.println("      Raise NUM_BUFFERS or lower SD_SPI_HZ for reliability.");
    } else if (spuriousWakes > 0) {
        Serial.println("FAIL: task woke with DRDY already high (ISR mode only) — the DRDY");
        Serial.println("      line is likely ringing. Try USE_ISR_MODE 0, which polls the");
        Serial.println("      pin level directly and cannot be fooled by extra edges.");
    } else if (!rateOk) {
        Serial.println("FAIL: conversions are being missed in the read path, not lost to SD.");
        Serial.printf("      Budget is %.1f us/sample; you are averaging %.1f us.\n",
                      1e6f / EXPECTED_SPS, 1e6f / capSPS);
        Serial.println("      In ISR mode, confirm attachInterrupt() runs on core 0.");
    } else {
        Serial.println("NOTE: rate is above expectation — check MODE2 readback above.");
    }

    if (possibleDupValue > captured / 50) {
        Serial.printf("WARN: %lu consecutive-identical-value reads (%.1f%% of captured).\n",
                      (unsigned long)possibleDupValue, 100.0f * possibleDupValue / captured);
        if (statusOr & 0x0E) {   // PGAL_ALM|PGAH_ALM|PGAD_ALM, datasheet Table 9-18
            Serial.println("      PGA_ALM was also set — almost certainly a railed or");
            Serial.println("      disconnected input repeating its output, not a real fault.");
        } else {
            Serial.println("      PGA alarms were NOT set, so railing doesn't explain this —");
            Serial.println("      worth a closer look (e.g. capture raw values and inspect).");
        }
    }
    if (statusOr & 0x10) {
        Serial.println("WARN: REF_ALM fired at some point — reference dropped below ~0.4V.");
        Serial.println("      Check the +5VA rail and the REF_P/REF_N (AIN0/AIN1) traces.");
    }
    if (statusOr & 0x20) {
        Serial.println("WARN: EXTCLK fired at some point — ADC believed it was on an external");
        Serial.println("      clock. If none is wired, this may be noise on XTAL1/XTAL2.");
    }

    Serial.println("-----------------------------------\n");
    delay(10000);
}
