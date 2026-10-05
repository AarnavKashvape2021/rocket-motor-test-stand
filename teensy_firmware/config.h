#pragma once
// config.h — All constants for Teensy 4.1 standalone target.
//
// ==============================================================================
// ALL PIN ASSIGNMENTS IN ONE PLACE
// ==============================================================================
// This is the ONLY file where pin numbers should be defined.
//
// Teensy 4.1 pin assignments:
//   Pin 11: SPI_MOSI_PIN     (ADS1262 DIN)        — default SPI bus MOSI
//   Pin 12: SPI_MISO_PIN     (ADS1262 DOUT)       — default SPI bus MISO
//   Pin 13: SPI_SCK_PIN      (ADS1262 SCLK)       — default SPI bus SCK
//   Pin 10: SPI_CS_PIN       (ADS1262 CS)         — GPIO CS, active LOW
//   Pin 25: ADS_START_PIN    (ADS1262 START/SYNC)
//   Pin 26: ADS_RESET_PIN    (ADS1262 RESET, active LOW)
//   Pin 24: ADS_DRDY_PIN     (ADS1262 DRDY interrupt, FALLING)
//   Pin 23: MOSFET_GATE_PIN  (Pyro ch1, HIGH=fire; 10kΩ pull-down on PCB)
//   Pin 22: MOSFET_GATE_PIN_2(Pyro ch2, fired simultaneously with ch1)
//   Pin A0: CONTINUITY_PIN   (reserved; bypassed in firmware)
//   Pin  2: BUZZER_PIN       (tone() supported on Teensy)
//   Pin  3: LED_RED_PIN
//   Pin  4: LED_GREEN_PIN
//   Pin  5: LED_BLUE_PIN
//   Pin  7: BUTTON_PIN       (fire trigger; INPUT_PULLUP, active LOW — button to GND)
//   Pin 18: MLX90614 SDA     (Wire / I2C0 SDA — default Teensy 4.1 Wire bus)
//   Pin 19: MLX90614 SCL     (Wire / I2C0 SCL — default Teensy 4.1 Wire bus)
//   AIN0: Load cell (+) input to ADS1262
//   AIN2: Load cell (−) input to ADS1262
//   AIN4: NTC thermistor divider output (3.3V → R_fixed → AIN4 → NTC → GND)
//   AIN6: Strain gauge (+)
//   AIN8: Strain gauge (−)
//   SD:   Built-in SDIO slot — no SPI wiring needed; SdFat SDIO mode
//
// TO CHANGE A PIN: Edit the constexpr below, then rebuild.
// ==============================================================================

#ifndef ARDUINO_TEENSY41
#  error "This firmware requires the Teensy 4.1 board (Teensyduino). Select 'Teensy 4.1' in Tools > Board."
#endif

#include <Arduino.h>
#include <stdint.h>
#include <climits>

// ── SPI Bus Pins (ADS1262 data acquisition) ────────────────────────────────
constexpr uint8_t SPI_MOSI_PIN    = 11;  // ADS1262 DIN  — default Teensy SPI MOSI
constexpr uint8_t SPI_MISO_PIN    = 12;  // ADS1262 DOUT — default Teensy SPI MISO
constexpr uint8_t SPI_SCK_PIN     = 13;  // ADS1262 SCLK — default Teensy SPI SCK
constexpr uint8_t SPI_CS_PIN      = 10;  // ADS1262 CS (active LOW)

// ── ADS1262 Control Pins ───────────────────────────────────────────────────
constexpr uint8_t ADS_START_PIN   = 25;   // ADS1262 START/SYNC
constexpr uint8_t ADS_RESET_PIN   = 26;   // ADS1262 RESET (active LOW)
constexpr uint8_t ADS_DRDY_PIN    = 24;   // ADS1262 DRDY interrupt line

