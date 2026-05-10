# ORBIT Motor Test Stand — Copilot Build Spec
<!-- 
  INSTRUCTIONS FOR COPILOT:
  This file is the authoritative specification for the entire project.
  Read the full file before generating code for any module.
  Follow function signatures, docstrings, constants, and packet formats exactly.
  Do not deviate from the state machine, pin assignments, or packet protocol.
-->

## Pin Configuration Management

**All GPIO pins are defined in a single, centralized location:**
- **MicroPython:** `pico_firmware/config.py` (lines 22–44)
- **Arduino:** `pico_firmware_arduino/config.h` (lines 34–48)

**To change pins:**
1. Edit the pin number in the appropriate config file
2. Update both files to keep them in sync
3. Rebuild both firmware targets

**See [PIN_REFERENCE.md](PIN_REFERENCE.md) for a complete pin map and constraints.**

---

## Project Structure

```
motor_test_fire/
├── pico_firmware/          # MicroPython — runs ON the Raspberry Pi Pico 2W
│   ├── main.py
│   ├── config.py
│   ├── ads1262.py
│   ├── calibration.py
│   ├── ignition.py
│   ├── comms.py
│   ├── state_machine.py
│   ├── leds.py
│   └── watchdog.py
│
└── desktop_app/            # Python 3.11 — runs on Windows PC
    ├── main.py
    ├── requirements.txt
    ├── core/
    │   ├── __init__.py
    │   ├── comms.py
    │   ├── data_buffer.py
    │   ├── analysis.py
    │   └── exporter.py
    └── ui/
        ├── __init__.py
        ├── main_window.py
        ├── connect_panel.py
        ├── live_plot.py
        ├── arm_panel.py
        ├── calibration_panel.py
        └── results_panel.py
```

---

## Hardware Constants (use these everywhere)

```python
# ── Pico GPIO Pin Assignments ──────────────────────────────────────────────
SPI_MISO        = 0    # ADS1262 DOUT/DRDY
SPI_CS          = 1    # ADS1262 CS (active LOW)
SPI_SCK         = 2    # ADS1262 SCLK
SPI_MOSI        = 3    # ADS1262 DIN
ADS_START_PIN   = 4    # ADS1262 START/SYNC
ADS_RESET_PIN   = 5    # ADS1262 RESET (active LOW)
ADS_DRDY_PIN    = 6    # ADS1262 DRDY interrupt line
MOSFET_GATE_PIN = 10   # Ignition MOSFET gate (HIGH = fire)
CONTINUITY_PIN  = 26   # ADC0 — voltage divider sense point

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
BT_DEVICE_NAME      = "ORBIT-TestStand"
PACKET_START_BYTE   = 0xAA
QUEUE_DEPTH         = 512         # Sample queue depth between cores

# ── Desktop App ────────────────────────────────────────────────────────────
PLOT_REFRESH_HZ     = 30          # GUI plot refresh rate
PLOT_WINDOW_S       = 10          # Seconds of data shown in live view
RING_BUFFER_S       = 60          # Seconds of data held in ring buffer
BURN_THRESHOLD_PCT  = 0.02        # 2% of peak = burn start/end threshold
```

---

## Packet Protocol (implement identically on both sides)

```python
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

# ── Wire Format ────────────────────────────────────────────────────────────
# All packets: [0xAA][SEQ_H][SEQ_L][TYPE][LEN][...PAYLOAD...][CRC_H][CRC_L]
# CRC-16/CCITT (poly=0x1021, init=0xFFFF) over all bytes BEFORE crc bytes
# Little-endian multi-byte fields

# PKT_DATA payload (9 bytes):
#   [timestamp_us : uint32 LE] [raw_adc : int32 LE] [state : uint8]

# PKT_STATUS payload (7 bytes):
#   [state : uint8] [continuity : uint8] [battery_mv : uint16 LE]
#   [arm_remaining_s : uint16 LE] [packet_loss_pct : uint8]

# CMD_ARM payload (2 bytes):   [window_s : uint16 LE]
# CMD_FIRE payload (2 bytes):  [pulse_ms : uint16 LE]
# CMD_SET_RATE payload (1 byte): [sps_code : uint8]
#   sps_code: 0=400, 1=1200, 2=7200, 3=14400
# CMD_SET_CALIB payload (8 bytes): [offset : int32 LE] [scale_x1e9 : int32 LE]
#   scale stored as scale * 1e9 to avoid floats on Pico
# PKT_ACK payload (3 bytes): [acked_seq : uint16 LE] [result : uint8]
#   result: 0=OK, 1=REJECTED (wrong state), 2=ERROR

# State byte values:
STATE_IDLE      = 0x00
STATE_ARMED     = 0x01
STATE_FIRING    = 0x02
STATE_COOLDOWN  = 0x03
STATE_FAULT     = 0xFF

# Continuity byte values:
CONT_UNKNOWN    = 0x00
CONT_GOOD       = 0x01
CONT_OPEN       = 0x02
CONT_SHORT      = 0x03
```

