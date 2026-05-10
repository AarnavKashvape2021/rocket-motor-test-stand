# ORBIT Protocol Reference

This document defines the packet protocol between firmware and desktop app.

> **WARNING:** Any protocol change must be applied to both firmware and desktop app in the same change.

## Framing

All packets use this format:

```
[START][SEQ_H][SEQ_L][TYPE][LEN][PAYLOAD...][CRC_L][CRC_H]
```

- `START`: `0xAA`
- `SEQ`: uint16 sequence number
- `TYPE`: uint8 packet type
- `LEN`: uint8 payload length
- `CRC`: CRC-16/CCITT over `[START..PAYLOAD]`

## Endianness

- Multi-byte payload fields are little-endian.
- CRC bytes on wire are sent as low-byte then high-byte.

## Packet Types

| Value | Name | Direction | Description |
|---|---|---|---|
| `0x01` | `PKT_DATA` | Pico -> Desktop | Timestamped ADC sample |
| `0x02` | `PKT_STATUS` | Pico -> Desktop | State and continuity heartbeat |
| `0x10` | `CMD_TARE` | Desktop -> Pico | Tare request |
| `0x11` | `CMD_ARM` | Desktop -> Pico | Arm request |
| `0x12` | `CMD_FIRE` | Desktop -> Pico | Fire request |
| `0x13` | `CMD_DISARM` | Desktop -> Pico | Disarm request |
| `0x14` | `CMD_SET_RATE` | Desktop -> Pico | ADC rate selection |
| `0x15` | `CMD_SET_CALIB` | Desktop -> Pico | Set calibration constants |
| `0x16` | `CMD_GET_CALIB` | Desktop -> Pico | Request calibration constants |
| `0x17` | `PKT_CALIB_RESP` | Pico -> Desktop | Calibration response |
| `0xFF` | `PKT_ACK` | Both directions | Command acknowledgement |

## Payload Definitions

### `PKT_DATA` payload (`9` bytes)

```
[timestamp_us:uint32 LE][raw_adc:int32 LE][state:uint8]
```

### `PKT_STATUS` payload (`7` bytes)

```
[state:uint8][continuity:uint8][battery_mv:uint16 LE][arm_remaining_s:uint16 LE][packet_loss_pct:uint8]
```

### `CMD_ARM` payload (`2` bytes)

```
[window_s:uint16 LE]
```

### `CMD_FIRE` payload (`2` bytes)

```
[pulse_ms:uint16 LE]
```

### `CMD_SET_RATE` payload (`1` byte)

```
[sps_code:uint8]
```

`sps_code` mapping:
- `0` -> 400 SPS
- `1` -> 1200 SPS
- `2` -> 7200 SPS
- `3` -> 14400 SPS

### `CMD_SET_CALIB` payload (`8` bytes)

```
[offset:int32 LE][scale_x1e9:int32 LE]
```

### `PKT_CALIB_RESP` payload (`8` bytes)

```
[offset:int32 LE][scale_x1e9:int32 LE]
```

### `PKT_ACK` payload (`3` bytes)

```
[acked_seq:uint16 LE][result:uint8]
```

ACK result codes:
- `0` -> `ACK_OK`
- `1` -> `ACK_REJECTED`
- `2` -> `ACK_ERROR`

## State and Continuity Codes

State byte values:
- `0x00`: `STATE_IDLE`
- `0x01`: `STATE_ARMED`
- `0x02`: `STATE_FIRING`
- `0x03`: `STATE_COOLDOWN`
- `0xFF`: `STATE_FAULT`

Continuity byte values:
- `0x00`: `CONT_UNKNOWN`
- `0x01`: `CONT_GOOD`
- `0x02`: `CONT_OPEN`
- `0x03`: `CONT_SHORT`

## CRC-16 Reference Implementation

```python
def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc <<= 1
            if crc & 0x10000:
                crc ^= 0x1021
            crc &= 0xFFFF
    return crc
```

## Implementation Locations

- Firmware comms: `pico_firmware/comms.py`
- Desktop comms thread: `desktop_app/core/comms.py`
- Shared desktop constants: `desktop_app/core/config_shared.py`
- Firmware constants: `pico_firmware/config.py` and `pico_firmware_arduino/config.h`
- Canonical spec: [plan.md](plan.md)
