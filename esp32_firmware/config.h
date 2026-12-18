#pragma once
// config.h — All constants for the ESP32 DevKit v1 standalone target.
//
// ==============================================================================
// ALL PIN ASSIGNMENTS IN ONE PLACE
// ==============================================================================
// This is the ONLY file where pin numbers should be defined.
//
// Board: DOIT ESP32 DEVKIT V1 (ESP32-WROOM-32, no PSRAM), socketed on the
//        TEST STAND DAQ (ESP32) PCB rev A — KiCad project hardware/test_stand_esp32.
// FQBN:  esp32:esp32:esp32doit-devkit-v1
//
// Every assignment below is taken from that schematic's netlist (net name in
// brackets). The pre-PCB jumper harness used a different map; it is in git history.
//
// ESP32 pin assignments (silkscreen label -> GPIO):
//   -- ADS1262 (U3) on VSPI, 47R series resistor on every line ---------------
//   D18    GPIO18  ADS_SPI_SCK_PIN   [ADC_SCLK]
//   D19    GPIO19  ADS_SPI_MISO_PIN  [ADC_DOUT]   ADS1262 DOUT/DRDY
//   D23    GPIO23  ADS_SPI_MOSI_PIN  [ADC_DIN]
//   D5     GPIO5   ADS_CS_PIN        [ADC_CS]     active LOW, 10k pull-up (R26)
//   D4     GPIO4   ADS_DRDY_PIN      [ADC_DRDY]   dedicated DRDY pin, polled, active LOW
//   D21    GPIO21  ADS_RESET_PIN     [ADC_RESET]  active LOW, 10k pull-up (R27)
//   D22    GPIO22  ADS_START_PIN     [ADC_START]  10k pull-down (R28): no conversions until commanded
//   -- microSD module (J6) on HSPI, 22R series resistors --------------------
//   D14    GPIO14  SD_SCK_PIN        [SD_SCK]
//   D27    GPIO27  SD_MISO_PIN       [SD_MISO]    10k pull-up (R45)
//   D13    GPIO13  SD_MOSI_PIN       [SD_MOSI]
//   D15    GPIO15  SD_CS_PIN         [SD_CS]      10k pull-up (R44)
//   -- Ignition: two low-side NexFETs (Q20, Q21) on the switched pyro bus ----
//   D25    GPIO25  MOSFET_GATE_PIN   [PY1_FIRE]   HIGH = fire, 10k gate pull-down (R73)
//   D26    GPIO26  MOSFET_GATE_PIN_2 [PY2_FIRE]   HIGH = fire, 10k gate pull-down (R77)
//   -- Analog sense, ADC1 (usable with WiFi on), all 100k/10k dividers + 100 nF ----
//   D34    GPIO34  ARM_SENSE_PIN     [ARM_SENSE]  pyro bus AFTER the arm key (J8)
//   D35    GPIO35  VBAT_SENSE_PIN    [VBAT_SENSE] main 3S battery after the reverse-polarity FET
//   VP     GPIO36  PYRO1_CONT_PIN    [PY1_CONT]   igniter 1 low side (J9.2)
//   VN     GPIO39  PYRO2_CONT_PIN    [PY2_CONT]   igniter 2 low side (J10.2)
//   -- Indicators: each through a low-side IRLML6244, HIGH = on ----------------
//   D32    GPIO32  LED_RED_PIN       [LED_R]
//   D33    GPIO33  LED_GREEN_PIN     [LED_G]
//   D2     GPIO2   LED_BLUE_PIN      [LED_B]      also the DevKit's on-board blue LED
//   D12    GPIO12  BUZZER_PIN        [BUZZER]     BZ1 from +5V, flyback D13
//   -- Not connected on the PCB: GPIO0 (BOOT button), GPIO16, GPIO17, TX0/RX0 (USB serial)
//   -- There is NO push-button. The countdown is started by the FIRE serial command
//      (see state_machine.h); the arm key J8 is the hardware interlock.
//
//   ADS1262 analog inputs (U3; every pair has a 10k + 2.2nF diff + 220pF CM RC filter):
//   AIN0/AIN1  external reference REF_P/REF_N = +5VA excitation rail / GND (net ties NT1, NT2)
//   AIN2/AIN3  load cell J2       SIG+ / SIG-     PGA gain 32   (sampled)
//   AIN4/AIN5  strain bridge J3   SIG+ / SIG-                   (wired, not sampled yet)
//   AIN6/AIN7  pressure J4        SIG / return    PGA bypassed  (wired, not sampled yet)
//   AIN8/AIN9  NTC J5             top / return    PGA bypassed  (wired, not sampled yet)
//   AINCOM     tied to REFOUT (2.5 V): needs POWER.INTREF on
//   Clock: internal oscillator (XTAL1/CLKIN = DGND). AVDD = +5VA from a TPS7A4700 set
//   to 5.0 V, DVDD = the DevKit's 3V3.
//
// TO CHANGE A PIN: edit the constexpr below, then rebuild. Nothing else to touch.
// The bench sketches in tools/ mirror these by hand — change them too.
// ==============================================================================
//
// !! STRAPPING-PIN NOTES — read before powering up:
//
//   GPIO12 (buzzer) is the MTDI strapping pin. It MUST be LOW at boot; if it is HIGH
//   when the ESP32 releases reset, the chip selects a 1.8 V flash supply and will not
//   boot. R60 (100k) holds the buzzer FET gate, and so this pin, LOW. Never fit a pull-up.
//
//   GPIO15 (SD CS) is MTDO. R44 pulls it HIGH, which is the default (ROM boot log on).
//   GPIO5 (ADS CS) must be HIGH at boot; R26 pulls it HIGH.
//   GPIO2 (blue LED) must be LOW or floating to enter download mode; R58 (100k, behind
//   R57's 100R) pulls it LOW.
//
//   The pyro gates (GPIO25/26) are not strapping pins. They float as inputs until
//   Ignition::begin() runs, and R73/R77 hold the gates LOW in that window.
//
// !! POWER: the ADS1262's analog supply (+5VA) comes from the main battery (J1). On
// USB power alone the ADC stays in reset, verifyId() fails and the stand halts. The
// LEDs and buzzer run from the battery's 5 V buck too, so they stay dark on USB alone.

