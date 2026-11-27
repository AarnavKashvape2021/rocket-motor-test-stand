#pragma once
// config.h — All constants for the ESP32 DevKit v1 standalone target.
//
// ==============================================================================
// ALL PIN ASSIGNMENTS IN ONE PLACE
// ==============================================================================
// This is the ONLY file where pin numbers should be defined.
//
// Board: DOIT ESP32 DEVKIT V1 (ESP32-WROOM-32, no PSRAM)
// FQBN:  esp32:esp32:esp32doit-devkit-v1
//
// ESP32 pin assignments (silkscreen label -> GPIO):
//   -- ADS1262 on VSPI ------------------------------------------------------
//   D21    GPIO21  ADS_DRDY_PIN      (ADS1262 DRDY, polled — active LOW)
//   D19    GPIO19  ADS_SPI_MISO_PIN  (wired to the pin marked MISO/DOUT on the ADS board)
//   D18    GPIO18  ADS_SPI_MOSI_PIN  (wired to the pin marked MOSI/DIN on the ADS board)
//   D5     GPIO5   ADS_SPI_SCK_PIN   (ADS1262 SCLK)
//   TX2    GPIO17  ADS_CS_PIN        (ADS1262 CS, active LOW)
//   RX2    GPIO16  ADS_START_PIN     (ADS1262 START/SYNC)
//   D4     GPIO4   ADS_RESET_PIN     (ADS1262 RESET, active LOW)
//   -- microSD on HSPI ------------------------------------------------------
//   D33    GPIO33  SD_MISO_PIN
//   D26    GPIO26  SD_MOSI_PIN
//   D25    GPIO25  SD_SCK_PIN
//   D27    GPIO27  SD_CS_PIN
//   -- Ignition / control ---------------------------------------------------
//   D12    GPIO12  MOSFET_GATE_PIN   (Pyro ch1, HIGH=fire; 10k pull-down REQUIRED — see note)
//   D13    GPIO13  MOSFET_GATE_PIN_2 (Pyro ch2, fired simultaneously with ch1)
//   D15    GPIO15  BUTTON_PIN        (fire trigger; INPUT_PULLUP, active LOW — button to GND)
//   -- ADS1262 analog inputs ------------------------------------------------
//   AIN0: Load cell (+)      }  differential pair, PGA gain 32
//   AIN1: Load cell (-)      }
//
// TO CHANGE A PIN: edit the constexpr below, then rebuild. Nothing else to touch.
// ==============================================================================
//
// !! STRAPPING-PIN NOTES — read before powering up:
//
//   GPIO12 (pyro ch1) is the MTDI strapping pin. It MUST be LOW at boot; if it is
//   HIGH when the ESP32 releases reset, the chip selects a 1.8 V flash supply and
//   will not boot. The 10 kOhm gate pull-down on the ignition board holds it LOW, so
//   this is safe as wired — but never fit a pull-UP on this gate, and confirm the
//   pull-down is actually populated before first power-on.
//
//   GPIO15 (button) is the MTDO strapping pin. Holding the button down through boot
//   silences the ROM bootloader log on TX0. Harmless, but it is why the boot banner
//   can go missing if you power up mid-press.
//
//   GPIO17/GPIO16 are used for PSRAM on WROVER modules. The DevKit v1 carries a
//   plain WROOM-32 with no PSRAM, so they are free for ADS CS/START as wired here.

#if !defined(ARDUINO_ARCH_ESP32)
#  error "This firmware requires an ESP32 board. Select 'DOIT ESP32 DEVKIT V1' in Tools > Board."
#endif
#if defined(CONFIG_IDF_TARGET_ESP32S2) || defined(CONFIG_IDF_TARGET_ESP32S3) || \
    defined(CONFIG_IDF_TARGET_ESP32C3) || defined(CONFIG_IDF_TARGET_ESP32C6)
#  error "This firmware targets the original ESP32 (WROOM-32). Pin map and dual-core layout assume it."
#endif

#include <Arduino.h>
#include <stdint.h>

// -- ADS1262 SPI bus (VSPI / SPI3) -----------------------------------------
constexpr int8_t  ADS_SPI_SCK_PIN  = 5;   // ADS1262 SCLK
constexpr int8_t  ADS_SPI_MISO_PIN = 19;  // ADS1262 DOUT (marked MISO on the ADS board)
constexpr int8_t  ADS_SPI_MOSI_PIN = 18;  // ADS1262 DIN  (marked MOSI on the ADS board)
constexpr uint8_t ADS_CS_PIN       = 17;  // TX2 — ADS1262 CS (active LOW)

