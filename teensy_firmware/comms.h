#pragma once
// comms.h — UART-to-ESP32-CAM communication layer for Teensy 4.1.
// Packets are sent/received over Serial3 (pins 14/15) at UART_ESP32_BAUD.
// The ESP32-CAM bridges these packets transparently via WiFi TCP (port 8888).
// Connection state is read from BT_CONN_PIN (pin 16, driven by ESP32-CAM).
//
// Packet wire format (identical to desktop_app/core/comms.py):
//   [0xAA][SEQ_H][SEQ_L][TYPE][LEN][...PAYLOAD...][CRC_L][CRC_H]
//   CRC-16/CCITT over all bytes from 0xAA through end of payload (inclusive).
//   CRC is sent little-endian on the wire: CRC_L first, then CRC_H.
//   All multi-byte payload fields are little-endian.
//
// ESP32 debug forwarding:
//   The ESP32 sends ASCII debug lines prefixed with '#' over the UART.
//   _drainSerial() intercepts these and prints [ESP] ... to USB Serial (Serial).
//   These bytes never enter the packet ring buffer.

#include <Arduino.h>
#include "config.h"
#include "crc16.h"

constexpr uint8_t  MAX_PAYLOAD_LEN = 64;
constexpr uint16_t RX_BUF_SIZE     = 256;

struct InPacket {
    uint16_t seq;
    uint8_t  type;
    uint8_t  payload[MAX_PAYLOAD_LEN];
    uint8_t  payloadLen;
};

class BTComms {
public:
    BTComms() : _seqCounter(0), _rxHead(0), _rxTail(0), _connected(false),
                _espDbgActive(false), _espDbgIdx(0) {}

    void begin();
    bool isConnected();

    // Drain Serial3 and forward any ESP32 '#'-prefixed debug lines to USB Serial.
    // Call unconditionally every loop() iteration — does not require isConnected().
    void tick();

    bool recvPacket(InPacket& out);
    void sendPacket(uint8_t pktType, const uint8_t* payload, uint8_t payloadLen);
    void sendPacket(uint8_t pktType) { sendPacket(pktType, nullptr, 0); }

private:
    uint16_t _seqCounter;
    uint8_t  _rxBuf[RX_BUF_SIZE];
    uint16_t _rxHead;
    uint16_t _rxTail;
    bool     _connected;

    // ESP32 debug line accumulator
    char     _espDbgBuf[128];
    uint8_t  _espDbgIdx;
    bool     _espDbgActive;

    void _drainSerial();
    bool _tryParse(InPacket& out);
    void _discardByte();
};
