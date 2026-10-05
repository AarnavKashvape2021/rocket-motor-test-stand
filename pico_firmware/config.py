# config.py - ARROW Motor Test Stand Configuration
# ==============================================================================
# ALL PIN ASSIGNMENTS IN ONE PLACE
# ==============================================================================
# This is the ONLY file where pin numbers should be defined.
# All firmware modules import from here using: from config import *
#
# Raspberry Pi Pico 2W physical pin assignments:
#   GPIO  0: SPI_MISO   (ADS1262 DOUT/DRDY)
#   GPIO  1: SPI_CS     (ADS1262 Chip Select)
#   GPIO  2: SPI_SCK    (ADS1262 Serial Clock)
#   GPIO  3: SPI_MOSI   (ADS1262 Serial Data In)
#   GPIO  4: ADS_START  (ADS1262 START/SYNC)
#   GPIO  5: ADS_RESET  (ADS1262 RESET, active LOW)
#   GPIO  6: ADS_DRDY   (ADS1262 Data Ready interrupt)
#   GPIO  7: MOSFET     (Ignition control, HIGH = fire, LOW = safe)
#   GPIO  8: SD_MISO    (SD card SPI1 MISO)
#   GPIO  9: SD_CS      (SD card SPI1 Chip Select)
#   GPIO 10: SD_SCK     (SD card SPI1 Clock)
#   GPIO 11: SD_MOSI    (SD card SPI1 MOSI)
#   GPIO 14: LED_RED    (ARM status indicator)
#   GPIO 15: LED_GREEN  (SAFE status indicator)
#   GPIO 16: LED_BLUE   (Bluetooth connected indicator)
#   GPIO 17: BUZZER     (Audio feedback)
#   GPIO 26: CONTINUITY (ADC0 — sense igniter continuity)
#
# TO CHANGE A PIN: Edit the value below, then rebuild both firmware targets.
# ==============================================================================

# ── SPI Bus Pins (ADS1262 data acquisition) ────────────────────────────────
SPI_MISO        = 0    # ADS1262 DOUT/DRDY
SPI_CS          = 1    # ADS1262 CS (active LOW)
SPI_SCK         = 2    # ADS1262 SCLK
SPI_MOSI        = 3    # ADS1262 DIN

# ── ADS1262 Control Pins ───────────────────────────────────────────────────
ADS_START_PIN   = 4    # ADS1262 START/SYNC
ADS_RESET_PIN   = 5    # ADS1262 RESET (active LOW)
ADS_DRDY_PIN    = 6    # ADS1262 DRDY interrupt line

# ── Ignition & Continuity ──────────────────────────────────────────────────
MOSFET_GATE_PIN = 7    # Ignition MOSFET gate (HIGH = fire, default LOW = SAFE)
CONTINUITY_PIN  = 26   # ADC0 — voltage divider sense point

# ── SD Card (SPI1) ─────────────────────────────────────────────────────────
SD_SPI_ID       = 1
SD_SCK_PIN      = 10
SD_MOSI_PIN     = 11
SD_MISO_PIN     = 8
SD_CS_PIN       = 9

# ── Channel Indices ────────────────────────────────────────────────────────
CH_LOADCELL     = 0
CH_PRESSURE     = 1

# ── Status Indicators ──────────────────────────────────────────────────────
LED_RED_PIN     = 14   # ARM status LED
LED_GREEN_PIN   = 15   # SAFE status LED
LED_BLUE_PIN    = 16   # Bluetooth connected LED
BUZZER_PIN      = 17   # Passive piezo buzzer

# ── ADS1262 Configuration ──────────────────────────────────────────────────
ADS_SPI_BAUDRATE    = 2_000_000   # 2 MHz SPI clock
ADS_VREF_V          = 2.5         # Internal reference voltage (V)
ADS_PGA_GAIN        = 32          # PGA gain setting (x32)
ADS_DATA_RATE_SPS   = 7200        # Default operational data rate

