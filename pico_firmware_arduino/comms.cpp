// comms.cpp — Bluetooth Classic SPP packet framing implementation.
// Wire format: [0xAA][SEQ_H][SEQ_L][TYPE][LEN][PAYLOAD...][CRC_L][CRC_H]
// CRC-16/CCITT over bytes [0xAA .. end of payload], sent little-endian.

#include "comms.h"

void BTComms::begin() {
#if ARROW_USE_SERIALBT
    // rp2040 SerialBT API uses begin(baud). Device name is set separately.
    SerialBT.setName(BT_DEVICE_NAME);
    SerialBT.begin(115200);
#else
    // Fallback transport when BT Classic is disabled: USB CDC Serial.
    Serial.begin(115200);
#endif
    _seqCounter = 0;
    _rxHead     = 0;
    _rxTail     = 0;
    _connected  = false;
}

bool BTComms::isConnected() {
#if ARROW_USE_SERIALBT
    // SerialBT exposes connection state via operator bool(), not connected().
    _connected = (bool)SerialBT;
#else
    // USB CDC can stream without strict connection semantics.
    _connected = true;
#endif
    return _connected;
}

// ── Receive path ───────────────────────────────────────────────────────────

void BTComms::_drainSerial() {
#if ARROW_USE_SERIALBT
    while (SerialBT.available()) {
        uint16_t next = (_rxHead + 1) % RX_BUF_SIZE;
        if (next == _rxTail) break;  // Buffer full; stop draining to avoid overwrite
        _rxBuf[_rxHead] = (uint8_t)SerialBT.read();
        _rxHead = next;
    }
#else
    while (Serial.available()) {
        uint16_t next = (_rxHead + 1) % RX_BUF_SIZE;
        if (next == _rxTail) break;
        _rxBuf[_rxHead] = (uint8_t)Serial.read();
        _rxHead = next;
    }
#endif
}

uint16_t _rxBufUsed(uint16_t head, uint16_t tail) {
    return (head >= tail) ? (head - tail) : (RX_BUF_SIZE - tail + head);
}

void BTComms::_discardByte() {
    if (_rxTail != _rxHead) {
        _rxTail = (_rxTail + 1) % RX_BUF_SIZE;
    }
}

// Access the Nth byte from _rxTail without advancing the pointer.
static uint8_t _peek(const uint8_t* buf, uint16_t tail, uint16_t n) {
    return buf[(tail + n) % RX_BUF_SIZE];
}

bool BTComms::_tryParse(InPacket& out) {
    // Minimum packet: header(5) + CRC(2) = 7 bytes
    if (_rxBufUsed(_rxHead, _rxTail) < 7) return false;

    // Scan forward to find start byte
    while (_rxBufUsed(_rxHead, _rxTail) > 0 && _peek(_rxBuf, _rxTail, 0) != PACKET_START_BYTE) {
        _discardByte();
    }

    if (_rxBufUsed(_rxHead, _rxTail) < 7) return false;

    uint8_t pktLen = _peek(_rxBuf, _rxTail, 4);  // LEN field
    if (pktLen > MAX_PAYLOAD_LEN) {
        // Bogus length; discard start byte and re-sync
        _discardByte();
        return false;
    }

    uint16_t totalLen = 5 + pktLen + 2;  // header + payload + CRC
    if (_rxBufUsed(_rxHead, _rxTail) < totalLen) return false;

    // Copy packet bytes into a contiguous scratch buffer for CRC calculation
    uint8_t scratch[5 + MAX_PAYLOAD_LEN + 2];
    for (uint16_t i = 0; i < totalLen; i++) {
        scratch[i] = _peek(_rxBuf, _rxTail, i);
    }

    // Verify CRC over header + payload (all bytes before the CRC pair)
    uint16_t calcCrc = crc16(scratch, 5 + pktLen);
    uint8_t  crcL    = scratch[5 + pktLen];      // CRC_L on wire
    uint8_t  crcH    = scratch[5 + pktLen + 1];  // CRC_H on wire
    uint16_t recvCrc = ((uint16_t)crcH << 8) | crcL;

    if (calcCrc != recvCrc) {
        // Bad CRC: discard start byte and re-sync
        _discardByte();
        return false;
    }

    // Valid packet — fill output and advance tail
    out.seq        = ((uint16_t)scratch[1] << 8) | scratch[2];
    out.type       = scratch[3];
    out.payloadLen = pktLen;
    for (uint8_t i = 0; i < pktLen; i++) {
        out.payload[i] = scratch[5 + i];
    }

    // Consume all totalLen bytes from the ring buffer
    for (uint16_t i = 0; i < totalLen; i++) {
        _discardByte();
    }
    return true;
}

bool BTComms::recvPacket(InPacket& out) {
    if (!isConnected()) return false;
    _drainSerial();
    return _tryParse(out);
}

// ── Send path ──────────────────────────────────────────────────────────────

void BTComms::sendPacket(uint8_t pktType, const uint8_t* payload, uint8_t payloadLen) {
    if (!isConnected()) return;

    uint8_t seqH = (uint8_t)(_seqCounter >> 8);
    uint8_t seqL = (uint8_t)(_seqCounter & 0xFF);
    _seqCounter  = (_seqCounter + 1) & 0xFFFF;

    // Build header (5 bytes) + payload into a scratch buffer for CRC
    uint8_t scratch[5 + MAX_PAYLOAD_LEN];
    scratch[0] = PACKET_START_BYTE;
    scratch[1] = seqH;
    scratch[2] = seqL;
    scratch[3] = pktType;
    scratch[4] = payloadLen;
    for (uint8_t i = 0; i < payloadLen && i < MAX_PAYLOAD_LEN; i++) {
        scratch[5 + i] = payload[i];
    }

    uint16_t crc  = crc16(scratch, 5 + payloadLen);
    uint8_t  crcL = (uint8_t)(crc & 0xFF);   // CRC_L — sent first (little-endian)
    uint8_t  crcH = (uint8_t)(crc >> 8);     // CRC_H — sent second

    // Write in one burst to minimise BT fragmentation
#if ARROW_USE_SERIALBT
    SerialBT.write(scratch, 5 + payloadLen);
    SerialBT.write(crcL);
    SerialBT.write(crcH);
#else
    Serial.write(scratch, 5 + payloadLen);
    Serial.write(crcL);
    Serial.write(crcH);
#endif
}