// ── Ignition & Continuity ──────────────────────────────────────────────────
constexpr uint8_t MOSFET_GATE_PIN  = 23;  // Pyro channel 1 gate (HIGH = fire, default LOW = SAFE)
constexpr uint8_t MOSFET_GATE_PIN_2 = 22; // Pyro channel 2 gate (same timing, fired simultaneously)
constexpr uint8_t CONTINUITY_PIN   = A0; // Analog pin — reserved; continuity bypassed in firmware

// ── Status Indicators ──────────────────────────────────────────────────────
constexpr uint8_t LED_RED_PIN     = 3;   // Countdown / warning LED
constexpr uint8_t LED_GREEN_PIN   = 4;   // SAFE/IDLE status LED
constexpr uint8_t LED_BLUE_PIN    = 5;   // Unused in standalone mode
constexpr uint8_t BUZZER_PIN      = 2;   // Passive piezo buzzer

// ── Fire trigger button ────────────────────────────────────────────────────
// Wired INPUT_PULLUP, active LOW (connect button between pin 7 and GND).
// Press once to start countdown; press again to cancel (during countdown or warning).
constexpr uint8_t BUTTON_PIN      = 7;

// ── ADS1262 Configuration ──────────────────────────────────────────────────
constexpr uint32_t ADS_SPI_BAUDRATE  = 2000000;  // 2 MHz
constexpr float    ADS_VREF_V        = 5.22f;     // AVDD reference voltage (= VEX, ratiometric)
constexpr uint8_t  ADS_PGA_GAIN      = 32;        // PGA gain setting (x32)
constexpr uint16_t ADS_DATA_RATE_SPS = 7200;      // Default operational data rate

// ── Load Cell ──────────────────────────────────────────────────────────────
constexpr uint16_t LOADCELL_CAPACITY_KG    = 300;
constexpr float    LOADCELL_SENSITIVITY_MV = 2.000f;  // mV/V output at full scale
constexpr float    LOADCELL_EXCITATION_V   = 5.22f;   // Excitation voltage (VEX) — must match ADS_VREF_V (ratiometric)
constexpr float    LOADCELL_FULLSCALE_MV   = LOADCELL_SENSITIVITY_MV * LOADCELL_EXCITATION_V;

// ── Safety Defaults ────────────────────────────────────────────────────────
constexpr uint16_t DEFAULT_FIRE_PULSE_MS   = 2000;  // MOSFET on-time in ms
constexpr uint8_t  WATCHDOG_TIMEOUT_S      = 8;     // Hardware WDT timeout

// ── Countdown Sequence ─────────────────────────────────────────────────────
constexpr uint32_t COUNTDOWN_DURATION_S = 30;  // Total countdown length (seconds)
constexpr uint32_t WARNING_DURATION_S   = 5;   // Final warning phase (solid red + buzzer)

// ── Firing & Post-burn ─────────────────────────────────────────────────────
// FIRE_CAPTURE_DURATION_S: ADC burst window starting from MOSFET on.
//   Longer than MOSFET pulse to capture pre-ignition lag, full burn, and tail-off.
constexpr uint32_t FIRE_CAPTURE_DURATION_S = 7;   // seconds of high-rate burst data
constexpr uint32_t POSTBURN_DURATION_S     = 20;  // seconds of post-burn monitoring
// Log every POSTBURN_DECIMATE-th sample during post-burn (~200 SPS/channel from 2400 SPS/ch)
constexpr uint16_t POSTBURN_DECIMATE       = 12;

// ── Continuity ADC Thresholds (12-bit, 3.3V ref) ──────────────────────────
// Call analogReadResolution(12) in setup() so these apply directly.
constexpr uint16_t CONTINUITY_OPEN_MIN  = 3800;  // > this = OPEN (no igniter)
constexpr uint16_t CONTINUITY_GOOD_MIN  = 124;   // 124–620 = GOOD continuity
constexpr uint16_t CONTINUITY_GOOD_MAX  = 620;
constexpr uint16_t CONTINUITY_SHORT_MAX = 62;    // < this = SHORT circuit