// -- ADS1262 control pins ---------------------------------------------------
constexpr uint8_t ADS_START_PIN = 16;  // RX2 — ADS1262 START/SYNC
constexpr uint8_t ADS_RESET_PIN = 4;   // ADS1262 RESET (active LOW)
constexpr uint8_t ADS_DRDY_PIN  = 21;  // ADS1262 DRDY (polled by the core-0 ADC task)

// The fast GPIO helpers in ads1262.cpp use the low GPIO bank registers, which only
// cover GPIO0..31. Both of these must stay below 32.
static_assert(ADS_CS_PIN   < 32, "ADS_CS_PIN must be GPIO0..31 for fast register access");
static_assert(ADS_DRDY_PIN < 32, "ADS_DRDY_PIN must be GPIO0..31 for fast register access");

// -- microSD SPI bus (HSPI / SPI2) -----------------------------------------
// Separate bus from the ADS1262 so SD writes never contend with ADC reads.
constexpr int8_t  SD_SCK_PIN  = 25;
constexpr int8_t  SD_MISO_PIN = 33;
constexpr int8_t  SD_MOSI_PIN = 26;  // NOTE: spec said "D29"; GPIO29 does not exist on the
                                     // ESP32 (it skips 20, 24, 28-31). GPIO26 is the header
                                     // neighbour of SD_SCK(25)/SD_CS(27). Change if mis-wired.
constexpr uint8_t SD_CS_PIN   = 27;

// SPI clock for the card. 16 MHz is the reliable-on-jumper-wires default and leaves
// ample headroom over the 19 kB/s burst stream (4800 SPS x 4 B). Drop to 8 MHz if the card
// throws mount/write errors on a long harness; 20-25 MHz is fine on a clean PCB.
constexpr uint32_t SD_SPI_FREQ_HZ = 16000000;

// -- Ignition ---------------------------------------------------------------
constexpr uint8_t MOSFET_GATE_PIN   = 12;  // Pyro ch1 gate (HIGH = fire, default LOW = SAFE)
constexpr uint8_t MOSFET_GATE_PIN_2 = 13;  // Pyro ch2 gate (same timing, fired simultaneously)
// No continuity sense circuit is fitted — checkContinuity() returns CONT_GOOD.

// -- Fire trigger button ----------------------------------------------------
// Wired INPUT_PULLUP, active LOW (button between GPIO15 and GND).
// Press once to start the countdown; press again to cancel (during countdown or warning).
constexpr uint8_t BUTTON_PIN = 15;

// -- Status indicators ------------------------------------------------------
// !! PLACEHOLDER PINS — replace these four with your actual wiring.
// These are the free, output-capable GPIOs left over after the ADS/SD/pyro/button
// assignments above. Nothing else in the firmware needs to change when you edit them.
constexpr uint8_t LED_RED_PIN   = 32;  // TODO: confirm — countdown / warning LED
constexpr uint8_t LED_GREEN_PIN = 22;  // TODO: confirm — SAFE/IDLE status LED
constexpr uint8_t LED_BLUE_PIN  = 23;  // TODO: confirm — init / post-burn LED
constexpr uint8_t BUZZER_PIN    = 14;  // TODO: confirm — passive piezo buzzer (tone())

// -- ADS1262 configuration --------------------------------------------------
// 4 MHz SPI. It was raised from the project's historical 2 MHz for 38400 SPS, where a
// 6-byte RDATA1 frame (12 us at 4 MHz, 24 us at 2 MHz) had to fit a 26 us period. At
// 4800 SPS the period is 208 us, so 2 MHz would also do; 4 MHz is kept because it is
// what static fire 2's wiring ran clean at. The datasheet permits up to 8 MHz SCLK.
constexpr uint32_t ADS_SPI_BAUDRATE = 4000000;

constexpr float    ADS_VREF_V        = 5.22f;   // AVDD reference (= VEX, ratiometric)
constexpr uint8_t  ADS_PGA_GAIN      = 32;      // PGA gain setting (x32)
// 4800 SPS with the sinc4 filter (LOADCELL_FILTER below). Until 2026-11 this was 38400
// SPS, which the chip can only run with sinc5: 12x the noise for bandwidth a thrust
// curve doesn't use. Must match DR_OPERATIONAL (static_assert'd below).
constexpr uint32_t ADS_DATA_RATE_SPS = 4800;