---

## CRC-16 Implementation (copy identically to both firmware and desktop)

```python
def crc16(data: bytes) -> int:
    """
    CRC-16/CCITT-FALSE: poly=0x1021, init=0xFFFF, refin=False, refout=False.
    Use this function on both Pico (MicroPython) and desktop (Python 3).
    Returns a 2-byte integer. Pack as big-endian: struct.pack('>H', crc16(data))
    """
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = (crc << 1) ^ 0x1021
            else:
                crc <<= 1
            crc &= 0xFFFF
    return crc
```

---

## ADS1262 Register Map (use these constants in ads1262.py)

```python
# Register addresses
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

# SPI Commands
CMD_NOP     = 0x00
CMD_RESET   = 0x06
CMD_START1  = 0x08
CMD_STOP1   = 0x0A
CMD_RDATA1  = 0x12
CMD_RREG    = 0x20   # | (reg_addr & 0x1F)
CMD_WREG    = 0x40   # | (reg_addr & 0x1F)

# MODE2 register: data rate bits [7:4], PGA gain bits [2:0]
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

GAIN_1      = 0x00
GAIN_2      = 0x01
GAIN_4      = 0x02
GAIN_8      = 0x03
GAIN_16     = 0x04
GAIN_32     = 0x05   # Use this — load cell FS = 6.6mV, range = ±78mV at gain 32

# INTERFACE register: CRC mode enable
INTERFACE_CRC_DISABLED  = 0x00
INTERFACE_CRC_ENABLED   = 0x04   # Set this — hardware CRC on every read
```

---

## `pico_firmware/config.py`

```python
# config.py — all constants imported from here across firmware
# Copilot: re-export all constants defined in the Hardware Constants section above.
# Also define the SPS_CODE_MAP:

SPS_CODE_MAP = {
    0: (DR_400,   400),
    1: (DR_1200,  1200),
    2: (DR_7200,  7200),
    3: (DR_14400, 14400),
}
```

---

## `pico_firmware/ads1262.py`

```python
"""
ADS1262 32-bit delta-sigma ADC driver for MicroPython on Raspberry Pi Pico 2W.
SPI interface, 7200 SPS default, PGA gain x32, internal 2.5V reference.
CRC verification on every read. Raises ValueError on CRC mismatch.
"""
import struct
from machine import SPI, Pin
from config import *  # noqa


class ADS1262:
    def __init__(self, spi_id: int, cs: int, start: int, reset: int, drdy: int):
        """
        Initialise SPI bus and control pins.
        cs, start, reset, drdy are GPIO pin numbers.
        drdy is configured as INPUT with IRQ (falling edge) for interrupt-driven reads.
        """
        ...

    def _write_reg(self, reg: int, value: int) -> None:
        """Send WREG command: [0x40|reg, 0x00, value] with CS toggled."""
        ...

    def _read_reg(self, reg: int) -> int:
        """Send RREG command and return single register byte."""
        ...

    def hardware_reset(self) -> None:
        """
        Assert RESET pin LOW for 100us, then HIGH.
        Wait 4096 tCLK (~0.6ms) for startup.
        Verify chip ID by reading REG_ID — raise RuntimeError if wrong.
        """
        ...

    def configure(self, data_rate_code: int = DR_7200, gain_code: int = GAIN_32) -> None:
        """
        Configure registers for load cell measurement:
          - INTERFACE: CRC enabled
          - MODE0: chop off, delay 0
          - MODE1: filter = SINC4
          - MODE2: data_rate_code | gain_code
          - INPMUX: AIN0 positive, AIN1 negative (differential)
          - REFMUX: internal 2.5V reference
          - IDACMUX, IDACMAG: off
        Then send START1 command to begin continuous conversion.
        """
        ...

    def read_raw(self) -> tuple[int, int]:
        """
        Block until DRDY goes LOW (max 5ms timeout, raise TimeoutError if exceeded).
        Send RDATA1 command. Read 6 bytes: [status(1), data(4), crc(1)].
        Verify CRC byte. Raise ValueError('CRC mismatch') if bad.
        Decode data as signed 32-bit big-endian integer.
        Returns: (raw_counts: int, status_byte: int)
        """
        ...

    def counts_to_volts(self, counts: int) -> float:
        """
        Convert raw ADC counts to differential voltage in volts.
        Formula: V = (counts / 2**31) * (VREF / GAIN)
        Uses ADS_VREF_V and ADS_PGA_GAIN from config.
        """
        ...

    def set_data_rate(self, dr_code: int) -> None:
        """
        Hot-swap data rate by writing MODE2 register only.
        Does NOT reset or restart the ADC — conversion continues.
        """
        ...
```

---

## `pico_firmware/calibration.py`

