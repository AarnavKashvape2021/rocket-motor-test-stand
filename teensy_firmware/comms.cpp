// comms.cpp — UART-to-ESP32-CAM packet framing for Teensy 4.1.
// Wire format: [0xAA][SEQ_H][SEQ_L][TYPE][LEN][PAYLOAD...][CRC_L][CRC_H]
// CRC-16/CCITT over bytes [0xAA .. end of payload], sent little-endian.
// Serial3 (TX=pin14, RX=pin15) carries raw ARROW frames to/from the ESP32-CAM bridge.
// BT_CONN_PIN is driven by ESP32-CAM: HIGH=connected, LOW=disconnected.

#include "comms.h"

void BTComms::begin() {
    Serial3.begin(UART_ESP32_BAUD);
    pinMode(BT_CONN_PIN, INPUT_PULLDOWN);
    _seqCounter   = 0;
    _rxHead       = 0;
    _rxTail       = 0;
    _connected    = false;
    _espDbgActive = false;
    _espDbgIdx    = 0;
}

bool BTComms::isConnected() {
    _connected = (digitalRead(BT_CONN_PIN) == HIGH);
    return _connected;
}

// ── Receive path ───────────────────────────────────────────────────────────

void BTComms::_drainSerial() {
    while (Serial3.available()) {
        uint8_t b = (uint8_t)Serial3.read();

        // ESP32 debug line: '#' ... '\n' → forward to USB Serial, skip ring buffer
        if (_espDbgActive) {
            if (b == '\n' || _espDbgIdx >= (uint8_t)(sizeof(_espDbgBuf) - 1)) {
                _espDbgBuf[_espDbgIdx] = '\0';
                Serial.print("[ESP] ");
                Serial.println(_espDbgBuf);
                _espDbgActive = false;
                _espDbgIdx    = 0;
            } else if (b != '\r') {
                _espDbgBuf[_espDbgIdx++] = (char)b;
            }
            continue;
        }
        if (b == '#') {
            _espDbgActive = true;
            _espDbgIdx    = 0;
            continue;
        }

        uint16_t next = (_rxHead + 1) % RX_BUF_SIZE;
        if (next == _rxTail) break;  // Buffer full
        _rxBuf[_rxHead] = b;
        _rxHead = next;
    }
}

void BTComms::tick() {
    _drainSerial();
}

uint16_t _rxBufUsed(uint16_t head, uint16_t tail) {
    return (head >= tail) ? (head - tail) : (RX_BUF_SIZE - tail + head);
}

void BTComms::_discardByte() {
    if (_rxTail != _rxHead) {
        _rxTail = (_rxTail + 1) % RX_BUF_SIZE;
    }
}

static uint8_t _peek(const uint8_t* buf, uint16_t tail, uint16_t n) {
    return buf[(tail + n) % RX_BUF_SIZE];
}

bool BTComms::_tryParse(InPacket& out) {
    if (_rxBufUsed(_rxHead, _rxTail) < 7) return false;

    while (_rxBufUsed(_rxHead, _rxTail) > 0 && _peek(_rxBuf, _rxTail, 0) != PACKET_START_BYTE) {
        _discardByte();
    }

    if (_rxBufUsed(_rxHead, _rxTail) < 7) return false;

    uint8_t pktLen = _peek(_rxBuf, _rxTail, 4);
    if (pktLen > MAX_PAYLOAD_LEN) {
        _discardByte();
        return false;
    }

    uint16_t totalLen = 5 + pktLen + 2;
    if (_rxBufUsed(_rxHead, _rxTail) < totalLen) return false;

    uint8_t scratch[5 + MAX_PAYLOAD_LEN + 2];
    for (uint16_t i = 0; i < totalLen; i++) {
        scratch[i] = _peek(_rxBuf, _rxTail, i);
    }

    uint16_t calcCrc = crc16(scratch, 5 + pktLen);
    uint8_t  crcL    = scratch[5 + pktLen];
    uint8_t  crcH    = scratch[5 + pktLen + 1];
    uint16_t recvCrc = ((uint16_t)crcH << 8) | crcL;

    if (calcCrc != recvCrc) {
        _discardByte();
        return false;
    }

    out.seq        = ((uint16_t)scratch[1] << 8) | scratch[2];
    out.type       = scratch[3];
    out.payloadLen = pktLen;
    for (uint8_t i = 0; i < pktLen; i++) {
        out.payload[i] = scratch[5 + i];
    }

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
    uint8_t  crcL = (uint8_t)(crc & 0xFF);
    uint8_t  crcH = (uint8_t)(crc >> 8);

    Serial3.write(scratch, 5 + payloadLen);
    Serial3.write(crcL);
    Serial3.write(crcH);
}