#if !defined(ARDUINO_ARCH_ESP32)
#  error "This firmware requires an ESP32 board. Select 'DOIT ESP32 DEVKIT V1' in Tools > Board."
#endif
#if defined(CONFIG_IDF_TARGET_ESP32S2) || defined(CONFIG_IDF_TARGET_ESP32S3) || \
    defined(CONFIG_IDF_TARGET_ESP32C3) || defined(CONFIG_IDF_TARGET_ESP32C6)
#  error "This firmware targets the original ESP32 (WROOM-32). Pin map and dual-core layout assume it."
#endif

#include <Arduino.h>
#include <stdint.h>
#include "src/protocol/protocol_v3_defs.h"

// -- ADS1262 SPI bus (VSPI / SPI3) -----------------------------------------
// The PCB uses VSPI's default pins (18/19/23/5).
constexpr int8_t  ADS_SPI_SCK_PIN  = 18;  // [ADC_SCLK] ADS1262 SCLK
constexpr int8_t  ADS_SPI_MISO_PIN = 19;  // [ADC_DOUT] ADS1262 DOUT/DRDY
constexpr int8_t  ADS_SPI_MOSI_PIN = 23;  // [ADC_DIN]  ADS1262 DIN
constexpr uint8_t ADS_CS_PIN       = 5;   // [ADC_CS]   ADS1262 CS (active LOW)

// -- ADS1262 control pins ---------------------------------------------------
constexpr uint8_t ADS_START_PIN = 22;  // [ADC_START] ADS1262 START/SYNC
constexpr uint8_t ADS_RESET_PIN = 21;  // [ADC_RESET] ADS1262 RESET/PWDN (active LOW)
constexpr uint8_t ADS_DRDY_PIN  = 4;   // [ADC_DRDY]  ADS1262 DRDY (polled by the ADC task)

// The fast GPIO helpers in ads1262.cpp use the low GPIO bank registers, which only
// cover GPIO0..31. Both of these must stay below 32.
static_assert(ADS_CS_PIN   < 32, "ADS_CS_PIN must be GPIO0..31 for fast register access");
static_assert(ADS_DRDY_PIN < 32, "ADS_DRDY_PIN must be GPIO0..31 for fast register access");