// ── Wireless Comms (reference only — comms.h/esp32_bt_bridge kept for future use) ─
// Protocol constants preserved here so comms.h can be reactivated without changes.
constexpr uint8_t  PACKET_START_BYTE   = 0xAA;
constexpr uint16_t QUEUE_DEPTH         = 512;
constexpr char     WIFI_AP_SSID[]      = "ARROW-TestStand";
constexpr uint16_t WIFI_TCP_PORT       = 8888;
constexpr uint32_t UART_ESP32_BAUD     = 921600;  // Serial3 to ESP32-CAM (not active)
constexpr uint8_t  BT_CONN_PIN         = 16;      // ESP32-CAM connection signal (not active)

// ── Packet Types (protocol reference) ─────────────────────────────────────
constexpr uint8_t PKT_DATA        = 0x01;
constexpr uint8_t PKT_STATUS      = 0x02;
constexpr uint8_t PKT_THERMAL     = 0x03;
constexpr uint8_t CMD_TARE        = 0x10;
constexpr uint8_t CMD_ARM         = 0x11;
constexpr uint8_t CMD_FIRE        = 0x12;
constexpr uint8_t CMD_DISARM      = 0x13;
constexpr uint8_t CMD_SET_RATE    = 0x14;
constexpr uint8_t CMD_SET_CALIB   = 0x15;
constexpr uint8_t CMD_GET_CALIB   = 0x16;
constexpr uint8_t PKT_CALIB_RESP  = 0x17;
constexpr uint8_t PKT_ACK         = 0xFF;

// ── ACK result codes ───────────────────────────────────────────────────────
constexpr uint8_t ACK_OK       = 0;
constexpr uint8_t ACK_REJECTED = 1;
constexpr uint8_t ACK_ERROR    = 2;

// ── State byte values ──────────────────────────────────────────────────────
constexpr uint8_t STATE_IDLE      = 0x00;  // Waiting for button press; green solid + blue 1 Hz heartbeat
constexpr uint8_t STATE_COUNTDOWN = 0x01;  // 30 s countdown (first 25 s); red LED 2 Hz blink
constexpr uint8_t STATE_WARNING   = 0x02;  // Final 5 s; red LED solid, buzzer continuous
constexpr uint8_t STATE_FIRING    = 0x03;  // Burst capture; all LEDs off, buzzer off
constexpr uint8_t STATE_POSTBURN  = 0x04;  // Post-burn monitoring 20 s; blue solid

// ── Continuity byte values ─────────────────────────────────────────────────
constexpr uint8_t CONT_UNKNOWN = 0x00;
constexpr uint8_t CONT_GOOD    = 0x01;
constexpr uint8_t CONT_OPEN    = 0x02;
constexpr uint8_t CONT_SHORT   = 0x03;

// ── ADS1262 Register Addresses ─────────────────────────────────────────────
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

// ── ADS1262 SPI Commands ───────────────────────────────────────────────────
constexpr uint8_t ADS_CMD_NOP    = 0x00;
constexpr uint8_t ADS_CMD_RESET  = 0x06;
constexpr uint8_t ADS_CMD_START1 = 0x08;
constexpr uint8_t ADS_CMD_STOP1  = 0x0A;
constexpr uint8_t ADS_CMD_RDATA1 = 0x12;
constexpr uint8_t ADS_CMD_RREG     = 0x20;  // | (reg_addr & 0x1F)
constexpr uint8_t ADS_CMD_WREG     = 0x40;  // | (reg_addr & 0x1F)
constexpr uint8_t ADS_CMD_SFOCAL1  = 0x16;  // Self offset calibration (ADC1)

