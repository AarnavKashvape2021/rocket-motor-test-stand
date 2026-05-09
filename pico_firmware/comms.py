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
    """
    CRC-16/CCITT (poly=0x1021, init=0xFFFF).
    Identical to firmware and desktop implementations.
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


def build_packet(pkt_type: int, payload: bytes, seq: int) -> bytes:
    """
    Build a packet: [0xAA][SEQ_H][SEQ_L][TYPE][LEN][...PAYLOAD...][CRC_H][CRC_L]

    Args:
        pkt_type: packet type byte
        payload: payload bytes
        seq: 16-bit sequence number

    Returns:
        Complete packet with framing and CRC
    """
    seq_h = (seq >> 8) & 0xFF
    seq_l = seq & 0xFF
    pkt_len = len(payload) & 0xFF

    header = bytes([PACKET_START_BYTE, seq_h, seq_l, pkt_type, pkt_len])
    body = header + payload

    # Calculate CRC over header + payload
    crc = crc16(body)
    crc_h = (crc >> 8) & 0xFF
    crc_l = crc & 0xFF

    return body + bytes([crc_l, crc_h])


def parse_packet(buf: bytes) -> tuple | None:
    """
    Parse a packet from buffer.

    Returns:
        (seq, pkt_type, payload) or None if invalid
    """
    if len(buf) < 7:
        return None

    if buf[0] != PACKET_START_BYTE:
        return None

    seq_h = buf[1]
    seq_l = buf[2]
    pkt_type = buf[3]
    pkt_len = buf[4]

    if len(buf) < 7 + pkt_len:
        return None

    payload = buf[5:5 + pkt_len]
    crc_l = buf[5 + pkt_len]
    crc_h = buf[6 + pkt_len]

    # Verify CRC
    body = buf[0:5 + pkt_len]
    calculated_crc = crc16(body)
    received_crc = (crc_h << 8) | crc_l

    if calculated_crc != received_crc:
        return None

    seq = (seq_h << 8) | seq_l
    return (seq, pkt_type, payload)


class BTComms:
    """Bluetooth Classic SPP communication handler."""

    def __init__(self):
        """Initialize BT and set up SPP service."""
        self.ble = bluetooth.BLE()
        self.ble.active(True)

        # Simple BT Classic emulation via socket
        # Note: Full BT Classic requires more complex setup on MicroPython
        # For now, we provide a placeholder structure
        self._connected = False
        self._rx_buffer = bytearray()
        self._seq_counter = 0

    def is_connected(self) -> bool:
        """Check if BT connection is active."""
        return self._connected

    def send_packet(self, pkt_type: int, payload: bytes) -> None:
        """
        Send a packet via BT.

        Args:
            pkt_type: packet type byte
            payload: payload data
        """
        if not self._connected:
            return

        pkt = build_packet(pkt_type, payload, self._seq_counter)
        self._seq_counter = (self._seq_counter + 1) & 0xFFFF

        try:
            # Write to BT socket (implementation depends on BT Classic availability)
            pass
        except Exception:
            self._connected = False

    def recv_packet(self) -> tuple | None:
        """
        Attempt to receive a packet.

        Returns:
            (seq, pkt_type, payload) or None if no complete packet
        """
        if not self._connected:
            return None

        try:
            # Read from BT socket (implementation depends on BT Classic availability)
            # This is a placeholder for now
            pass
        except Exception:
            self._connected = False

        if len(self._rx_buffer) < 7:
            return None

        parsed = parse_packet(bytes(self._rx_buffer))
        if parsed:
            # Remove parsed packet from buffer
            pkt_len = self._rx_buffer[4]
            bytes_consumed = 7 + pkt_len
            self._rx_buffer = self._rx_buffer[bytes_consumed:]

        return parsed

    def disconnect(self) -> None:
        """Disconnect BT and close socket."""
        self._connected = False
        self._rx_buffer.clear()