// -- microSD SPI bus (HSPI / SPI2) -----------------------------------------
// Separate bus from the ADS1262 so SD writes never contend with ADC reads.
// HSPI's default pins except MISO: the default MISO is GPIO12, the MTDI strap, so the
// PCB puts MISO on GPIO27.
constexpr int8_t  SD_SCK_PIN  = 14;  // [SD_SCK]
constexpr int8_t  SD_MISO_PIN = 27;  // [SD_MISO]
constexpr int8_t  SD_MOSI_PIN = 13;  // [SD_MOSI]
constexpr uint8_t SD_CS_PIN   = 15;  // [SD_CS]

// SPI clock for the card. 16 MHz leaves ample headroom over the 19 kB/s burst stream
// (4800 SPS x 4 B). The card sits on a module at the end of a 6-pin header (J6) with
// 22R series resistors, so drop to 8 MHz if it throws mount or write errors.
constexpr uint32_t SD_SPI_FREQ_HZ = 16000000;

// -- Ignition ---------------------------------------------------------------
// Two channels on the shared pyro bus. A channel is fired only if it showed continuity
// when FIRE was accepted (see StateMachine), and both fire with the same timing.
constexpr uint8_t MOSFET_GATE_PIN   = 25;  // [PY1_FIRE] igniter 1, J9 (HIGH = fire)
constexpr uint8_t MOSFET_GATE_PIN_2 = 26;  // [PY2_FIRE] igniter 2, J10 (HIGH = fire)

constexpr uint8_t PYRO_CH1 = 0x01;  // channel bits for Ignition::fire()
constexpr uint8_t PYRO_CH2 = 0x02;
constexpr uint8_t PYRO_CHANNEL_COUNT = 2;

// -- Analog sense (ESP32 ADC1) ----------------------------------------------
// All four are input-only pins with the same divider: 100k from the sensed node, 10k to
// GND, 100 nF across the 10k (R70/R71/C70, R2/R3/C2, R74/R75/C71, R78/R79/C72). Read with
// analogReadMilliVolts() at 6 dB attenuation (about 150-1750 mV, i.e. up to ~19 V of
// bus). A full 3S pack (12.6 V) reads 1145 mV, mid-range where the ADC is most linear.
// Readings below ~150 mV (bus under ~1.6 V) are not accurate, which is far below every
// threshold here.
constexpr uint8_t ARM_SENSE_PIN  = 34;  // [ARM_SENSE]  pyro bus, after the 10 A fuse and arm key
constexpr uint8_t VBAT_SENSE_PIN = 35;  // [VBAT_SENSE] main battery (+BATT)
constexpr uint8_t PYRO1_CONT_PIN = 36;  // [PY1_CONT]   igniter 1 low side (Q20 drain)
constexpr uint8_t PYRO2_CONT_PIN = 39;  // [PY2_CONT]   igniter 2 low side (Q21 drain)
constexpr float   SENSE_DIVIDER_RATIO = (100000.0f + 10000.0f) / 10000.0f;  // 11.0

constexpr uint32_t SENSE_PERIOD_MS = 10;   // all four pins read every 10 ms by the state task

// Arm key. The key (J8) is in series with the pyro supply, so it is sensed as the bus
// voltage behind it: ON above KEY_ON_MV, OFF below KEY_OFF_MV, unchanged in between.
// ON must hold for KEY_ON_SAMPLES consecutive reads (50 ms) before it counts; OFF needs
// only KEY_OFF_SAMPLES (20 ms), because reacting to OFF is the fail-safe direction.
constexpr uint16_t KEY_ON_MV       = 6000;
constexpr uint16_t KEY_OFF_MV      = 4000;
constexpr uint8_t  KEY_ON_SAMPLES  = 5;
constexpr uint8_t  KEY_OFF_SAMPLES = 2;
// FIRE is refused below PYRO_MIN_MV (3.0 V/cell); the heartbeat warns below PYRO_LOW_WARN_MV.
constexpr uint16_t PYRO_MIN_MV      = 9000;
constexpr uint16_t PYRO_LOW_WARN_MV = 10500;

