# config_shared.py - Shared constants between firmware and desktop
# Keep in sync with pico_firmware/config.py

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

# ── Packet Protocol ────────────────────────────────────────────────────────
PACKET_START_BYTE   = 0xAA

# ── Data Rates ─────────────────────────────────────────────────────────────
ADS_DATA_RATE_SPS = 7200

# ── Buffer Configuration ───────────────────────────────────────────────────
PLOT_WINDOW_S       = 10          # Seconds of data shown in live view
RING_BUFFER_S       = 60          # Seconds of data held in ring buffer
PLOT_REFRESH_HZ     = 30          # GUI plot refresh rate
BURN_THRESHOLD_PCT  = 0.02        # 2% of peak = burn start/end threshold

# ── Safety Defaults ────────────────────────────────────────────────────────
DEFAULT_ARM_WINDOW_S    = 30      # Auto-disarm after 30s if not fired
DEFAULT_FIRE_PULSE_MS   = 2000    # MOSFET on-time in ms

# ── Load Cell Constants ────────────────────────────────────────────────────
LOADCELL_CAPACITY_KG    = 300     # Rudrra RSL-301-300KG
LOADCELL_FULLSCALE_MV   = 6.6     # 6.6 mV at full scale


def crc16(data: bytes) -> int:
    """
    CRC-16/CCITT (poly=0x1021, init=0xFFFF).
    Identical to firmware implementation.
    """
    crc = 0xFFFF
    for byte in data:
        crc ^= (byte << 8)
        for _ in range(8):
            crc <<= 1
            if crc & 0x10000:
                crc ^= 0x1021
            crc &= 0xFFFF
    return crc
