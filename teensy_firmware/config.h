#pragma once
// config.h — All constants for Teensy 4.1 + ESP32-CAM target.
// Mirrors pico_firmware_arduino/config.h for all protocol/safety/ADC constants.
// Only the pin block and comms constants differ.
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
//   Pin 14: Serial3 TX → ESP32-CAM GPIO 14 (UART2 RX, 921600 baud)
//   Pin 15: Serial3 RX ← ESP32-CAM GPIO 15 (UART2 TX)
//   Pin 16: BT_CONN_PIN      (HIGH when BT client connected; 10kΩ pull-down to GND)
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
constexpr uint8_t LED_RED_PIN     = 3;   // ARM status LED
constexpr uint8_t LED_GREEN_PIN   = 4;   // SAFE status LED
constexpr uint8_t LED_BLUE_PIN    = 5;   // WiFi connected LED
constexpr uint8_t BUZZER_PIN      = 2;   // Passive piezo buzzer

// ── UART to ESP32-CAM BT bridge (Serial3: TX=pin14, RX=pin15) ────────────
// No pin constants needed — Serial3 is hardwired to Teensy pins 14/15.
constexpr uint32_t UART_ESP32_BAUD = 921600;  // Must match esp32_wifi_bridge firmware

// ── BT connection status from ESP32-CAM ───────────────────────────────────
// HIGH = desktop BT client connected; LOW = disconnected.
// Add 10kΩ pull-down to GND so pin reads LOW if ESP32-CAM is unpowered.
constexpr uint8_t BT_CONN_PIN     = 16;

// ── ADS1262 Configuration ──────────────────────────────────────────────────
constexpr uint32_t ADS_SPI_BAUDRATE  = 2000000;  // 2 MHz
constexpr float    ADS_VREF_V        = 2.5f;      // Internal reference voltage (V)
constexpr uint8_t  ADS_PGA_GAIN      = 32;        // PGA gain setting (x32)
constexpr uint16_t ADS_DATA_RATE_SPS = 7200;      // Default operational data rate

// ── Load Cell ──────────────────────────────────────────────────────────────
constexpr uint16_t LOADCELL_CAPACITY_KG    = 300;
constexpr float    LOADCELL_SENSITIVITY_MV = 2.000f;  // mV/V output at full scale
constexpr float    LOADCELL_EXCITATION_V   = 5.0f;    // Excitation voltage
constexpr float    LOADCELL_FULLSCALE_MV   = LOADCELL_SENSITIVITY_MV * LOADCELL_EXCITATION_V; // 6.6 mV

// ── Safety Defaults ────────────────────────────────────────────────────────
constexpr uint16_t DEFAULT_ARM_WINDOW_S    = 30;    // Auto-disarm after 30s
constexpr uint16_t DEFAULT_FIRE_PULSE_MS   = 2000;  // MOSFET on-time in ms
constexpr uint8_t  WATCHDOG_TIMEOUT_S      = 8;     // Hardware WDT timeout
constexpr uint8_t  BT_DROPOUT_DISARM_S     = 5;     // Soft watchdog: disarm if BT silent 3s

// ── Continuity ADC Thresholds (12-bit, 3.3V ref) ──────────────────────────
// Call analogReadResolution(12) in setup() so these apply directly.
constexpr uint16_t CONTINUITY_OPEN_MIN  = 3800;  // > this = OPEN (no igniter)
constexpr uint16_t CONTINUITY_GOOD_MIN  = 124;   // 124–620 = GOOD continuity
constexpr uint16_t CONTINUITY_GOOD_MAX  = 620;
constexpr uint16_t CONTINUITY_SHORT_MAX = 62;    // < this = SHORT circuit

// ── WiFi / Comms ───────────────────────────────────────────────────────────
// WIFI_SSID and WIFI_TCP_PORT are set in esp32_wifi_bridge/esp32_wifi_bridge.ino.
// Defined here for documentation / cross-reference only.
constexpr char     WIFI_AP_SSID[]      = "ARROW-TestStand";
constexpr uint16_t WIFI_TCP_PORT       = 8888;
constexpr uint8_t  PACKET_START_BYTE   = 0xAA;
constexpr uint16_t QUEUE_DEPTH         = 512;

// ── Packet Types ───────────────────────────────────────────────────────────
constexpr uint8_t PKT_DATA        = 0x01;  // Teensy → PC: timestamped ADC sample
constexpr uint8_t PKT_STATUS      = 0x02;  // Teensy → PC: heartbeat (every 500ms)
constexpr uint8_t CMD_TARE        = 0x10;  // PC → Teensy: zero the load cell
constexpr uint8_t CMD_ARM         = 0x11;  // PC → Teensy: enter armed state
constexpr uint8_t CMD_FIRE        = 0x12;  // PC → Teensy: fire igniter
constexpr uint8_t CMD_DISARM      = 0x13;  // PC → Teensy: return to idle
constexpr uint8_t CMD_SET_RATE    = 0x14;  // PC → Teensy: change SPS
constexpr uint8_t CMD_SET_CALIB   = 0x15;  // PC → Teensy: upload offset + scale
constexpr uint8_t CMD_GET_CALIB   = 0x16;  // PC → Teensy: request stored calibration
constexpr uint8_t PKT_CALIB_RESP  = 0x17;  // Teensy → PC: calibration values response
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
// Wiring: hoop bridge → AIN6(+)/AIN8(−).
// Both channels use ratiometric reference so V_ref = V_exc cancels in formula.
constexpr uint8_t STRAIN_MUXP      = 0x06;   // AIN6 (+)
constexpr uint8_t STRAIN_MUXN      = 0x08;   // AIN8 (−)
constexpr uint8_t STRAIN_GAIN_CODE = GAIN_32; // Same gain as load cell