// Continuity. With the key ON and the gate off, a channel's low side sits at the bus
// voltage through an intact igniter (~1 ohm against the 110k divider), and at ~0 V when
// the igniter is open. The sense pins share the bus's divider, so the decision is a ratio
// to the bus and does not depend on battery charge. Below CONT_OPEN_RATIO is OPEN, at or
// above CONT_GOOD_RATIO is GOOD, in between is UNKNOWN (treated as not good). The gap
// absorbs Schottky flyback leakage (D21/D22) and ADC error. Meaningless with the key OFF
// (no bus), so that reads UNKNOWN. It cannot tell a good igniter from a dead short.
constexpr float   CONT_GOOD_RATIO = 0.80f;
constexpr float   CONT_OPEN_RATIO = 0.40f;
constexpr uint8_t CONT_SAMPLES    = 3;   // consecutive agreeing reads before a change (30 ms)

// -- Serial command interface (USB, 115200) ----------------------------------
// The PCB has no button. Until the protocol-v3 remote link exists, the countdown is
// started by typing FIRE in a serial monitor (line ending: Newline or Both NL & CR).
constexpr uint8_t  SERIAL_CMD_MAX_LEN     = 16;
constexpr uint32_t SERIAL_CMD_STALE_MS    = 1000;  // a partial line older than this is dropped

// -- Status indicators ------------------------------------------------------
constexpr uint8_t LED_RED_PIN   = 32;  // [LED_R] countdown / warning
constexpr uint8_t LED_GREEN_PIN = 33;  // [LED_G] SAFE / IDLE
constexpr uint8_t LED_BLUE_PIN  = 2;   // [LED_B] init / post-burn
constexpr uint8_t BUZZER_PIN    = 12;  // [BUZZER] BZ1, low-side FET from +5V

// BZ1 is "Ark's 11 mm buzzer"; the PCB suits either kind. false = magnetic transducer
// driven with tone() at BUZZER_FREQ_HZ; true = active (self-oscillating) buzzer driven DC.
constexpr bool     BUZZER_IS_ACTIVE = false;
constexpr uint16_t BUZZER_FREQ_HZ   = 2000;

// -- ADS1262 configuration --------------------------------------------------
// 4 MHz SPI. It was raised from the project's historical 2 MHz for 38400 SPS, where a
// 6-byte RDATA1 frame (12 us at 4 MHz, 24 us at 2 MHz) had to fit a 26 us period. At
// 4800 SPS the period is 208 us, so 2 MHz would also do; 4 MHz is kept because it is
// what static fire 2's wiring ran clean at. The datasheet permits up to 8 MHz SCLK.
constexpr uint32_t ADS_SPI_BAUDRATE = 4000000;

// External reference on AIN0/AIN1: the +5VA rail that also excites the bridges, so the
// measurement is ratiometric and the exact value cancels out of N/count (it only enters
// countsToVolts() and the sidecar). +5VA is a TPS7A4700 set to 5.0 V (ANY-OUT 1.4 V +
// 3P2V + 0P4V). Until PCB rev A this was the 5.22 V AVDD of the jumper harness.
constexpr float    ADS_VREF_V        = 5.00f;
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
constexpr float    LOADCELL_EXCITATION_V   = ADS_VREF_V;  // VEX: J2.1 is +5VA, the reference rail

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
//
// PCB rev A: that fit was made on the jumper harness (AVDD/AVSS reference). The cell is
// the same and the reading is ratiometric either way. A different ADS1262 adds at most
// +-0.03% gain error (datasheet: +-300 ppm max, gain 1-32), so the value carries over.
// Still, check one known mass on the new board before a fire (README bench step B6).
constexpr float CALIBRATED_N_PER_COUNT = 2.1275e-5f;

