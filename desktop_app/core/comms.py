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
    connection_changed = pyqtSignal(bool)  # (connected)
    status_updated = pyqtSignal(dict)  # (status_dict)

    def __init__(self, port: str):
        """
        Initialize comms thread.

        Args:
            port: COM port name (e.g., "COM3")
        """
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
                # Read available data
                if self.serial_port.in_waiting > 0:
                    data = self.serial_port.read(self.serial_port.in_waiting)
                    self._rx_buffer.extend(data)

                # Try to parse packets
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
            # Look for start byte
            if self._rx_buffer[0] != PACKET_START_BYTE:
                self._rx_buffer.pop(0)
                continue

            # Check if we have enough bytes for header + length
            pkt_len = self._rx_buffer[4]
            total_len = 7 + pkt_len  # Start + seq + type + len + payload + crc

            if len(self._rx_buffer) < total_len:
                break  # Not enough data yet

            # Extract packet
            pkt_data = bytes(self._rx_buffer[:total_len])
            self._rx_buffer = self._rx_buffer[total_len:]

            # Verify CRC
            body = pkt_data[:5 + pkt_len]
            received_crc = (pkt_data[6 + pkt_len] << 8) | pkt_data[5 + pkt_len]
            calculated_crc = crc16(body)

            if calculated_crc != received_crc:
                continue  # CRC mismatch, skip

            # Parse packet
            seq = (pkt_data[1] << 8) | pkt_data[2]
            pkt_type = pkt_data[3]
            payload = pkt_data[5:5 + pkt_len]

            # Emit signal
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

        seq_h = (seq >> 8) & 0xFF
        seq_l = seq & 0xFF
        pkt_len = len(payload)

        header = bytes([PACKET_START_BYTE, seq_h, seq_l, pkt_type, pkt_len])
        body = header + payload

        crc = crc16(body)
        crc_l = crc & 0xFF
        crc_h = (crc >> 8) & 0xFF

        return body + bytes([crc_l, crc_h])

    def stop(self) -> None:
        """Stop the thread."""
        self._running = False
        self.wait()