```python
"""
Two-point linear calibration for load cell.
Stores offset (int32) and scale (float) to Pico flash as JSON.
Cal file path: /cal.json
"""
import json
import os
from ads1262 import ADS1262


CAL_FILE = "/cal.json"
CAL_SAMPLE_COUNT = 400    # Samples averaged for tare and span
CAL_RATE_CODE = 0         # Use 400 SPS (code 0) during calibration for lower noise


def load_calibration() -> dict:
    """
    Load /cal.json. Return dict with keys:
      offset (int), scale (float), data_rate (int),
      arm_window_s (int), fire_pulse_ms (int), cal_date (str).
    If file missing or corrupt, return defaults.
    """
    ...


def save_calibration(cal: dict) -> None:
    """Write cal dict to /cal.json. Overwrites existing file."""
    ...


def perform_tare(adc: ADS1262) -> int:
    """
    Switch ADC to 400 SPS. Collect CAL_SAMPLE_COUNT samples.
    Return mean raw count as integer offset.
    Restore previous data rate after.
    """
    ...


def perform_span(adc: ADS1262, known_force_n: float, offset: int) -> float:
    """
    Switch ADC to 400 SPS. Collect CAL_SAMPLE_COUNT samples.
    Compute: scale = known_force_n / (mean_counts - offset)
    Return scale as float.
    Restore previous data rate after.
    """
    ...


def apply_calibration(raw_counts: int, offset: int, scale: float) -> float:
    """
    Convert raw ADC counts to Newtons.
    Formula: force_N = (raw_counts - offset) * scale
    Returns float.
    """
    ...
```

---

## `pico_firmware/ignition.py`

```python
"""
Ignition MOSFET control and continuity checking.
MOSFET gate pin (MOSFET_GATE_PIN) must default LOW on Pico boot.
A 10kΩ pull-down on the gate ensures safe state during boot/reset.
"""
from machine import Pin, ADC, Timer
from config import *


class Ignition:
    def __init__(self):
        """
        Init MOSFET gate pin as OUTPUT, default LOW.
        Init continuity ADC on CONTINUITY_PIN.
        Init fire pulse timer (not started yet).
        """
        ...

    def force_safe(self) -> None:
        """
        Immediately drive MOSFET gate LOW.
        Cancel any active fire timer.
        This is the emergency safe function — call it from watchdog, BT dropout, exceptions.
        Must never raise an exception itself.
        """
        ...

    def check_continuity(self) -> int:
        """
        Read ADC on CONTINUITY_PIN 10 times, average.
        Return one of: CONT_GOOD, CONT_OPEN, CONT_SHORT (from config).
        Thresholds: see CONTINUITY_* constants in config.
        """
        ...

    def fire(self, pulse_ms: int) -> None:
        """
        Drive MOSFET gate HIGH.
        Start a one-shot machine.Timer for pulse_ms milliseconds.
        Timer callback calls self.force_safe() — this is the hardware cutoff,
        independent of any BT or software state.
        pulse_ms is clamped to range [100, 10000].
        """
        ...

    def _pulse_timer_cb(self, timer: Timer) -> None:
        """Timer callback: call force_safe(). Must not raise."""
        ...
```

---

## `pico_firmware/comms.py`

```python
"""
Bluetooth Classic SPP communication layer for Pico 2W.
Uses the CYW43439 chip via MicroPython bluetooth module.
Advertises as BT_DEVICE_NAME. Accepts one SPP connection at a time.
All send/receive is non-blocking where possible.
"""
import struct
import bluetooth
from config import *


def crc16(data: bytes) -> int:
    """CRC-16/CCITT — see spec above. Identical to desktop implementation."""
    ...


def build_packet(pkt_type: int, payload: bytes, seq: int) -> bytes:
    """
    Assemble a complete packet with header, payload, and CRC.
    seq is the rolling uint16 sequence number.
    Returns bytes ready to send.
    """
    ...


def parse_packet(buf: bytes) -> tuple | None:
    """
    Validate and parse a complete packet from buf.
    Verify START_BYTE, length, and CRC.
    Returns (seq, pkt_type, payload) on success.
    Returns None on any validation failure (do not raise).
    """
    ...


class BTComms:
    def __init__(self):
        """
        Init BLE/BT radio. Configure SPP service UUID.
        Set up receive buffer and connection callback.
        Start advertising as BT_DEVICE_NAME.
        """
        ...

    def is_connected(self) -> bool:
        """Return True if a PC is currently connected via SPP."""
        ...

    def send(self, pkt_type: int, payload: bytes) -> bool:
        """
        Build and send a packet. Increment internal seq counter.
        Return True on success, False on failure (do not raise).
        """
        ...

    def send_data(self, timestamp_us: int, raw_adc: int, state: int) -> bool:
        """
        Build and send a PKT_DATA packet.
        payload = struct.pack('<IiB', timestamp_us, raw_adc, state)
        """
        ...

    def send_status(self, state: int, continuity: int, arm_remaining_s: int) -> bool:
        """
        Build and send PKT_STATUS every 500ms.
        payload = struct.pack('<BBHHb', state, continuity, 3300, arm_remaining_s, 0)
        """
        ...

    def send_ack(self, acked_seq: int, result: int) -> bool:
        """Build and send PKT_ACK."""
        ...

    def recv(self) -> tuple | None:
        """
        Non-blocking receive. Accumulate bytes into internal buffer.
        Return parsed packet tuple when a complete valid packet is available.
        Returns None if no complete packet ready yet.
        """
        ...

    def last_recv_time_ms(self) -> int:
        """Return ms since last valid packet was received from PC."""
        ...
```

