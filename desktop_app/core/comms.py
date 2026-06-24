"""
TCP communication thread for desktop app.
Connects to ESP32-CAM WiFi bridge via TCP socket (host:port).
Runs in a background QThread. Emits Qt signals for received packets.
Handles packet framing, CRC validation, and ACK tracking.
"""
import socket
import struct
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


class CommsThread(QThread):
    """TCP communication thread running in background."""

    # Qt signals emitted when packets are received
    packet_received    = pyqtSignal(int, int, bytes)  # (seq, pkt_type, payload)
    connection_changed = pyqtSignal(bool)              # (connected)
    status_updated     = pyqtSignal(dict)              # (status_dict)

    def __init__(self, host: str, port: int):
        super().__init__()
        self.host = host
        self.port = port
        self._sock = None
        self._running = False
        self._rx_buffer = bytearray()
        self._seq_counter = 0

    def run(self) -> None:
        """Main thread loop."""
        try:
            self._sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self._sock.settimeout(1.0)
            self._sock.connect((self.host, self.port))
            self._running = True
            self.connection_changed.emit(True)

            while self._running:
                try:
                    data = self._sock.recv(4096)
                    if not data:
                        break  # server closed connection
                    self._rx_buffer.extend(data)
                    self._process_rx_buffer()
                except socket.timeout:
                    pass  # no data in this window; loop again
                except OSError:
                    break

        except Exception as e:
            print(f"Comms error: {e}")
        finally:
            self._running = False
            if self._sock:
                try:
                    self._sock.close()
                except OSError:
                    pass
                self._sock = None
            self.connection_changed.emit(False)

    def _process_rx_buffer(self) -> None:
        """Parse complete packets from rx_buffer."""
        while len(self._rx_buffer) >= 7:
            if self._rx_buffer[0] != PACKET_START_BYTE:
                idx = self._rx_buffer.find(PACKET_START_BYTE, 1)
                if idx == -1:
                    self._rx_buffer.clear()
                    return
                del self._rx_buffer[:idx]
                continue

            pkt_len = self._rx_buffer[4]
            total_len = 7 + pkt_len

            if len(self._rx_buffer) < total_len:
                break

            pkt_data = bytes(self._rx_buffer[:total_len])
            del self._rx_buffer[:total_len]

            body = pkt_data[:5 + pkt_len]
            received_crc = (pkt_data[6 + pkt_len] << 8) | pkt_data[5 + pkt_len]
            if crc16(body) != received_crc:
                continue

            seq = (pkt_data[1] << 8) | pkt_data[2]
            pkt_type = pkt_data[3]
            payload = pkt_data[5:5 + pkt_len]

            self.packet_received.emit(seq, pkt_type, payload)

    def send_command(self, pkt_type: int, payload: bytes) -> None:
        """Send a command packet over the TCP socket."""
        if not self._sock:
            return
        pkt = self._build_packet(pkt_type, payload)
        try:
            self._sock.sendall(pkt)
        except Exception as e:
            print(f"Send error: {e}")

    def _build_packet(self, pkt_type: int, payload: bytes) -> bytes:
        seq = self._seq_counter
        self._seq_counter = (self._seq_counter + 1) & 0xFFFF
        return build_packet(pkt_type, payload, seq=seq)

    def stop(self) -> None:
        """Stop the thread and close the socket."""
        self._running = False
        if self._sock:
            try:
                self._sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        self.wait()