# ── Load Cell ──────────────────────────────────────────────────────────────
LOADCELL_CAPACITY_KG    = 300     # Rudrra RSL-301-300KG
LOADCELL_SENSITIVITY_MV = 2.000   # mV/V output at full scale
LOADCELL_EXCITATION_V   = 3.3     # Excitation voltage (Pico 3V3 rail)
LOADCELL_FULLSCALE_MV   = LOADCELL_SENSITIVITY_MV * LOADCELL_EXCITATION_V  # = 6.6 mV

# ── Safety Defaults ────────────────────────────────────────────────────────
DEFAULT_ARM_WINDOW_S    = 30      # Auto-disarm after 30s if not fired
DEFAULT_FIRE_PULSE_MS   = 2000    # MOSFET on-time in ms
WATCHDOG_TIMEOUT_S      = 8       # Hardware WDT timeout
BT_DROPOUT_DISARM_S     = 3       # Soft watchdog: disarm if BT silent for 3s

# ── Continuity ADC Thresholds (12-bit, 3.3V ref) ──────────────────────────
CONTINUITY_OPEN_MIN     = 3800    # > this = OPEN (no igniter)
CONTINUITY_GOOD_MIN     = 124     # 124–620 = GOOD continuity
CONTINUITY_GOOD_MAX     = 620
CONTINUITY_SHORT_MAX    = 62      # < this = SHORT circuit

# ── BT / Comms ─────────────────────────────────────────────────────────────
BT_DEVICE_NAME      = "ARROW-TestStand"
PACKET_START_BYTE   = 0xAA
QUEUE_DEPTH         = 512         # Sample queue depth between cores

# ── Desktop App ────────────────────────────────────────────────────────────
PLOT_REFRESH_HZ     = 30          # GUI plot refresh rate
PLOT_WINDOW_S       = 10          # Seconds of data shown in live view
RING_BUFFER_S       = 60          # Seconds of data held in ring buffer
BURN_THRESHOLD_PCT  = 0.02        # 2% of peak = burn start/end threshold

# ── ADS1262 Register Addresses ─────────────────────────────────────────────
REG_ID      = 0x00
REG_POWER   = 0x01
REG_INTERFACE = 0x02
REG_MODE0   = 0x03
REG_MODE1   = 0x04
REG_MODE2   = 0x05
REG_INPMUX  = 0x06
REG_OFCAL0  = 0x07
REG_OFCAL1  = 0x08
REG_OFCAL2  = 0x09
REG_FSCAL0  = 0x0A
REG_FSCAL1  = 0x0B
REG_FSCAL2  = 0x0C
REG_IDACMUX = 0x0D
REG_IDACMAG = 0x0E
REG_REFMUX  = 0x0F
REG_TDACP   = 0x10
REG_TDACN   = 0x11
REG_GPIOCON = 0x12
REG_GPIODIR = 0x13
REG_GPIODAT = 0x14

# ── ADS1262 SPI Commands ───────────────────────────────────────────────────
CMD_NOP     = 0x00
CMD_RESET   = 0x06
CMD_START1  = 0x08
CMD_STOP1   = 0x0A
CMD_RDATA1  = 0x12
CMD_RREG    = 0x20   # | (reg_addr & 0x1F)
CMD_WREG    = 0x40   # | (reg_addr & 0x1F)

# ── ADS1262 Data Rate Codes ────────────────────────────────────────────────
DR_2P5      = 0x00
DR_5        = 0x01
DR_10       = 0x02
DR_16P6     = 0x03
DR_20       = 0x04
DR_50       = 0x05
DR_60       = 0x06
DR_100      = 0x07
DR_400      = 0x08
DR_1200     = 0x09
DR_2400     = 0x0A
DR_4800     = 0x0B
DR_7200     = 0x0C   # Default operational rate
DR_14400    = 0x0D
DR_19200    = 0x0E
DR_38400    = 0x0F