---

## `pico_firmware/state_machine.py`

```python
"""
Top-level state machine. Processes commands from BT and drives all subsystems.
Runs on Core 0. Core 1 runs the ADS1262 read loop (see main.py).
"""
import time
from config import *
from ignition import Ignition
from comms import BTComms
from calibration import load_calibration, apply_calibration
from leds import LEDs
from watchdog import feed_watchdog


class StateMachine:
    def __init__(self, bt: BTComms, ignition: Ignition, leds: LEDs):
        """
        Load calibration from flash.
        Set state = STATE_IDLE.
        Init arm_deadline_ms = 0, fire_pulse_ms = DEFAULT_FIRE_PULSE_MS.
        """
        ...

    def update(self, sample_queue) -> None:
        """
        Called repeatedly from main loop on Core 0.
        1. Drain sample_queue, apply calibration, send PKT_DATA via bt.
        2. Check for incoming BT command via bt.recv(), dispatch to handler.
        3. Check BT dropout watchdog: if armed and bt.last_recv_time_ms() > BT_DROPOUT_DISARM_S*1000 → disarm.
        4. Check arm window timeout if STATE_ARMED.
        5. Send PKT_STATUS every 500ms.
        6. Update LEDs based on current state.
        7. Call feed_watchdog().
        """
        ...

    def _handle_cmd(self, pkt_type: int, payload: bytes, seq: int) -> None:
        """
        Dispatch incoming command to the appropriate handler.
        Always send PKT_ACK with result OK or REJECTED.
        """
        ...

    def _on_cmd_tare(self) -> None:
        """Only allowed in STATE_IDLE. Trigger tare via calibration module."""
        ...

    def _on_cmd_arm(self, payload: bytes) -> None:
        """
        Only allowed in STATE_IDLE.
        Require continuity = CONT_GOOD — reject with result=REJECTED otherwise.
        Parse window_s from payload. Set arm_deadline_ms = ticks_ms() + window_s*1000.
        Set state = STATE_ARMED.
        """
        ...

    def _on_cmd_fire(self, payload: bytes) -> None:
        """
        Only allowed in STATE_ARMED.
        Parse pulse_ms. Call ignition.fire(pulse_ms). Set state = STATE_FIRING.
        """
        ...

    def _on_cmd_disarm(self) -> None:
        """
        Allowed in STATE_ARMED or STATE_FIRING.
        Call ignition.force_safe(). Set state = STATE_IDLE.
        """
        ...

    def _on_cmd_set_calib(self, payload: bytes) -> None:
        """Parse offset (int32) and scale_x1e9 (int32). Save to flash."""
        ...

    def _on_cmd_get_calib(self) -> None:
        """Send PKT_CALIB_RESP with stored offset and scale_x1e9."""
        ...
```

---

## `pico_firmware/leds.py`

```python
"""
LED and buzzer status indicator patterns.
All patterns are non-blocking (use ticks_ms, not sleep).
"""
from machine import Pin, PWM
from config import *


class LEDs:
    def __init__(self):
        """Init red, green, blue LED pins as OUTPUT. Init buzzer as PWM on BUZZER_PIN."""
        ...

    def set_state(self, state: int) -> None:
        """
        Update LED pattern based on state:
          STATE_IDLE    → GREEN solid, RED off, BLUE based on BT
          STATE_ARMED   → RED blinking (2Hz), GREEN off, slow beep
          STATE_FIRING  → RED solid, buzzer continuous
          STATE_COOLDOWN→ GREEN blinking
          STATE_FAULT   → RED+GREEN alternating fast
        Call this from StateMachine.update().
        """
        ...

    def set_bt_connected(self, connected: bool) -> None:
        """BLUE LED on if connected, off otherwise."""
        ...

    def update(self) -> None:
        """
        Non-blocking tick — call every loop iteration.
        Drives timed blink patterns using ticks_ms().
        """
        ...
```

---

## `pico_firmware/watchdog.py`

```python
"""
Hardware and software watchdog management.
Hardware WDT: machine.WDT — must be fed every WATCHDOG_TIMEOUT_S seconds.
If not fed → Pico hard resets. MOSFET gate pull-down ensures safe state on reset.
"""
from machine import WDT


_wdt: WDT | None = None


def init_watchdog() -> None:
    """Initialise machine.WDT with WATCHDOG_TIMEOUT_S * 1000 ms timeout."""
    ...


def feed_watchdog() -> None:
    """
    Call _wdt.feed() if _wdt is not None.
    Call this from the main loop every iteration.
    """
    ...
```

---