// ── ADS1262 DATA RATE codes (MODE2 bits [7:4]) ────────────────────────────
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
constexpr uint8_t DR_7200  = 0x0C;   // Default operational rate
constexpr uint8_t DR_14400 = 0x0D;
constexpr uint8_t DR_19200 = 0x0E;
constexpr uint8_t DR_38400 = 0x0F;

// ── ADS1262 PGA GAIN codes (MODE2 bits [2:0]) ─────────────────────────────
constexpr uint8_t GAIN_1  = 0x00;
constexpr uint8_t GAIN_2  = 0x01;
constexpr uint8_t GAIN_4  = 0x02;
constexpr uint8_t GAIN_8  = 0x03;
constexpr uint8_t GAIN_16 = 0x04;
constexpr uint8_t GAIN_32 = 0x05;

// ── ADS1262 INTERFACE register values ─────────────────────────────────────
constexpr uint8_t INTERFACE_CRC_DISABLED    = 0x00;
constexpr uint8_t INTERFACE_STATUS_ONLY     = 0x08;  // STATUS byte, no CRC (use this)
constexpr uint8_t INTERFACE_CRC_ENABLED     = 0x04;
constexpr uint8_t INTERFACE_STATUS_AND_CRC  = 0x0C;

// ── SPS Code Map ───────────────────────────────────────────────────────────
struct SpsEntry { uint8_t drCode; uint16_t sps; };
constexpr SpsEntry SPS_CODE_MAP[4] = {
    {DR_400,   400},
    {DR_1200,  1200},
    {DR_7200,  7200},
    {DR_14400, 14400},
};
constexpr uint8_t SPS_CODE_COUNT = 4;

// ── SD Card ────────────────────────────────────────────────────────────────
// Uses Teensy 4.1 built-in SDIO slot (4-bit). No SPI pin constants needed.
// SdFat: SdFs sd; sd.begin(SdioConfig(FIFO_SDIO));

// ── Channel indices ───────────────────────────────────────────────────────
constexpr uint8_t CH_LOADCELL   = 0;
constexpr uint8_t CH_STRAIN     = 1;  // Full Wheatstone bridge (4-gauge) — AIN6(+)/AIN7(−)
constexpr uint8_t CH_THERMISTOR = 2;  // NTC thermistor voltage divider — AIN4(+)/AINCOM(−)

// ── Load cell channel ADC config ─────────────────────────────────────────
constexpr uint8_t LOADCELL_MUXP = 0x00;  // AIN0 (+)
constexpr uint8_t LOADCELL_MUXN = 0x02;  // AIN2 (−)

// ── Strain gauge channel ADC config ──────────────────────────────────────
constexpr uint8_t STRAIN_MUXP      = 0x06;   // AIN6 (+)
constexpr uint8_t STRAIN_MUXN      = 0x08;   // AIN8 (−)
constexpr uint8_t STRAIN_GAIN_CODE = GAIN_32;

// ── Thermistor channel ADC config ─────────────────────────────────────────
constexpr uint8_t THERM_MUXP      = 0x04;  // AIN4  — thermistor divider mid-point
constexpr uint8_t THERM_MUXN      = 0x0A;  // AINCOM — analog common ground
constexpr uint8_t THERM_GAIN_CODE = GAIN_1;
constexpr uint8_t THERM_REFMUX    = 0x24;  // AVDD/AGND ratiometric

// ── Per-channel reference ─────────────────────────────────────────────────
// AVDD/AVSS (0x24) — ratiometric with VEX = 5.22V. Must match ADS_VREF_V/LOADCELL_EXCITATION_V.
// NOTE: 0x00 selects the ADS1262's INTERNAL 2.5V reference, which configure() never
// enables via the POWER register — using 0x00 here would mean converting against an
// invalid/unenabled reference, which plausibly explains erratic DRDY behavior.
constexpr uint8_t LOADCELL_REFMUX = 0x24;
constexpr uint8_t STRAIN_REFMUX   = 0x24;