# ── ADS1262 PGA Gain Codes ─────────────────────────────────────────────────
GAIN_1      = 0x00
GAIN_2      = 0x01
GAIN_4      = 0x02
GAIN_8      = 0x03
GAIN_16     = 0x04
GAIN_32     = 0x05   # Use this — load cell FS = 6.6mV, range = ±78mV at gain 32

# ── Pressure Channel ADC Config ────────────────────────────────────────────
PRESSURE_MUXP       = 0x02    # AIN2
PRESSURE_MUXN       = 0x0A    # AINCOM
PRESSURE_GAIN_CODE  = GAIN_1  # 0x00

# ── Per-Channel Reference ──────────────────────────────────────────────────
LOADCELL_REFMUX     = 0x01    # REFP0/REFN0 ratiometric
PRESSURE_REFMUX     = 0x00    # Internal 2.5V

# ── Sampler / Filter Parameters ───────────────────────────────────────────
SD_FLUSH_INTERVAL   = 500     # samples per SD flush
MEDIAN_WINDOW       = 5       # median filter taps
DRDY_TIMEOUT_MS     = 5       # DRDY must assert within this many ms
LOADCELL_LPF_HZ     = 100.0   # IIR cutoff for load cell channel
PRESSURE_LPF_HZ     = 50.0    # IIR cutoff for pressure channel
ZERO_SAMPLE_COUNT   = 200     # samples per channel for zero-mean init

# ── Physical Clip Range (raw ADC counts, post-offset-subtraction) ──────────
LOADCELL_CLIP_MIN   = -2_147_483_648
LOADCELL_CLIP_MAX   =  2_147_483_647
PRESSURE_CLIP_MIN   =  0              # pressure cannot be negative
PRESSURE_CLIP_MAX   =  2_147_483_647

# ── ADS1262 Interface Register ──────────────────────────────────────────────
INTERFACE_CRC_DISABLED  = 0x00
INTERFACE_CRC_ENABLED   = 0x04   # CRC-16 enabled, no STATUS byte
INTERFACE_STATUS_AND_CRC = 0x0C  # STATUS byte (bit3) + CRC-16 (bits[2:1]=10)

# ── SPS Code Mapping ────────────────────────────────────────────────────────
SPS_CODE_MAP = {
    0: (DR_400,   400),
    1: (DR_1200,  1200),
    2: (DR_7200,  7200),
    3: (DR_14400, 14400),
}

# ── Packet Types ───────────────────────────────────────────────────────────
PKT_DATA        = 0x01   # Pico → PC: timestamped ADC sample
PKT_STATUS      = 0x02   # Pico → PC: heartbeat (every 500ms)
CMD_TARE        = 0x10   # PC → Pico: zero the load cell
CMD_ARM         = 0x11   # PC → Pico: enter armed state
CMD_FIRE        = 0x12   # PC → Pico: fire igniter
CMD_DISARM      = 0x13   # PC → Pico: return to idle
CMD_SET_RATE    = 0x14   # PC → Pico: change SPS
CMD_SET_CALIB   = 0x15   # PC → Pico: upload offset + scale
CMD_GET_CALIB   = 0x16   # PC → Pico: request stored calibration
PKT_CALIB_RESP  = 0x17   # Pico → PC: calibration values response
PKT_ACK         = 0xFF   # Both directions: acknowledge a command

# ── State Byte Values ──────────────────────────────────────────────────────
STATE_IDLE      = 0x00
STATE_ARMED     = 0x01
STATE_FIRING    = 0x02
STATE_COOLDOWN  = 0x03
STATE_FAULT     = 0xFF

# ── Continuity Byte Values ────────────────────────────────────────────────
CONT_UNKNOWN    = 0x00
CONT_GOOD       = 0x01
CONT_OPEN       = 0x02
CONT_SHORT      = 0x03

# ── ACK Result Codes ───────────────────────────────────────────────────────
ACK_OK          = 0x00
ACK_REJECTED    = 0x01
ACK_ERROR       = 0x02