// DRDY watchdog for the sampling loop. At 4800 SPS the period is 208 us, so 2 ms is
// ~10 missed conversions — past jitter and past sinc4's ~0.9 ms settling after a
// START, safely into "the ADC has stopped".
constexpr uint32_t ADS_DRDY_TIMEOUT_US = 2000;

// A single DRDY timeout is usually transient jitter, not a hang — the ADS1262 keeps
// converting on its own in continuous mode. Only force a full hardwareReset()+configure()
// after this many CONSECUTIVE misses, since the reset is a bigger disturbance than an
// occasional missed read and needs its own settle time.
constexpr uint8_t RESET_AFTER_N_TIMEOUTS = 5;

// -- Load cell --------------------------------------------------------------
constexpr uint16_t LOADCELL_CAPACITY_KG    = 300;
constexpr float    LOADCELL_SENSITIVITY_MV = 2.000f;  // mV/V output at full scale
constexpr float    LOADCELL_EXCITATION_V   = 5.22f;   // VEX — must match ADS_VREF_V (ratiometric)

// Theoretical newtons-per-count, used until a real two-point calibration is stored.
//   ADC full scale  = +/- VREF / GAIN
//   Cell full scale = sensitivity * excitation
constexpr float LOADCELL_CAPACITY_N = LOADCELL_CAPACITY_KG * 9.80665f;
constexpr float ADC_FULLSCALE_V     = ADS_VREF_V / (float)ADS_PGA_GAIN;
constexpr float LOADCELL_FS_V       = LOADCELL_SENSITIVITY_MV * LOADCELL_EXCITATION_V / 1000.0f;
constexpr float DEFAULT_N_PER_COUNT =
    LOADCELL_CAPACITY_N / (2147483648.0f * (LOADCELL_FS_V / ADC_FULLSCALE_V));

// Measured newtons-per-count from a known-mass calibration (README "Calibrating the load
// cell"). 0 = not calibrated yet, use DEFAULT_N_PER_COUNT. A value stored in NVS (runtime
// calibration, once protocol v3's SET_CALIB exists) takes precedence over this one; the
// boot log names which source is in use.
//
// 2026-11-24 bench calibration (test casing resting on the cell, gain 32, AVDD reference):
// 460.96 counts/g, least-squares over 12 plateaus with weighed masses 519 / 538 / 2045 g
// (+-1 g), loading and unloading. Residual rms 1.9 g, worst 3.9 g, no hysteresis beyond
// the +-3k-count baseline shifts from handling. That is -0.61% from DEFAULT_N_PER_COUNT.
// The 5 kg weights (labelled 5.25 kg, +-10 g) read 2-4% light and moved with placement
// (the pair read 10.05 kg alone, 10.17 kg stacked), so they were left out of the fit.
constexpr float CALIBRATED_N_PER_COUNT = 2.1275e-5f;

// -- Safety defaults --------------------------------------------------------
constexpr uint16_t DEFAULT_FIRE_PULSE_MS = 2000;  // MOSFET on-time in ms
constexpr uint8_t  WATCHDOG_TIMEOUT_S    = 8;     // Task watchdog timeout

// -- Countdown sequence -----------------------------------------------------
constexpr uint32_t COUNTDOWN_DURATION_S = 30;  // Total countdown length (seconds)
constexpr uint32_t WARNING_DURATION_S   = 5;   // Final warning phase (solid red + buzzer)

// -- Firing & post-burn -----------------------------------------------------
// FIRE_CAPTURE_DURATION_S: full-rate capture window starting from MOSFET on.
// Longer than the MOSFET pulse to catch pre-ignition lag, full burn, and tail-off.
// Static fire 2's thrust began 4.30 s after gate-on (2.3 s after the 2 s pulse ended)
// and ended at 5.32 s, so the old 7 s window kept only 1.7 s of margin. 12 s covers a
// delay over twice that long; at 4800 SPS the burst file is only ~0.23 MB.
constexpr uint32_t FIRE_CAPTURE_DURATION_S = 12;  // seconds of full-rate burst data
constexpr uint32_t POSTBURN_DURATION_S     = 20;  // seconds of post-burn monitoring