// ── Strain gauge physical constants ──────────────────────────────────────
constexpr float STRAIN_GAUGE_FACTOR = 2.0f;
constexpr float STRAIN_POISSON_NU   = 0.33f;
constexpr float STRAIN_E_MODULUS_PA = 69e9f;

// ── Vessel geometry ───────────────────────────────────────────────────────
constexpr float VESSEL_INNER_RADIUS_M   = 0.0315f;
constexpr float VESSEL_WALL_THICKNESS_M = 0.002f;

// ── Precomputed ADC counts → chamber pressure (Pa) ────────────────────────
constexpr float GAIN_32_F = 32.0f;
constexpr float STRAIN_COUNTS_TO_PA =
    (2.0f * STRAIN_E_MODULUS_PA * VESSEL_WALL_THICKNESS_M) /
    (2147483648.0f * GAIN_32_F * STRAIN_GAUGE_FACTOR *
     (1.0f + STRAIN_POISSON_NU) * VESSEL_INNER_RADIUS_M *
     (1.0f - STRAIN_POISSON_NU / 2.0f));

// ── Sampler / filter parameters ───────────────────────────────────────────
constexpr uint16_t SD_FLUSH_INTERVAL  = 500;
constexpr uint8_t  MEDIAN_WINDOW      = 5;
constexpr uint8_t  DRDY_TIMEOUT_MS    = 5;
constexpr float    LOADCELL_LPF_HZ    = 100.0f;
constexpr float    STRAIN_LPF_HZ      = 50.0f;
constexpr uint16_t ZERO_SAMPLE_COUNT  = 200;

// A single DRDY timeout is usually transient jitter, not a hang — the ADS1262
// keeps converting on its own in continuous mode. Only force a full
// hardwareReset()+configure() after this many CONSECUTIVE misses, since the
// reset itself is a bigger disturbance than an occasional missed read and
// needs its own settle time (resetting on every miss caused a cascade where
// the reset's aftermath caused the next miss, which triggered another reset).
constexpr uint8_t  RESET_AFTER_N_TIMEOUTS = 5;

// ── Physical clip range (raw ADC counts post-offset) ──────────────────────
constexpr int32_t LOADCELL_CLIP_MIN = INT32_MIN;
constexpr int32_t LOADCELL_CLIP_MAX = INT32_MAX;
constexpr int32_t STRAIN_CLIP_MIN   = 0;
constexpr int32_t STRAIN_CLIP_MAX   = INT32_MAX;

// ── MLX90614 Non-contact IR Temperature Sensor ────────────────────────────
constexpr uint8_t  MLX_SDA_PIN      = 18;
constexpr uint8_t  MLX_SCL_PIN      = 19;
constexpr uint8_t  MLX90614_ADDR    = 0x5A;

// ── NTC Thermistor ─────────────────────────────────────────────────────────
constexpr float    THERM_R_FIXED    = 10000.0f;
constexpr float    THERM_R0         = 10000.0f;
constexpr float    THERM_T0_K       = 298.15f;
constexpr float    THERM_BETA       = 3950.0f;

// ── Thermal sensor polling ─────────────────────────────────────────────────
constexpr uint16_t THERMAL_INTERVAL_MS = 250;  // 4 Hz — MLX90614 (I2C, cheap to poll)

// NTC thermistor is on the ADS1262 (shared with load cell). Reading it requires
// a MUX+gain switch (GAIN_32 → GAIN_1) that fully pauses LC sampling for the
// duration of the call — see Sampler::readThermistorOnce(). This interval is
// measured from the END of one poll to the START of the next (see loop() in
// teensy_firmware.ino), so it's the guaranteed LC-only gap between polls.
constexpr uint32_t THERMISTOR_POLL_INTERVAL_MS = 1000;

// ── Desktop App constants (for reference) ─────────────────────────────────
constexpr float BURN_THRESHOLD_PCT = 0.02f;