// -- Safety defaults --------------------------------------------------------
// MOSFET on-time. 5 s from 2026-12-12 (user request; was 2 s): static fire 2's motor lit
// 4.3 s after gate-on, 2.3 s after the old pulse had ended, so 5 s keeps the igniter powered
// through that delay. A real igniter burns open in milliseconds and stops drawing current;
// the full 5 s only flows through a load that survives (a dummy, nichrome). At ~8 A
// (1.5 ohm) that heats rev A's 0.9 mm pyro tracks and single 0.3 mm vias noticeably: check
// the board around Q20/Q21 and NT5 after long-pulse bench fires. The GPTimer cutoff, every
// abort path and the key-OFF cut are unchanged.
constexpr uint16_t DEFAULT_FIRE_PULSE_MS = 5000;  // MOSFET on-time in ms
constexpr uint8_t  WATCHDOG_TIMEOUT_S    = 8;     // Task watchdog timeout
// A WebSocket send to a client that has stopped reading (walked out of range, laptop asleep)
// gives up after this. The IDF default is 5 s per frame, and a broadcast or a file list sends
// several in a row, so the comms task could miss its watchdog without being hung. Frames to
// a stalled client are simply lost; the link layer re-asks for anything that matters.
constexpr uint16_t WS_SEND_TIMEOUT_S     = 1;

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
// SAFETY: the pulse must end inside FIRING. StandCore cuts a live pulse on key OFF only in
// FIRING, so a pulse outlasting the capture window would run on into POSTBURN without that.
static_assert(DEFAULT_FIRE_PULSE_MS + 1000 <= FIRE_CAPTURE_DURATION_S * 1000,
              "the fire pulse must end at least 1 s before FIRING does");
constexpr uint32_t POSTBURN_DURATION_S     = 20;  // seconds of post-burn monitoring

// -- CSV decimation ---------------------------------------------------------
// The ADC free-runs at ADS_DATA_RATE_SPS in every state. Only STATE_FIRING streams every
// sample (to the binary burst file); the other states decimate into the CSV so an
// idle stand does not log full rate into the card forever.
constexpr uint16_t IDLE_DECIMATE     = ADS_DATA_RATE_SPS / 100;  // 100 SPS while idle/counting down
constexpr uint16_t POSTBURN_DECIMATE = ADS_DATA_RATE_SPS / 200;  // 200 SPS during post-burn
static_assert(ADS_DATA_RATE_SPS % 200 == 0, "CSV decimation needs a rate divisible by 200");

// -- Burst ring buffer (RAM, between the two cores) -------------------------
// Frames are 4096 B; the ring must be a power of two. 8 frames = 32 KB of DRAM. At
// 4800 SPS a frame spans 212 ms and 7 frames are usable, so the ring absorbs ~1.5 s of SD
// stall, against a worst card stall of ~250 ms seen on the bench. The ring only covers
// stalls: the burst's pre-trigger is routed live (the capture window opens at T-2 s), not
// held back here. It was 32 frames before WiFi and 16 on the first wireless build, which
// ran out of RAM at start-up on the bench (2026-12-12: 44 KB free, largest block 1.6 KB,
// the ADC task's stack could not be allocated and the link dropped). WiFi, lwIP and the FAT
// layer need that DRAM, and the WROOM-32 has only ~320 KB.
constexpr uint32_t BURST_RING_FRAMES = 8;
static_assert((BURST_RING_FRAMES & (BURST_RING_FRAMES - 1)) == 0,
              "BURST_RING_FRAMES must be a power of two");