// ── Thermistor channel ADC config ─────────────────────────────────────────
// NTC voltage divider: 3.3V → R_fixed → AIN4 → NTC → AINCOM (GND)
// Ratiometric reference (AVDD/AGND) so V_ratio = V_AIN4/V_supply = counts/2^31
// R_therm = R_fixed * ratio / (1 - ratio), then Beta equation → °C.
constexpr uint8_t THERM_MUXP      = 0x04;  // AIN4  — thermistor divider mid-point
constexpr uint8_t THERM_MUXN      = 0x0A;  // AINCOM — analog common ground
constexpr uint8_t THERM_GAIN_CODE = GAIN_1; // Unity gain (0-Vsupply range)
// REFMUX = 0x24: RMUXP=AVDD (bits[5:3]=100), RMUXN=AGND (bits[2:0]=100)
constexpr uint8_t THERM_REFMUX    = 0x24;

// ── Per-channel reference ─────────────────────────────────────────────────
constexpr uint8_t LOADCELL_REFMUX = 0x00;  // REFP0/REFN0 ratiometric (REFMUX=0x00 per datasheet)
constexpr uint8_t STRAIN_REFMUX   = 0x00;  // REFP0/REFN0 ratiometric — V_ref = V_exc cancels

// ── Strain gauge physical constants ──────────────────────────────────────
// Adjust GF and material constants to match your gauge spec sheet.
constexpr float STRAIN_GAUGE_FACTOR = 2.0f;   // Gauge Factor of 120Ω foil gauges
constexpr float STRAIN_POISSON_NU   = 0.33f;  // Poisson's ratio (Aluminum)
constexpr float STRAIN_E_MODULUS_PA = 69e9f;  // Young's modulus in Pa (Aluminum)

// ── Vessel geometry (measure at the gauge bonding location) ───────────────
constexpr float VESSEL_INNER_RADIUS_M   = 0.0315f;  // 31.5 mm inner radius
constexpr float VESSEL_WALL_THICKNESS_M = 0.002f;   // 2 mm wall thickness

// ── Precomputed scale: offset-corrected ADC counts → chamber pressure (Pa) ─
// Full Wheatstone bridge (2 hoop + 2 Poisson): V_out/V_exc = GF·ε·(1+ν)/2
// Ratiometric ADC: V_out/V_exc = counts/(2^31·GAIN)
// Thin-walled cylinder: P = ε·E·t / (r·(1-ν/2))
// Combined: P = counts · STRAIN_COUNTS_TO_PA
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

// ── Physical clip range (raw ADC counts post-offset) ──────────────────────
constexpr int32_t LOADCELL_CLIP_MIN = INT32_MIN;
constexpr int32_t LOADCELL_CLIP_MAX = INT32_MAX;
constexpr int32_t STRAIN_CLIP_MIN   = 0;          // Pressure is non-negative
constexpr int32_t STRAIN_CLIP_MAX   = INT32_MAX;

// ── MLX90614 Non-contact IR Temperature Sensor ────────────────────────────
// I2C via Wire (I2C0). Pins 18 (SDA) and 19 (SCL) are the default Teensy 4.1
// Wire bus. MOSFETs have moved to pins 22/23, so Wire is now free.
constexpr uint8_t  MLX_SDA_PIN      = 18;  // Wire SDA (Teensy 4.1 default)
constexpr uint8_t  MLX_SCL_PIN      = 19;  // Wire SCL (Teensy 4.1 default)
constexpr uint8_t  MLX90614_ADDR    = 0x5A;  // Default I2C address

// ── NTC Thermistor (10kΩ NTC + 10kΩ divider to 3.3V, read by ADS1262 AIN4) ─
// Circuit: 3.3V → R_fixed(10kΩ) → AIN4 → NTC(10kΩ@25°C) → GND (AINCOM)
// Sampled by ADS1262 CH_THERMISTOR; converted to °C via Beta equation in sampler.cpp.
constexpr float    THERM_R_FIXED    = 10000.0f; // Fixed resistor (Ω)
constexpr float    THERM_R0         = 10000.0f; // Thermistor resistance at T0 (Ω)
constexpr float    THERM_T0_K       = 298.15f;  // Reference temp (25°C in K)
constexpr float    THERM_BETA       = 3950.0f;  // Beta coefficient — verify against your datasheet

// ── Thermal sensor polling ─────────────────────────────────────────────────
constexpr uint16_t THERMAL_INTERVAL_MS = 250;  // Read temps at 4 Hz

// ── PKT_THERMAL ───────────────────────────────────────────────────────────
constexpr uint8_t PKT_THERMAL = 0x03;  // Teensy → PC: [obj_c:f32][amb_c:f32][therm_c:f32]

// ── Desktop App constants (for reference) ─────────────────────────────────
constexpr float BURN_THRESHOLD_PCT = 0.02f;  // 2% of peak