## `pico_firmware/main.py`

```python
"""
Entry point. Initialises all subsystems and launches dual-core operation.
Core 1: ADS1262 read loop — pushes (timestamp_us, raw_counts) into sample_queue.
Core 0: StateMachine update loop — drains queue, handles BT comms, manages state.
"""
import _thread
import uasyncio
from machine import SPI, Pin
from config import *
from ads1262 import ADS1262
from calibration import load_calibration
from ignition import Ignition
from comms import BTComms
from state_machine import StateMachine
from leds import LEDs
from watchdog import init_watchdog, feed_watchdog


sample_queue = []   # Shared list used as queue between cores (use append/pop(0))
# Note: MicroPython does not have thread-safe queues — use a simple list with
# a lock or limit queue depth. Keep the queue small and drain it faster than it fills.


def core1_adc_loop(adc: ADS1262) -> None:
    """
    Tight loop on Core 1.
    Reads ADS1262 as fast as DRDY allows (up to 7200 SPS).
    Appends (time.ticks_us(), raw_counts) to sample_queue.
    If queue exceeds QUEUE_DEPTH, drops oldest sample and logs warning.
    Never raises — catch all exceptions and continue.
    """
    ...


def main() -> None:
    """
    1. init_watchdog()
    2. Initialise SPI, ADS1262, configure at ADS_DATA_RATE_SPS + GAIN_32
    3. Load calibration from flash
    4. Init Ignition (MOSFET starts LOW)
    5. Init BTComms and start advertising
    6. Init LEDs
    7. Init StateMachine
    8. Launch core1_adc_loop on Core 1 via _thread.start_new_thread
    9. Core 0 main loop: call state_machine.update(sample_queue) forever
    Wrap entire main loop in try/except: on any exception call ignition.force_safe() first.
    """
    ...


main()
```

---

## `desktop_app/requirements.txt`

```
PyQt6>=6.6.0
pyqtgraph>=0.13.3
pyserial>=3.5
numpy>=1.26.0
scipy>=1.12.0
```

---

## `desktop_app/core/comms.py`

```python
"""
Serial communication thread for desktop app.
Connects to Pico via Bluetooth Classic SPP (Windows virtual COM port).
Runs in a background QThread. Emits Qt signals for received packets.
Handles packet framing, CRC validation, and ACK tracking.
"""
import struct
import serial
import serial.tools.list_ports
from PyQt6.QtCore import QThread, pyqtSignal
from config_shared import *  # shared constants (packet types, states, crc16)


class CommsThread(QThread):
    # Qt signals emitted when packets are received
    data_received   = pyqtSignal(int, float, int)    # (timestamp_us, force_n, state)
    status_received = pyqtSignal(int, int, int)       # (state, continuity, arm_remaining_s)
    calib_received  = pyqtSignal(int, float)          # (offset, scale)
    ack_received    = pyqtSignal(int, int)            # (acked_seq, result)
    connected       = pyqtSignal(str)                 # port name
    disconnected    = pyqtSignal()
    error           = pyqtSignal(str)                 # error message string

    def __init__(self, port: str, baudrate: int = 115200):
        """Store port and baudrate. Init serial as None. Init seq counter = 0."""
        ...

    def run(self) -> None:
        """
        Open serial port. Enter read loop:
          - Read bytes into accumulation buffer.
          - Scan for 0xAA start byte, attempt to parse complete packet.
          - On valid packet: emit appropriate signal, send ACK if it's a data/status packet.
          - On CRC failure: discard and continue.
        Emit disconnected() signal when loop exits or port closes.
        """
        ...

    def send_command(self, pkt_type: int, payload: bytes = b'') -> int:
        """
        Build and send a command packet. Return seq number used.
        Thread-safe: use a lock around serial.write().
        """
        ...

    def send_tare(self) -> None: ...
    def send_arm(self, window_s: int) -> None: ...
    def send_fire(self, pulse_ms: int) -> None: ...
    def send_disarm(self) -> None: ...
    def send_set_rate(self, sps_code: int) -> None: ...
    def send_get_calib(self) -> None: ...
    def send_set_calib(self, offset: int, scale: float) -> None: ...

    def disconnect(self) -> None:
        """Set stop flag, close serial port, wait for thread to finish."""
        ...


def list_bt_ports() -> list[str]:
    """
    Return list of COM port names that are likely Bluetooth SPP devices.
    Filter by: port description contains 'Bluetooth' or 'ORBIT' or device name.
    """
    ...
```

---

## `desktop_app/core/data_buffer.py`