// -- CSV decimation ---------------------------------------------------------
// The ADC free-runs at ADS_DATA_RATE_SPS in every state. Only STATE_FIRING streams every
// sample (to the binary burst file); the other states decimate into the CSV so an
// idle stand does not log full rate into the card forever.
constexpr uint16_t IDLE_DECIMATE     = ADS_DATA_RATE_SPS / 100;  // 100 SPS while idle/counting down
constexpr uint16_t POSTBURN_DECIMATE = ADS_DATA_RATE_SPS / 200;  // 200 SPS during post-burn
static_assert(ADS_DATA_RATE_SPS % 200 == 0, "CSV decimation needs a rate divisible by 200");

// -- Burst ring buffer (RAM, between the two cores) -------------------------
// Frames are 4096 B; the ring must be a power of two. 32 frames = 128 KB of DRAM. At
// 4800 SPS a frame spans 212 ms, so the ring absorbs ~6.8 s of SD stall — far beyond a
// consumer card's worst garbage-collection pause (it was ~0.85 s at 38400 SPS). Raise if
// you see droppedFrames in the log, but watch free heap: the WROOM-32 has ~320 KB of DRAM.
constexpr uint32_t BURST_RING_FRAMES = 32;
static_assert((BURST_RING_FRAMES & (BURST_RING_FRAMES - 1)) == 0,
              "BURST_RING_FRAMES must be a power of two");

// -- Task layout ------------------------------------------------------------
// Core 0 is otherwise idle (no WiFi/BT), so the ADC task owns it outright and
// busy-polls DRDY for minimum latency. Core 1 runs everything else.
constexpr BaseType_t  ADC_TASK_CORE    = 0;
constexpr BaseType_t  WORKER_TASK_CORE = 1;
constexpr uint32_t    ADC_TASK_STACK   = 4096;
constexpr uint32_t    SD_TASK_STACK    = 8192;
constexpr uint32_t    STATE_TASK_STACK = 4096;
// !! ADC_TASK_PRIO MUST STAY BELOW 22. The esp_timer service task is priority
// ESP_TASK_TIMER_PRIO = configMAX_PRIORITIES-3 = 22 and, per this core's sdkconfig
// (CONFIG_ESP_TIMER_TASK_AFFINITY_CPU0=y), it is pinned to core 0 — the same core as
// the ADC task. The ADC task busy-polls DRDY and never blocks, so anything at or above
// 22 here would starve esp_timer outright and the hardware pyro cutoff in ignition.cpp
// would never fire. 21 keeps the ADC task above every other core-0 task while still
// letting the cutoff (22) and the IPC task (24) preempt it.
constexpr UBaseType_t ADC_TASK_PRIO    = 21;
constexpr UBaseType_t STATE_TASK_PRIO  = 5;   // must preempt the SD task — owns fire timing
constexpr UBaseType_t SD_TASK_PRIO     = 3;
static_assert(ADC_TASK_PRIO < 22, "ADC task must not starve the esp_timer pyro cutoff");
constexpr uint32_t    STATE_TICK_MS    = 2;   // state machine / button / LED cadence

// -- State byte values ------------------------------------------------------
constexpr uint8_t STATE_IDLE      = 0x00;  // Waiting for button press; green solid + blue 1 Hz heartbeat
constexpr uint8_t STATE_COUNTDOWN = 0x01;  // Countdown (first 25 s); red LED 2 Hz blink
constexpr uint8_t STATE_WARNING   = 0x02;  // Final 5 s; red LED solid, buzzer continuous
constexpr uint8_t STATE_FIRING    = 0x03;  // Burst capture; all LEDs off, buzzer off
constexpr uint8_t STATE_POSTBURN  = 0x04;  // Post-burn monitoring 20 s; blue solid

// -- Continuity byte values (no sense circuit fitted — always CONT_GOOD) ----
constexpr uint8_t CONT_UNKNOWN = 0x00;
constexpr uint8_t CONT_GOOD    = 0x01;
constexpr uint8_t CONT_OPEN    = 0x02;
constexpr uint8_t CONT_SHORT   = 0x03;

// -- ADS1262 register addresses ---------------------------------------------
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
constexpr uint8_t REG_FSCAL0    = 0x0A;
constexpr uint8_t REG_FSCAL1    = 0x0B;
constexpr uint8_t REG_FSCAL2    = 0x0C;
constexpr uint8_t REG_IDACMUX   = 0x0D;
constexpr uint8_t REG_IDACMAG   = 0x0E;
constexpr uint8_t REG_REFMUX    = 0x0F;
constexpr uint8_t REG_TDACP     = 0x10;
constexpr uint8_t REG_TDACN     = 0x11;
constexpr uint8_t REG_GPIOCON   = 0x12;
constexpr uint8_t REG_GPIODIR   = 0x13;
constexpr uint8_t REG_GPIODAT   = 0x14;