// -- Task layout (wireless spec section 12) -----------------------------------
// The WiFi and lwIP tasks are pinned to core 0 in this core build (sdkconfig), so the ADC
// busy-poll moves to core 1, alone. Everything else shares core 0:
//   WiFi 23, lwIP 18 (IDF)  >  stateTask 10  >  commsTask 8  >  httpd 6  >  initTask 4
//   >  sdTask 3  >  diagTask 1
// stateTask outranks comms, httpd and SD, so neither network traffic nor a card stall can
// delay an abort. WiFi outranks it, which is why the pyro cutoff is a GPTimer interrupt
// (ignition.cpp), not a task.
// !! ADC_TASK_PRIO stays below 22 (esp_timer's priority) so nothing time-critical in the
// IDF can be starved on core 1 by the busy-poll; the IPC task (24) still preempts it.
constexpr BaseType_t  ADC_TASK_CORE    = 1;
constexpr BaseType_t  WORKER_TASK_CORE = 0;
constexpr uint32_t    ADC_TASK_STACK   = 4096;
constexpr uint32_t    SD_TASK_STACK    = 8192;
constexpr uint32_t    STATE_TASK_STACK = 8192;    // StandCore + frame encode buffers
constexpr uint32_t    COMMS_TASK_STACK = 6144;
constexpr uint32_t    INIT_TASK_STACK  = 6144;
constexpr uint32_t    DIAG_TASK_STACK  = 4096;
constexpr UBaseType_t ADC_TASK_PRIO    = 21;
constexpr UBaseType_t STATE_TASK_PRIO  = 10;  // must preempt comms, httpd and SD
constexpr UBaseType_t COMMS_TASK_PRIO  = 8;
constexpr UBaseType_t HTTPD_TASK_PRIO  = 6;
constexpr UBaseType_t INIT_TASK_PRIO   = 4;
constexpr UBaseType_t SD_TASK_PRIO     = 3;
constexpr UBaseType_t DIAG_TASK_PRIO   = 1;
static_assert(ADC_TASK_PRIO < 22, "ADC task must not starve the IDF's esp_timer task");
static_assert(STATE_TASK_PRIO > COMMS_TASK_PRIO && COMMS_TASK_PRIO > HTTPD_TASK_PRIO &&
              HTTPD_TASK_PRIO > SD_TASK_PRIO, "the state task must outrank comms, httpd and SD");
constexpr uint32_t    STATE_TICK_MS    = 2;   // StandCore tick, sense, LEDs

// -- Wireless link (wireless spec sections 8-9) -------------------------------
// softAP hosted by the stand; the WPA2 passphrase and the control key are in secrets.h.
constexpr char     AP_SSID[]             = "ARROW-Stand";
constexpr uint8_t  AP_CHANNEL            = 6;
constexpr uint16_t AP_BEACON_INTERVAL_TU = 100;   // 1 TU = 1.024 ms. Longer = fewer TX bursts
// Max TX power while radio-quiet, in 0.25 dBm units (esp_wifi_set_max_tx_power). 0 = leave
// it alone. Lower only after bench check B5 shows the laptop stays associated at range.
constexpr int8_t   QUIET_TX_POWER_QDBM   = 0;
constexpr uint16_t WS_PORT               = 80;
constexpr uint8_t  RX_FRAME_MAX          = 96;    // largest client->stand frame (ARM = 46 B)
constexpr uint8_t  INBOX_DEPTH           = 24;
constexpr uint8_t  OUTBOX_DEPTH          = 12;
constexpr uint32_t REBOOT_DELAY_MS       = 400;   // lets the REBOOT ACK leave first

// -- State byte values: the protocol's (generated header), one list for every layer --
constexpr uint8_t STATE_IDLE      = arrow::v3::State::IDLE;       // green solid + blue 1 Hz
constexpr uint8_t STATE_ARMED     = arrow::v3::State::ARMED;      // red 1 Hz blink
constexpr uint8_t STATE_COUNTDOWN = arrow::v3::State::COUNTDOWN;  // red 2 Hz blink
constexpr uint8_t STATE_WARNING   = arrow::v3::State::WARNING;    // red solid + buzzer
constexpr uint8_t STATE_FIRING    = arrow::v3::State::FIRING;     // all off (radio quiet too)
constexpr uint8_t STATE_POSTBURN  = arrow::v3::State::POSTBURN;   // blue solid
constexpr uint8_t STATE_WAIT_LINK = arrow::v3::State::WAIT_LINK;  // blue blink every 2 s
constexpr uint8_t STATE_INIT      = arrow::v3::State::INIT;       // blue 4 Hz blink
constexpr uint8_t STATE_FAULT     = arrow::v3::State::FAULT;      // red 4 Hz blink