```python
"""
Ring buffer for storing incoming thrust data.
Backed by numpy arrays for fast append and analysis.
Thread-safe: CommsThread writes, GUI thread reads.
"""
import numpy as np
from threading import Lock
from config_shared import *


class DataBuffer:
    def __init__(self, max_seconds: int = RING_BUFFER_S, sps: int = ADS_DATA_RATE_SPS):
        """
        Allocate numpy arrays: timestamps (float64), force_n (float64).
        Size = max_seconds * sps. Use a circular index.
        Init threading.Lock for thread safety.
        """
        ...

    def append(self, timestamp_us: int, force_n: float) -> None:
        """Thread-safe append. Overwrites oldest data when full."""
        ...

    def get_recent(self, seconds: float) -> tuple[np.ndarray, np.ndarray]:
        """
        Return (timestamps_s, force_n) arrays for last `seconds` of data.
        timestamps_s is relative (0 = oldest in window).
        Thread-safe read.
        """
        ...

    def get_all(self) -> tuple[np.ndarray, np.ndarray]:
        """Return all buffered data since last clear(). Thread-safe."""
        ...

    def clear(self) -> None:
        """Reset buffer. Call at start of each test run."""
        ...

    def sample_count(self) -> int:
        """Total samples appended since last clear()."""
        ...
```

---

## `desktop_app/core/analysis.py`

```python
"""
Post-test motor analysis.
All functions operate on numpy arrays (timestamps_s, force_n).
"""
import numpy as np
from scipy.signal import find_peaks
from config_shared import *

# NAR/TRA motor class boundaries (Ns)
MOTOR_CLASSES = [
    ('A', 2.5), ('B', 5.0), ('C', 10.0), ('D', 20.0),
    ('E', 40.0), ('F', 80.0), ('G', 160.0), ('H', 320.0),
    ('I', 640.0), ('J', 1280.0), ('K', 2560.0), ('L', 5120.0),
    ('M', 10240.0), ('N', 20480.0), ('O', 40960.0),
]


def detect_burn_window(timestamps_s: np.ndarray, force_n: np.ndarray,
                       threshold_pct: float = BURN_THRESHOLD_PCT
                       ) -> tuple[int, int]:
    """
    Find burn start and end indices.
    Threshold = threshold_pct * max(force_n).
    Burn start: first index where force_n crosses threshold (rising).
    Burn end: last index where force_n is above threshold, sustained for 50ms.
    Returns (start_idx, end_idx). Returns (0, len-1) if no burn detected.
    """
    ...


def total_impulse(timestamps_s: np.ndarray, force_n: np.ndarray,
                  start_idx: int, end_idx: int) -> float:
    """
    Integrate force over time using numpy.trapz.
    Returns total impulse in Newton-seconds.
    """
    ...


def peak_thrust(force_n: np.ndarray, start_idx: int, end_idx: int) -> tuple[float, float]:
    """
    Find peak thrust within burn window.
    Returns (peak_force_n, time_of_peak_s).
    """
    ...


def average_thrust(force_n: np.ndarray, start_idx: int, end_idx: int) -> float:
    """Return mean force in Newtons within burn window."""
    ...


def burn_time(timestamps_s: np.ndarray, start_idx: int, end_idx: int) -> float:
    """Return burn duration in seconds."""
    ...


def classify_motor(impulse_ns: float) -> str:
    """
    Return motor class letter (A–O) based on total impulse.
    Uses MOTOR_CLASSES lookup table.
    Returns 'Unknown' if impulse exceeds O class.
    """
    ...


def run_full_analysis(timestamps_s: np.ndarray, force_n: np.ndarray) -> dict:
    """
    Run all analysis functions. Return dict with keys:
      burn_start_idx, burn_end_idx, burn_time_s, peak_thrust_n,
      peak_time_s, average_thrust_n, total_impulse_ns, motor_class,
      sample_count, dropped_packets.
    """
    ...
```

---

## `desktop_app/core/exporter.py`

```python
"""
Export test data to CSV and .ENG (RASP) format.
"""
import csv
import numpy as np
from datetime import datetime
from pathlib import Path


def export_csv(save_dir: Path, timestamps_s: np.ndarray, force_n: np.ndarray,
               analysis: dict, motor_name: str) -> Path:
    """
    Write full-resolution CSV to save_dir/[datetime]_[motor_name]/raw_data.csv.
    Columns: time_s, force_n.
    Add header comment block with analysis summary.
    Return path to written file.
    """
    ...


def export_eng(save_dir: Path, timestamps_s: np.ndarray, force_n: np.ndarray,
               analysis: dict, motor_name: str, diameter_mm: float,
               length_mm: float, prop_mass_g: float, total_mass_g: float) -> Path:
    """
    Write .ENG file (RASP format) to save_dir/[motor_name].eng.
    Downsample to max 1000 data points using numpy linspace indexing.
    Format:
      ; Generated by ORBIT Motor Test Stand — [datetime]
      [motor_name] [diameter_mm] [length_mm] 0 [prop_mass_g/1000:.3f] [total_mass_g/1000:.3f] ORBIT
        0.000 0.000
        [t] [f]
        ...
        [burn_end_t] 0.000
      ;
    Return path to written file.
    """
    ...
```

---

## `desktop_app/ui/main_window.py`

