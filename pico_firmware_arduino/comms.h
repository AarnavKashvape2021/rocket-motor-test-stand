#pragma once
// comms.h — Bluetooth Classic SPP communication layer.
// Uses SerialBT (BTstack via Earle Philhower arduino-pico) for BT Classic SPP.
// If Bluetooth Classic is not enabled in board settings, falls back to USB Serial.
//
// Packet wire format (identical to desktop_app/core/comms.py):
//   [0xAA][SEQ_H][SEQ_L][TYPE][LEN][...PAYLOAD...][CRC_L][CRC_H]
//   CRC-16/CCITT over all bytes from 0xAA through end of payload (inclusive).
//   CRC is sent little-endian on the wire: CRC_L first, then CRC_H.
//   All multi-byte payload fields are little-endian.

#include <Arduino.h>
#include "config.h"
#include "crc16.h"

// Auto-detect BT Classic availability from board build flags.
// If unavailable, compile with USB Serial transport so firmware still builds.
#if defined(ENABLE_CLASSIC) && ENABLE_CLASSIC
#define ARROW_USE_SERIALBT 1
#include <SerialBT.h>
#else
#define ARROW_USE_SERIALBT 0
#endif

// Maximum supported payload size (must fit in RX ring buffer between framing bytes)
constexpr uint8_t MAX_PAYLOAD_LEN = 64;

// Internal RX ring buffer capacity (bytes)
constexpr uint16_t RX_BUF_SIZE = 256;

// Parsed inbound packet
struct InPacket {
    uint16_t seq;
    uint8_t  type;
    uint8_t  payload[MAX_PAYLOAD_LEN];
    uint8_t  payloadLen;
};

class BTComms {
public:
    BTComms() : _seqCounter(0), _rxHead(0), _rxTail(0), _connected(false) {}

    // Start BT Classic SPP advertising as BT_DEVICE_NAME.
    void begin();

    // Returns true if a client is currently connected.
    bool isConnected();

    // Read any available bytes from SerialBT into the internal RX ring buffer,
    // then scan for a complete, CRC-valid packet.
    // Returns true and fills `out` if a valid packet was found, false otherwise.
    bool recvPacket(InPacket& out);

    // Build and send a packet via BT.
    // payload may be nullptr if payloadLen == 0.
    void sendPacket(uint8_t pktType, const uint8_t* payload, uint8_t payloadLen);

    // Convenience overload for zero-payload packets.
    void sendPacket(uint8_t pktType) { sendPacket(pktType, nullptr, 0); }

private:
    uint16_t _seqCounter;

    // Linear receive buffer — packets are short and arrive infrequently.
    uint8_t  _rxBuf[RX_BUF_SIZE];
    uint16_t _rxHead;  // Next write position
    uint16_t _rxTail;  // Next read/parse position
    bool     _connected;

    // Drain bytes from SerialBT into _rxBuf.
    void _drainSerial();

    // Try to parse one complete packet starting at _rxTail.
    // Returns true and fills `out` on success; advances _rxTail past the packet.
    bool _tryParse(InPacket& out);

    // Discard the oldest byte in the buffer (called when 0xAA sync search advances).
    void _discardByte();
};