// -- Continuity byte values (PyroSense::continuity(); see CONT_GOOD_RATIO) ----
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
// REF_ALM: VREF (REFP - REFN) below ~0.4 V (datasheet 9.3.8.4). On PCB rev A the reference
// is AIN0/AIN1, joined on the board to +5VA and GND (net ties NT1/NT2) — the same rail as
// AVDD — so it still needs the analog supply itself to collapse, and a healthy stand ALWAYS
// reads 0. A non-zero count means the status byte is misaligned (framing), +5VA collapsed,
// or the REF_P/REF_N traces are open. It does NOT detect excitation sag or a broken
// excitation wire at the cell: the reference is taken at the board, not at the bridge.
constexpr uint8_t STATUS_REF_ALM  = 0x10;
constexpr uint8_t STATUS_PGAL_ALM = 0x08;  // a PGA output within 0.2 V of AVSS
constexpr uint8_t STATUS_PGAH_ALM = 0x04;  // a PGA output within 0.2 V of AVDD
constexpr uint8_t STATUS_PGAD_ALM = 0x02;  // PGA differential output beyond +/-105% FS
constexpr uint8_t STATUS_RESET    = 0x01;  // ADC reset since configure() cleared POWER.RESET

// PGA alarms. At gain 32 the cell's full output (2 mV/V x 5.0 V = 10 mV) is 6.4% of the
// +/-156 mV ADC range, so a load — even a gross overload — cannot trip these. They mean an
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
// Reset value 11h: bit4 RESET (reset indicator, cleared by writing 0), bit1 VBIAS (AINCOM
// level shift), bit0 INTREF (internal 2.5 V reference, on by default). 0x01 clears RESET
// and keeps INTREF on, so STATUS bit 0 afterwards means "the ADC reset since configure()"
// instead of "always 1".
//
// INTREF is not the conversion reference (that is AIN0/AIN1), but PCB rev A ties AINCOM to
// REFOUT, so INTREF must stay ON to hold AINCOM at 2.5 V instead of floating. VBIAS must
// stay OFF, or it would drive AINCOM against REFOUT.
constexpr uint8_t POWER_INTREF_BIT = 0x01;
constexpr uint8_t POWER_VBIAS_BIT  = 0x02;
constexpr uint8_t ADS_POWER_VALUE  = POWER_INTREF_BIT;
static_assert((ADS_POWER_VALUE & POWER_INTREF_BIT) != 0,
              "INTREF must stay on: REFOUT biases AINCOM on PCB rev A");
static_assert((ADS_POWER_VALUE & POWER_VBIAS_BIT) == 0,
              "VBIAS must stay off: AINCOM is already driven by REFOUT");

// -- ADS1262 IDACMUX register (0Dh) ----------------------------------------
// Each 4-bit field: 1011 = no connection (reset BBh). 1100-1111 are RESERVED codes, so the
// 0xFF this firmware used to write was out of spec. Harmless with IDACMAG = 0, but wrong.
constexpr uint8_t IDACMUX_NO_CONNECTION = 0xBB;

// -- ADS1262 input multiplexer (INPMUX 06h: MUXP bits[7:4], MUXN bits[3:0]) ----
constexpr uint8_t AIN0 = 0x0, AIN1 = 0x1, AIN2 = 0x2, AIN3 = 0x3, AIN4 = 0x4,
                  AIN5 = 0x5, AIN6 = 0x6, AIN7 = 0x7, AIN8 = 0x8, AIN9 = 0x9;

