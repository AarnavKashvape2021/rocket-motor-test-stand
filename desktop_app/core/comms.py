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
from core.config_shared import *


def build_packet(pkt_type: int, payload: bytes, seq: int = 0) -> bytes:
    """Build a framed packet with CRC. Module-level utility; also used by CommsThread."""
    seq_h = (seq >> 8) & 0xFF
    seq_l = seq & 0xFF
    header = bytes([PACKET_START_BYTE, seq_h, seq_l, pkt_type, len(payload)])
    body = header + payload
    crc = crc16(body)
    return body + bytes([crc & 0xFF, (crc >> 8) & 0xFF])


def parse_packet(data: bytes) -> dict | None:
    """Parse and CRC-validate a single complete packet. Returns dict or None on error."""
    if len(data) < 7 or data[0] != PACKET_START_BYTE:
        return None
    pkt_len = data[4]
    if len(data) < 7 + pkt_len:
        return None
    body = data[:5 + pkt_len]
    received_crc = (data[6 + pkt_len] << 8) | data[5 + pkt_len]
    if crc16(body) != received_crc:
        return None
    return {
        'seq':     (data[1] << 8) | data[2],
        'type':    data[3],
        'payload': data[5:5 + pkt_len],
    }


def parse_data_payload(payload: bytes) -> dict | None:
    """
    Parse a PKT_DATA payload. Supports both v1 (9-byte) and v2 (15-byte) formats.

    Returns a dict with keys:
        timestamp_us, raw_counts, filtered, state, channel, status

    Returns None if the payload length is unrecognised.
    """
    if len(payload) == PKT_DATA_V2_LEN:
        ts, raw, filt, state, channel, status = struct.unpack('<IifBBB', payload)
        return {
            'timestamp_us': ts,
            'raw_counts':   raw,
            'filtered':     filt,
            'state':        state,
            'channel':      channel,
            'status':       status,
        }
    elif len(payload) == PKT_DATA_V1_LEN:
        ts, raw, state = struct.unpack('<IiB', payload)
        return {
            'timestamp_us': ts,
            'raw_counts':   raw,
            'filtered':     0.0,
            'state':        state,
            'channel':      PKT_DATA_CH_LOADCELL,
            'status':       0,
        }
    return None


def list_bt_ports() -> list[str]:
    """List available COM ports (BT SPP connections)."""
    ports = []
    for port_info in serial.tools.list_ports.comports():
        if 'Bluetooth' in port_info.description or 'COM' in port_info.port:
            ports.append(port_info.port)
    return ports


class CommsThread(QThread):
    """Serial communication thread running in background."""

    # Qt signals emitted when packets are received
    packet_received = pyqtSignal(int, int, bytes)  # (seq, pkt_type, payload)
    connection_changed = pyqtSignal(bool)           # (connected)
    status_updated = pyqtSignal(dict)               # (status_dict)

    def __init__(self, port: str):
        super().__init__()
        self.port = port
        self.serial_port = None
        self._running = False
        self._rx_buffer = bytearray()
        self._seq_counter = 0

    def run(self) -> None:
        """Main thread loop."""
        try:
            self.serial_port = serial.Serial(self.port, baudrate=115200, timeout=1)
            self._running = True
            self.connection_changed.emit(True)

            while self._running:
                if self.serial_port.in_waiting > 0:
                    data = self.serial_port.read(self.serial_port.in_waiting)
                    self._rx_buffer.extend(data)

                self._process_rx_buffer()
                self.msleep(10)

        except Exception as e:
            print(f"Comms error: {e}")
        finally:
            self._running = False
            if self.serial_port:
                self.serial_port.close()
            self.connection_changed.emit(False)

    def _process_rx_buffer(self) -> None:
        """Parse complete packets from rx_buffer."""
        while len(self._rx_buffer) >= 7:
            if self._rx_buffer[0] != PACKET_START_BYTE:
                # Scan for the next start byte in one O(N) pass
                idx = self._rx_buffer.find(PACKET_START_BYTE, 1)
                if idx == -1:
                    self._rx_buffer.clear()
                    return
                del self._rx_buffer[:idx]
                continue

            pkt_len = self._rx_buffer[4]
            total_len = 7 + pkt_len

            if len(self._rx_buffer) < total_len:
                break  # wait for more data

            pkt_data = bytes(self._rx_buffer[:total_len])
            del self._rx_buffer[:total_len]

            # Verify CRC
            body = pkt_data[:5 + pkt_len]
            received_crc = (pkt_data[6 + pkt_len] << 8) | pkt_data[5 + pkt_len]
            calculated_crc = crc16(body)

            if calculated_crc != received_crc:
                continue  # CRC mismatch; packet already consumed, continue scanning

            seq = (pkt_data[1] << 8) | pkt_data[2]
            pkt_type = pkt_data[3]
            payload = pkt_data[5:5 + pkt_len]

            self.packet_received.emit(seq, pkt_type, payload)

    def send_command(self, pkt_type: int, payload: bytes) -> None:
        """
        Send a command to Pico.

        Args:
            pkt_type: packet type
            payload: payload bytes
        """
        if not self.serial_port or not self.serial_port.is_open:
            return

        pkt = self._build_packet(pkt_type, payload)
        try:
            self.serial_port.write(pkt)
        except Exception as e:
            print(f"Send error: {e}")

    def _build_packet(self, pkt_type: int, payload: bytes) -> bytes:
        """Build a packet with framing and CRC."""
        seq = self._seq_counter
        self._seq_counter = (self._seq_counter + 1) & 0xFFFF
        return build_packet(pkt_type, payload, seq=seq)

    def stop(self) -> None:
        """Stop the thread."""
        self._running = False
        self.wait()
