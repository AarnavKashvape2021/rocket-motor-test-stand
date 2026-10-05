#pragma once
// config.h — All constants, mirroring pico_firmware/config.py exactly.
// Target: Raspberry Pi Pico 2W (RP2350) with Earle Philhower arduino-pico core.
//
// ==============================================================================
// ALL PIN ASSIGNMENTS IN ONE PLACE
// ==============================================================================
// This is the ONLY file where pin numbers should be defined.
// All C++ modules include this header and reference pins via these constants.
//
// Raspberry Pi Pico 2W physical pin assignments:
//   GPIO  0: SPI_MISO_PIN   (ADS1262 DOUT/DRDY)
//   GPIO  1: SPI_CS_PIN     (ADS1262 Chip Select)
//   GPIO  2: SPI_SCK_PIN    (ADS1262 Serial Clock)
//   GPIO  3: SPI_MOSI_PIN   (ADS1262 Serial Data In)
//   GPIO  4: ADS_START_PIN  (ADS1262 START/SYNC)
//   GPIO  5: ADS_RESET_PIN  (ADS1262 RESET, active LOW)
//   GPIO  6: ADS_DRDY_PIN   (ADS1262 Data Ready interrupt)
//   GPIO  7: MOSFET_GATE_PIN (Ignition control, HIGH = fire, LOW = safe)
//   GPIO  8: SD_MISO_PIN    (SD card SPI1 MISO)
//   GPIO  9: SD_CS_PIN      (SD card SPI1 Chip Select)
//   GPIO 10: SD_SCK_PIN     (SD card SPI1 Clock)
//   GPIO 11: SD_MOSI_PIN    (SD card SPI1 MOSI)
//   GPIO 14: LED_RED_PIN    (ARM status indicator)
//   GPIO 15: LED_GREEN_PIN  (SAFE status indicator)
//   GPIO 16: LED_BLUE_PIN   (Bluetooth connected indicator)
//   GPIO 17: BUZZER_PIN     (Audio feedback)
//   GPIO 26: CONTINUITY_PIN (ADC0 — sense igniter continuity)
//
// TO CHANGE A PIN: Edit the constexpr below, then rebuild.
// ==============================================================================

#ifndef ARDUINO_RASPBERRY_PI_PICO_2W
#  error "This firmware requires the 'Raspberry Pi Pico 2W' board (Earle Philhower core). BT Classic SPP is only available on the Pico 2W."
#endif

#include <Arduino.h>
#include <stdint.h>
#include <climits>

// ── SPI Bus Pins (ADS1262 data acquisition) ────────────────────────────────
constexpr uint8_t SPI_MISO_PIN    = 0;   // ADS1262 DOUT/DRDY
constexpr uint8_t SPI_CS_PIN      = 1;   // ADS1262 CS (active LOW)
constexpr uint8_t SPI_SCK_PIN     = 2;   // ADS1262 SCLK
constexpr uint8_t SPI_MOSI_PIN    = 3;   // ADS1262 DIN

// ── ADS1262 Control Pins ───────────────────────────────────────────────────
constexpr uint8_t ADS_START_PIN   = 4;   // ADS1262 START/SYNC
constexpr uint8_t ADS_RESET_PIN   = 5;   // ADS1262 RESET (active LOW)
constexpr uint8_t ADS_DRDY_PIN    = 6;   // ADS1262 DRDY interrupt line

// ── Ignition & Continuity ──────────────────────────────────────────────────
constexpr uint8_t MOSFET_GATE_PIN = 7;   // Ignition MOSFET gate (HIGH = fire, default LOW = SAFE)
constexpr uint8_t CONTINUITY_PIN  = 26;  // ADC0 — voltage divider sense point

// ── Status Indicators ──────────────────────────────────────────────────────
constexpr uint8_t LED_RED_PIN     = 14;  // ARM status LED
constexpr uint8_t LED_GREEN_PIN   = 15;  // SAFE status LED
constexpr uint8_t LED_BLUE_PIN    = 16;  // Bluetooth connected LED
constexpr uint8_t BUZZER_PIN      = 17;  // Passive piezo buzzer