```python
"""
Main application window. QMainWindow with tab widget.
Tabs: Live | Calibration | Results | Settings
Status bar shows: connection state | sample count | dropped packets | SPS.
"""
from PyQt6.QtWidgets import QMainWindow, QTabWidget, QStatusBar, QLabel
from PyQt6.QtCore import QTimer
from core.comms import CommsThread
from core.data_buffer import DataBuffer
from ui.connect_panel import ConnectPanel
from ui.live_plot import LivePlotWidget
from ui.arm_panel import ArmPanel
from ui.calibration_panel import CalibrationPanel
from ui.results_panel import ResultsPanel


class MainWindow(QMainWindow):
    def __init__(self):
        """
        Build tab layout. Create DataBuffer. CommsThread starts as None.
        Connect panel lives in toolbar or top bar, not in a tab.
        Setup 30Hz QTimer for plot refresh.
        """
        ...

    def on_connected(self, port: str) -> None:
        """Called when CommsThread emits connected signal. Enable arm panel."""
        ...

    def on_disconnected(self) -> None:
        """Called on disconnect. Disable arm panel. Show warning if was armed."""
        ...

    def on_data_received(self, timestamp_us: int, force_n: float, state: int) -> None:
        """Append to DataBuffer. Update sample count in status bar."""
        ...

    def on_status_received(self, state: int, continuity: int, arm_remaining_s: int) -> None:
        """Forward to ArmPanel. Update state in status bar."""
        ...

    def _refresh_plot(self) -> None:
        """Called by 30Hz QTimer. Tell LivePlotWidget to redraw from DataBuffer."""
        ...
```

---

## `desktop_app/ui/arm_panel.py`

```python
"""
Ignition control panel widget.
Safety rules (ENFORCE ALL OF THESE):
  - ARM button: only enabled when state=IDLE AND continuity=CONT_GOOD AND connected
  - FIRE button: hidden until armed. Requires press-and-HOLD for 1000ms to fire.
    Show a progress bar filling during hold. Release before 1000ms = cancelled.
  - DISARM button: always visible when armed, single click.
  - Countdown label: shows remaining arm window in seconds, large red font.
  - Continuity indicator: coloured badge (green/red/orange/grey).
"""
from PyQt6.QtWidgets import (QWidget, QVBoxLayout, QPushButton,
                              QLabel, QProgressBar)
from PyQt6.QtCore import QTimer, pyqtSignal
from config_shared import *


class ArmPanel(QWidget):
    arm_requested   = pyqtSignal(int)   # window_s
    fire_requested  = pyqtSignal(int)   # pulse_ms
    disarm_requested = pyqtSignal()

    def __init__(self, parent=None):
        """
        Build layout. FIRE button starts hidden.
        Init hold_timer (50ms tick) for press-and-hold detection.
        Init countdown_timer (1s tick) for arm window display.
        """
        ...

    def set_state(self, state: int, continuity: int, arm_remaining_s: int) -> None:
        """
        Update all UI elements to reflect current state and continuity.
        Call this whenever a STATUS packet arrives.
        """
        ...

    def _on_fire_button_pressed(self) -> None:
        """Start hold_timer. Reset hold progress to 0."""
        ...

    def _on_fire_button_released(self) -> None:
        """Stop hold_timer. Reset progress. Do NOT fire — hold was incomplete."""
        ...

    def _on_hold_tick(self) -> None:
        """
        Increment hold progress. If progress >= 1000ms → emit fire_requested.
        Update QProgressBar to show hold progress visually.
        """
        ...
```

---

## `desktop_app/ui/live_plot.py`

```python
"""
Real-time thrust curve plot widget using pyqtgraph.
Displays last PLOT_WINDOW_S seconds of data. Refreshed at 30Hz by MainWindow timer.
"""
import numpy as np
import pyqtgraph as pg
from PyQt6.QtWidgets import QWidget, QVBoxLayout
from config_shared import *


class LivePlotWidget(QWidget):
    def __init__(self, buffer, parent=None):
        """
        Init pyqtgraph PlotWidget. Store reference to DataBuffer.
        Configure axes: X = Time (s), Y = Force (N).
        Add tare baseline as dashed horizontal line (starts at 0).
        Configure plot colors for dark theme.
        Disable auto-range on X, keep Y auto-range.
        """
        ...

    def refresh(self) -> None:
        """
        Fetch last PLOT_WINDOW_S seconds from buffer.
        Update PlotDataItem with new data.
        Scroll X axis to show latest data.
        Update peak/avg/time labels below plot.
        """
        ...

    def highlight_burn_window(self, start_s: float, end_s: float) -> None:
        """Draw an orange LinearRegionItem showing the detected burn window."""
        ...

    def clear_plot(self) -> None:
        """Reset plot for a new test run."""
        ...
```

---

## `desktop_app/ui/calibration_panel.py`