// -- ADS1262 SPI commands ---------------------------------------------------
constexpr uint8_t ADS_CMD_NOP     = 0x00;
constexpr uint8_t ADS_CMD_RESET   = 0x06;
constexpr uint8_t ADS_CMD_START1  = 0x08;
constexpr uint8_t ADS_CMD_STOP1   = 0x0A;
constexpr uint8_t ADS_CMD_RDATA1  = 0x12;
constexpr uint8_t ADS_CMD_RREG    = 0x20;  // | (reg_addr & 0x1F)
constexpr uint8_t ADS_CMD_WREG    = 0x40;  // | (reg_addr & 0x1F)
constexpr uint8_t ADS_CMD_SYOCAL1 = 0x16;  // ADC1 system offset calibration (SFOCAL1, self, is 0x19)

// -- ADS1262 DATA RATE codes (MODE2 bits [3:0]) ----------------------------
constexpr uint8_t DR_2P5   = 0x00;
constexpr uint8_t DR_5     = 0x01;
constexpr uint8_t DR_10    = 0x02;
constexpr uint8_t DR_16P6  = 0x03;
constexpr uint8_t DR_20    = 0x04;
constexpr uint8_t DR_50    = 0x05;
constexpr uint8_t DR_60    = 0x06;
constexpr uint8_t DR_100   = 0x07;
constexpr uint8_t DR_400   = 0x08;
constexpr uint8_t DR_1200  = 0x09;
constexpr uint8_t DR_2400  = 0x0A;
constexpr uint8_t DR_4800  = 0x0B;
constexpr uint8_t DR_7200  = 0x0C;
constexpr uint8_t DR_14400 = 0x0D;
constexpr uint8_t DR_19200 = 0x0E;
constexpr uint8_t DR_38400 = 0x0F;   // ADS1262 maximum (always sinc5 — see the filter notes)

constexpr uint8_t DR_OPERATIONAL = DR_4800;   // full-rate sampling, with sinc4 (see below)
constexpr uint8_t DR_TARE        = DR_400;    // slow + stable for boot zeroing

// Data rate of each DR code in tenths of SPS (2.5 and 16.6 are not whole numbers).
constexpr uint32_t DR_SPS_X10[16] = {25, 50, 100, 166, 200, 500, 600, 1000, 4000, 12000,
                                     24000, 48000, 72000, 144000, 192000, 384000};
static_assert(DR_SPS_X10[DR_OPERATIONAL] == ADS_DATA_RATE_SPS * 10,
              "DR_OPERATIONAL and ADS_DATA_RATE_SPS disagree: change them together");

// -- ADS1262 digital filter (MODE1 FILTER, bits [7:5]) ---------------------
// Sinc1-4 exist only up to 7200 SPS. At 14400, 19200 and 38400 SPS the chip always runs
// sinc5, whatever FILTER says (datasheet Tables 1 and 9), so static fire 2, configured
// "sinc1 at 38400", really ran sinc5. FIR exists only at 2.5-20 SPS.
constexpr uint8_t FILTER_SINC1 = 0x00;
constexpr uint8_t FILTER_SINC2 = 0x20;
constexpr uint8_t FILTER_SINC3 = 0x40;
constexpr uint8_t FILTER_SINC4 = 0x60;
constexpr uint8_t FILTER_FIR   = 0x80;   // power-on default

// Sinc4 at 4800 SPS: -3 dB at 1077 Hz (Table 9), ample for a ~100 ms thrust rise, and
// 0.28 uVrms noise at gain 32 against 3.28 uVrms for sinc5 at 38400 (Table 1), about
// 12x quieter. It also low-passes the few-sample igniter switching transients. Fully
// settled data needs ~4 conversion periods (~0.9 ms) after a START; group delay ~0.4 ms.
constexpr uint8_t LOADCELL_FILTER = FILTER_SINC4;
static_assert(LOADCELL_FILTER == FILTER_FIR ? ADS_DATA_RATE_SPS <= 20
                                            : ADS_DATA_RATE_SPS <= 7200,
              "LOADCELL_FILTER does not exist at this data rate "
              "(sinc1-4 need <= 7200 SPS, FIR needs <= 20 SPS)");