// ── ADS1262 Configuration ──────────────────────────────────────────────────
constexpr uint32_t ADS_SPI_BAUDRATE  = 2000000;  // 2 MHz
constexpr float    ADS_VREF_V        = 2.5f;      // Internal reference voltage (V)
constexpr uint8_t  ADS_PGA_GAIN      = 32;        // PGA gain setting (x32)
constexpr uint16_t ADS_DATA_RATE_SPS = 7200;      // Default operational data rate

// ── Load Cell ──────────────────────────────────────────────────────────────
constexpr uint16_t LOADCELL_CAPACITY_KG    = 300;
constexpr float    LOADCELL_SENSITIVITY_MV = 2.000f;  // mV/V output at full scale
constexpr float    LOADCELL_EXCITATION_V   = 3.3f;    // Excitation voltage
constexpr float    LOADCELL_FULLSCALE_MV   = LOADCELL_SENSITIVITY_MV * LOADCELL_EXCITATION_V; // 6.6 mV

// ── Safety Defaults ────────────────────────────────────────────────────────
constexpr uint16_t DEFAULT_ARM_WINDOW_S    = 30;    // Auto-disarm after 30s
constexpr uint16_t DEFAULT_FIRE_PULSE_MS   = 2000;  // MOSFET on-time in ms
constexpr uint8_t  WATCHDOG_TIMEOUT_S      = 8;     // Hardware WDT timeout
constexpr uint8_t  BT_DROPOUT_DISARM_S     = 3;     // Soft watchdog: disarm if BT silent 3s

// ── Continuity ADC Thresholds (12-bit, 3.3V ref) ──────────────────────────
// Call analogReadResolution(12) in setup() so these apply directly.
constexpr uint16_t CONTINUITY_OPEN_MIN  = 3800;  // > this = OPEN (no igniter)
constexpr uint16_t CONTINUITY_GOOD_MIN  = 124;   // 124–620 = GOOD continuity
constexpr uint16_t CONTINUITY_GOOD_MAX  = 620;
constexpr uint16_t CONTINUITY_SHORT_MAX = 62;    // < this = SHORT circuit

// ── BT / Comms ─────────────────────────────────────────────────────────────
constexpr char     BT_DEVICE_NAME[]    = "ARROW-TestStand";
constexpr uint8_t  PACKET_START_BYTE   = 0xAA;
constexpr uint16_t QUEUE_DEPTH         = 512;

// ── Packet Types ───────────────────────────────────────────────────────────
constexpr uint8_t PKT_DATA        = 0x01;  // Pico → PC: timestamped ADC sample
constexpr uint8_t PKT_STATUS      = 0x02;  // Pico → PC: heartbeat (every 500ms)
constexpr uint8_t CMD_TARE        = 0x10;  // PC → Pico: zero the load cell
constexpr uint8_t CMD_ARM         = 0x11;  // PC → Pico: enter armed state
constexpr uint8_t CMD_FIRE        = 0x12;  // PC → Pico: fire igniter
constexpr uint8_t CMD_DISARM      = 0x13;  // PC → Pico: return to idle
constexpr uint8_t CMD_SET_RATE    = 0x14;  // PC → Pico: change SPS
constexpr uint8_t CMD_SET_CALIB   = 0x15;  // PC → Pico: upload offset + scale
constexpr uint8_t CMD_GET_CALIB   = 0x16;  // PC → Pico: request stored calibration
constexpr uint8_t PKT_CALIB_RESP  = 0x17;  // Pico → PC: calibration values response
constexpr uint8_t PKT_ACK         = 0xFF;  // Both directions: acknowledge a command

// ── ACK result codes ───────────────────────────────────────────────────────
constexpr uint8_t ACK_OK       = 0;
constexpr uint8_t ACK_REJECTED = 1;
constexpr uint8_t ACK_ERROR    = 2;