```python
"""
Two-step calibration wizard widget.
Step 1: Tare — user unloads cell, clicks TARE.
Step 2: Span — user enters known mass (kg), loads cell, clicks SET SPAN.
Sends CMD_TARE then CMD_SET_CALIB to Pico.
Shows current live force readout for verification.
"""
from PyQt6.QtWidgets import (QWidget, QVBoxLayout, QLabel,
                              QPushButton, QDoubleSpinBox, QGroupBox)
from PyQt6.QtCore import pyqtSignal


class CalibrationPanel(QWidget):
    tare_requested  = pyqtSignal()
    span_requested  = pyqtSignal(float)   # known_force_n
    calib_saved     = pyqtSignal()

    def __init__(self, parent=None):
        """
        Build two GroupBoxes: Tare and Span.
        Span group has QDoubleSpinBox for mass input (kg) and a kg→N conversion label.
        Show last calibration date loaded from Pico on panel open.
        """
        ...

    def update_live_force(self, force_n: float) -> None:
        """Update the live readout label. Call from MainWindow on each data packet."""
        ...

    def on_calib_received(self, offset: int, scale: float) -> None:
        """Update displayed calibration values when Pico responds to CMD_GET_CALIB."""
        ...
```

---

## `desktop_app/ui/results_panel.py`

```python
"""
Post-test results display. Shown automatically after COOLDOWN state detected.
Displays full analysis and provides export buttons.
"""
from PyQt6.QtWidgets import (QWidget, QVBoxLayout, QLabel,
                              QPushButton, QHBoxLayout, QDialog,
                              QLineEdit, QFormLayout, QDialogButtonBox)
from PyQt6.QtCore import pyqtSignal
import pyqtgraph as pg
import numpy as np


class ResultsPanel(QWidget):
    export_csv_requested = pyqtSignal()
    export_eng_requested = pyqtSignal(dict)   # motor metadata dict

    def __init__(self, parent=None):
        """
        Build results layout: summary labels + full-test plot + export buttons.
        Plot here should show the FULL burn (not scrolling), with burn window highlighted.
        """
        ...

    def show_results(self, analysis: dict, timestamps_s: np.ndarray,
                     force_n: np.ndarray) -> None:
        """
        Populate all labels with analysis values.
        Update post-test plot.
        Switch MainWindow to this tab automatically.
        """
        ...

    def _on_export_eng_clicked(self) -> None:
        """
        Show a QDialog asking for: motor name, diameter (mm), length (mm),
        propellant mass (g), total mass (g).
        On accept, emit export_eng_requested with filled metadata dict.
        """
        ...
```

---

## `desktop_app/ui/connect_panel.py`

```python
"""
Bluetooth COM port discovery and connection widget.
Lives in the toolbar of MainWindow.
Auto-scans for ports on open. Shows dropdown + Connect/Disconnect button.
"""
from PyQt6.QtWidgets import QWidget, QHBoxLayout, QComboBox, QPushButton, QLabel
from PyQt6.QtCore import pyqtSignal
from core.comms import list_bt_ports


class ConnectPanel(QWidget):
    connect_requested    = pyqtSignal(str)   # port name
    disconnect_requested = pyqtSignal()

    def __init__(self, parent=None):
        """
        Build horizontal layout: [port dropdown] [Refresh] [Connect/Disconnect] [status dot].
        Call refresh_ports() on init.
        """
        ...

    def refresh_ports(self) -> None:
        """Call list_bt_ports(), populate dropdown. Select ORBIT-TestStand port if found."""
        ...

    def set_connected(self, port: str) -> None:
        """Update status dot to green. Change button to 'Disconnect'. Disable dropdown."""
        ...

    def set_disconnected(self) -> None:
        """Update status dot to red. Change button to 'Connect'. Enable dropdown."""
        ...
```

---

## `desktop_app/main.py`

```python
"""
Application entry point.
"""
import sys
from PyQt6.QtWidgets import QApplication
from ui.main_window import MainWindow


def main():
    app = QApplication(sys.argv)
    app.setApplicationName("ORBIT Motor Test Stand")
    app.setStyle("Fusion")   # Use Fusion style for consistent cross-system look
    window = MainWindow()
    window.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
```

---

## Notes for Copilot

- **Always keep MOSFET_GATE_PIN LOW** in any exception handler, especially in `main.py` and `state_machine.py`.
- The **CRC function** is defined once in this spec — copy it exactly to both `pico_firmware/comms.py` and a shared desktop module. Do not reimplement it differently.
- On the Pico, **Core 1 must never touch BT/comms** — only Core 0 does. Core 1 only reads the ADC and appends to the shared queue.
- All **struct packing is little-endian** (`<`) unless noted otherwise.
- **Do not use asyncio on the Pico** — use dual-core threading (`_thread`) + polling loops. MicroPython's asyncio adds too much overhead at 7200 SPS.
- The **ADS1262 SPI clock** must not exceed 2 MHz in continuous conversion mode.
- **PyQt6 signals** must be used to pass data from `CommsThread` to the GUI — never update Qt widgets directly from a non-GUI thread.
- Keep all **physical units consistent**: force in **Newtons**, time in **seconds**, raw ADC values in **counts** (int32). Conversion happens in `calibration.apply_calibration()` only.