// -- ADS1262 PGA GAIN codes (MODE2 bits [6:4]) -----------------------------
constexpr uint8_t GAIN_1  = 0x00;
constexpr uint8_t GAIN_2  = 0x01;
constexpr uint8_t GAIN_4  = 0x02;
constexpr uint8_t GAIN_8  = 0x03;
constexpr uint8_t GAIN_16 = 0x04;
constexpr uint8_t GAIN_32 = 0x05;

constexpr uint8_t LOADCELL_GAIN_CODE = GAIN_32;

// -- ADS1262 STATUS byte bits ----------------------------------------------
// First byte of every RDATA1 frame (INTERFACE = STATUS_ONLY). Datasheet SBAS661C
// section 9.4.7.3.1 "Status Byte", Table 9-18 / Figure 9-45. Verified against the
// literal datasheet text, not from memory — see the throughput_test.ino header for
// why that mattered here.
//
// NOTE: the Teensy build masked (status & 0x30) as "PGA clip". Those two bits are
// EXTCLK and REF_ALM — not the PGA alarms, which live at bits 3:1. That build's own
// separate EXTCLK diagnostic used 0x20, which is what makes the layout unambiguous.
// The masks below are the datasheet ones.
constexpr uint8_t STATUS_ADC2     = 0x80;  // ADC2 data new since the last ADC2 read
constexpr uint8_t STATUS_ADC1     = 0x40;  // ADC1 data new since the last ADC1 read —
// The earlier bench finding that this bit "reads 0 on ~99% of DRDY-gated reads" was
// taken with INTERFACE = 0x08, i.e. with the status byte disabled. The byte read
// was the data MSB, not STATUS, so that finding (and every alarm count from those
// builds) is void. Per datasheet 9.4.7.2 a DRDY-gated read should see ADC1 = 1.
// Re-verify on the bench before wiring any data-quality logic to it.
constexpr uint8_t STATUS_EXTCLK   = 0x20;  // ADC believes it is on an external clock
// REF_ALM: VREF (REFP - REFN) below ~0.4 V (datasheet 9.3.8.4). With LOADCELL_REFMUX =
// AVDD/AVSS that needs the analog supply itself to collapse, far below the ADC's 4.75 V
// operating minimum, so a healthy stand ALWAYS reads 0. A non-zero count means the status
// byte is misaligned (framing) or AVDD collapsed. It does NOT detect excitation sag or a
// broken excitation wire — the reference is taken inside the chip, not at the bridge.
constexpr uint8_t STATUS_REF_ALM  = 0x10;
constexpr uint8_t STATUS_PGAL_ALM = 0x08;  // a PGA output within 0.2 V of AVSS
constexpr uint8_t STATUS_PGAH_ALM = 0x04;  // a PGA output within 0.2 V of AVDD
constexpr uint8_t STATUS_PGAD_ALM = 0x02;  // PGA differential output beyond +/-105% FS
constexpr uint8_t STATUS_RESET    = 0x01;  // ADC reset since configure() cleared POWER.RESET

// PGA alarms. At gain 32 the cell's full output (2 mV/V x 5.22 V = 10.4 mV) is 6.4% of the
// +/-163 mV ADC range, so a load — even a gross overload — cannot trip these. They mean an
// input driven near a rail: an open or shorted load-cell signal wire. Treat as a wiring fault.
constexpr uint8_t STATUS_PGA_ALM_MASK = STATUS_PGAL_ALM | STATUS_PGAH_ALM | STATUS_PGAD_ALM;

// -- ADS1262 INTERFACE register (02h) --------------------------------------
// Datasheet SBAS661C Table 9-37: bits[7:4] reserved, bit3 TIMEOUT, bit2 STATUS,
// bits[1:0] CRC (00 off, 01 checksum, 10 CRC-8). Reset value 05h.
constexpr uint8_t INTERFACE_TIMEOUT_BIT = 0x08;  // SPI auto time-out — NOT the status byte
constexpr uint8_t INTERFACE_STATUS_BIT  = 0x04;  // prepend the STATUS byte to RDATA1 data
constexpr uint8_t INTERFACE_CRC_MASK    = 0x03;  // append a checksum/CRC byte when nonzero
// STATUS byte, no checksum, no time-out = 0x04 (use this). It was 0x08 until
// 2026-10, which is TIMEOUT with the status byte OFF: every read was shifted one
// byte, so "status" was really the data MSB and raw counts were the true value << 8
// (wrapping every 2^24 counts). That is the static-fire-2 "clipping" and alarms.
constexpr uint8_t INTERFACE_STATUS_ONLY = INTERFACE_STATUS_BIT;