// ── State byte values ──────────────────────────────────────────────────────
constexpr uint8_t STATE_IDLE     = 0x00;
constexpr uint8_t STATE_ARMED    = 0x01;
constexpr uint8_t STATE_FIRING   = 0x02;
constexpr uint8_t STATE_COOLDOWN = 0x03;
constexpr uint8_t STATE_FAULT    = 0xFF;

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
constexpr uint8_t GAIN_32 = 0x05;  // Use — load cell FS = 6.6 mV, range ±78 mV at gain 32

// ── ADS1262 INTERFACE register values ─────────────────────────────────────
// Bits [2:1] = CRC mode:  00=disabled, 01=CHK(1 byte sum), 10=CRC-16 (2 bytes)
// Bit [3]    = STATUS byte enable
// INTERFACE_CRC_ENABLED = 0x04 → bits[2:1]=10 → CRC-16 enabled, no STATUS byte
// RDATA1 response with this setting: DATA(4 bytes, big-endian) + CRC_H + CRC_L = 6 bytes
constexpr uint8_t INTERFACE_CRC_DISABLED    = 0x00;
constexpr uint8_t INTERFACE_CRC_ENABLED     = 0x04;
constexpr uint8_t INTERFACE_STATUS_AND_CRC  = 0x0C;  // STATUS(bit3) + CRC-16(bits[2:1])

// ── SPS Code Map ───────────────────────────────────────────────────────────
struct SpsEntry { uint8_t drCode; uint16_t sps; };
constexpr SpsEntry SPS_CODE_MAP[4] = {
    {DR_400,   400},
    {DR_1200,  1200},
    {DR_7200,  7200},
    {DR_14400, 14400},
};
constexpr uint8_t SPS_CODE_COUNT = 4;

// ── SD Card (SPI1) ────────────────────────────────────────────────────────
constexpr uint8_t SD_SCK_PIN    = 10;
constexpr uint8_t SD_MOSI_PIN   = 11;
constexpr uint8_t SD_MISO_PIN   = 8;
constexpr uint8_t SD_CS_PIN     = 9;

// ── Channel indices ───────────────────────────────────────────────────────
constexpr uint8_t CH_LOADCELL = 0;
constexpr uint8_t CH_PRESSURE = 1;

// ── Pressure channel ADC config ───────────────────────────────────────────
constexpr uint8_t PRESSURE_MUXP      = 0x02;   // AIN2
constexpr uint8_t PRESSURE_MUXN      = 0x0A;   // AINCOM
constexpr uint8_t PRESSURE_GAIN_CODE = GAIN_1;  // 0x00

// ── Per-channel reference ─────────────────────────────────────────────────
constexpr uint8_t LOADCELL_REFMUX = 0x01;  // REFP0/REFN0 ratiometric
constexpr uint8_t PRESSURE_REFMUX = 0x00;  // Internal 2.5V

// ── Sampler / filter parameters ───────────────────────────────────────────
constexpr uint16_t SD_FLUSH_INTERVAL  = 500;
constexpr uint8_t  MEDIAN_WINDOW      = 5;
constexpr uint8_t  DRDY_TIMEOUT_MS    = 5;
constexpr float    LOADCELL_LPF_HZ    = 100.0f;
constexpr float    PRESSURE_LPF_HZ    = 50.0f;
constexpr uint16_t ZERO_SAMPLE_COUNT  = 200;

// ── Physical clip range (raw ADC counts post-offset) ──────────────────────
constexpr int32_t LOADCELL_CLIP_MIN = INT32_MIN;
constexpr int32_t LOADCELL_CLIP_MAX = INT32_MAX;
constexpr int32_t PRESSURE_CLIP_MIN = 0;
constexpr int32_t PRESSURE_CLIP_MAX = INT32_MAX;

// ── Desktop App constants (for reference) ─────────────────────────────────
constexpr float BURN_THRESHOLD_PCT = 0.02f;  // 2% of peak