// -- Load cell channel ADC config ------------------------------------------
// J2 SIG+ / SIG- through the 10k/2.2nF/220pF filter (R30/R31, C30-C32) to AIN2/AIN3.
// AIN0/AIN1 are the reference, so they must never be selected as a signal input.
//
// Polarity. Everything downstream assumes the raw counts RISE with thrust: the app's
// known-mass fit refuses a falling slope, SET_CALIB refuses a scale <= 0, and the
// decoder and analysis look for a positive burn. Which way the bridge swings depends on
// the cell's wire colours and on which way the motor loads it, so set this to match the
// rig, never by negating the scale.
//
// true from 2026-12-13: on PCB rev A in the stand, with the cell wired to J2 as its
// silkscreen says (3:S+ 4:S-) and the board checked (J2.3 -> R30 -> AIN2, J2.4 -> R31 ->
// AIN3), a load read NEGATIVE. The wiring is right by the Rudrra RSL 301 datasheet
// (rudrra.com S-Beam-Load-Cell.pdf): Red +Input -> J2.1 +5VA, Black -Input -> J2.2 GND,
// Green +Output -> J2.3 S+, White -Output -> J2.4 S-. The datasheet gives no output sign,
// but Rudrra calibrates its S-types in tension and an S-beam conventionally reads positive
// in tension, so a motor pushing on it (compression) reads negative, which is what the
// bench showed. Swapping MUXP/MUXN inverts the ADC's input, exactly like
// swapping the S+/S- wires at J2: same gain, same noise, and the calibration magnitude
// (2.1275e-5 N/count) carries over. The sidecar's ads_inpmux records which way a capture
// was taken (0x23 normal, 0x32 inverted).
//
// Check after any rewiring or remounting: press on the cell in the thrust direction and
// the app's force must go UP (bench procedure P4).
constexpr bool    LOADCELL_INVERTED = true;
constexpr uint8_t LOADCELL_MUXP = LOADCELL_INVERTED ? AIN3 : AIN2;  // (+)
constexpr uint8_t LOADCELL_MUXN = LOADCELL_INVERTED ? AIN2 : AIN3;  // (-)
static_assert((LOADCELL_MUXP == AIN2 && LOADCELL_MUXN == AIN3) ||
              (LOADCELL_MUXP == AIN3 && LOADCELL_MUXN == AIN2),
              "the load cell is AIN2/AIN3 (LC_P_F/LC_N_F) on PCB rev A, in either order");

// REFMUX (0Fh): RMUXP bits[5:3], RMUXN bits[2:0]; 001 selects AIN0 / AIN1 (datasheet
// Table 50). 0x09 = external reference on AIN0(+)/AIN1(-), which PCB rev A wires to the
// +5VA excitation rail and GND with 100 nF (C27) across them — the arrangement datasheet
// 9.3.8 recommends for bridges. Before the PCB this was 0x24 (AVDD/AVSS inside the chip).
constexpr uint8_t REFMUX_EXT_AIN0_AIN1 = (0x1 << 3) | 0x1;
constexpr uint8_t LOADCELL_REFMUX      = REFMUX_EXT_AIN0_AIN1;
static_assert(LOADCELL_REFMUX == 0x09, "REFMUX field packing");

// -- Auxiliary channels: WIRED ON THE PCB, NOT SAMPLED YET ------------------------
// The ADS1262 has one ADC, so reading any of these means re-pointing INPMUX away from the
// load cell and waiting out the sinc4 settling (~1 ms) on every switch, which would break
// the continuous 4800 SPS load-cell stream. Nothing below is written to the chip yet; it
// records how each input is wired so that sampling them later is a scheduling change only.
// All three share the AIN0/AIN1 reference with the load cell, so all are ratiometric.
//
// Strain bridge J3 (same pinout as J2): a bridge like the load cell, PGA gain 32.
constexpr uint8_t STRAIN_MUXP      = AIN4;    // [SG_P_F]
constexpr uint8_t STRAIN_MUXN      = AIN5;    // [SG_N_F]
constexpr uint8_t STRAIN_GAIN_CODE = GAIN_32;
// Pressure transducer J4: 0.5-4.5 V ratiometric output on +5VA. The negative input is the
// sensor's own ground return at 0 V, below the PGA's AVSS + 0.3 V input floor, so the PGA
// must be bypassed (MODE2 bit 7), which makes the range +-VREF at unity gain.
constexpr uint8_t PRESSURE_MUXP    = AIN6;    // [PT_P_F] signal
constexpr uint8_t PRESSURE_MUXN    = AIN7;    // [PT_N_F] return (NT3 to GND)
constexpr bool    PRESSURE_PGA_BYPASS = true;
// NTC J5: R36 (10k 1%) from +5VA to the NTC, NTC to GND. AIN8 is the NTC's top, AIN9 its
// return, so counts/2^31 = R_ntc / (R_ntc + NTC_TOP_OHMS). PGA bypassed (input near 0 V).
constexpr uint8_t NTC_MUXP         = AIN8;    // [NTC_P_F]
constexpr uint8_t NTC_MUXN         = AIN9;    // [NTC_N_F]
constexpr bool    NTC_PGA_BYPASS   = true;
constexpr float   NTC_TOP_OHMS     = 10000.0f;
constexpr uint8_t MODE2_PGA_BYPASS = 0x80;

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