// Bytes clocked per RDATA1 read: opcode + [STATUS] + 4 data + [checksum] (Figure 9-44).
// readStreaming() and readData() decode exactly [opcode][STATUS][D1][D2][D3][D4].
constexpr uint8_t RDATA1_FRAME_BYTES =
    1 + ((INTERFACE_STATUS_ONLY & INTERFACE_STATUS_BIT) ? 1 : 0) + 4 +
    ((INTERFACE_STATUS_ONLY & INTERFACE_CRC_MASK) ? 1 : 0);
static_assert(RDATA1_FRAME_BYTES == 6,
              "INTERFACE must enable the STATUS byte and disable the checksum: the "
              "ADS1262 read path decodes [opcode][STATUS][D1..D4]");

// -- ADS1262 POWER register (01h) ------------------------------------------
// Reset value 11h: bit4 RESET (reset indicator, cleared by writing 0), bit0 INTREF (internal
// 2.5 V reference, on by default). 0x01 clears RESET and keeps INTREF at its default, so
// STATUS bit 0 afterwards means "the ADC reset since configure()" instead of "always 1".
constexpr uint8_t ADS_POWER_VALUE = 0x01;

// -- ADS1262 IDACMUX register (0Dh) ----------------------------------------
// Each 4-bit field: 1011 = no connection (reset BBh). 1100-1111 are RESERVED codes, so the
// 0xFF this firmware used to write was out of spec. Harmless with IDACMAG = 0, but wrong.
constexpr uint8_t IDACMUX_NO_CONNECTION = 0xBB;

// -- Load cell channel ADC config ------------------------------------------
// Differential pair on AIN0(+)/AIN1(-).
constexpr uint8_t LOADCELL_MUXP = 0x00;  // AIN0 (+)
constexpr uint8_t LOADCELL_MUXN = 0x01;  // AIN1 (-)

// REFMUX 0x24 = RMUXP(AVDD)/RMUXN(AVSS): ratiometric against VEX = 5.22 V, so
// excitation drift cancels out. 0x00 would select the internal 2.5 V reference, which is
// powered (POWER.INTREF defaults on; ADS_POWER_VALUE keeps it on) but unused here.
// Datasheet 9.3.8.3 recommends taking the reference from the bridge excitation on the
// external reference pins instead of AVDD for precision work — a hardware change.
constexpr uint8_t LOADCELL_REFMUX = 0x24;

// -- Boot tare --------------------------------------------------------------
constexpr uint16_t ZERO_SAMPLE_COUNT = 200;   // samples averaged per tare iteration
constexpr uint8_t  TARE_MAX_ITER     = 10;
// Converged when two consecutive pass averages agree within this many counts. It is an
// absolute band, not a percentage of the zero. The boot SYOCAL1 (systemOffsetCal) leaves
// the zero within about +-10k counts, so the old "0.1% of the zero" test demanded agreement
// within ~10 counts and never passed: every boot on 2026-11-24 ran all 10 passes. 2500
// counts is about 0.05 N (5 g) at 2.13e-5 N/count. Two 200-sample means at 400 SPS
// differed by a median of ~360 counts on the bench, so a still stand settles in 2 passes,
// and a disturbed one keeps iterating.
constexpr int32_t  TARE_STABLE_COUNTS = 2500;
// Boot-time taring is not latency critical, and 400 SPS has a 2.5 ms period, so use
// a generous DRDY timeout here rather than the tight full-rate one.
constexpr uint32_t TARE_DRDY_TIMEOUT_US = 50000;

// -- NVS (internal ESP32 flash) ---------------------------------------------
// Holds the load cell calibration and a monotonic session counter, so log files are
// named ARROW_0001 / ARROW_0002 ... instead of colliding on every boot.
constexpr char NVS_NAMESPACE[]   = "arrow";
constexpr char NVS_KEY_SESSION[] = "session";
constexpr char NVS_KEY_OFFSET[]  = "cal_off";
constexpr char NVS_KEY_SCALE[]   = "cal_scale";
