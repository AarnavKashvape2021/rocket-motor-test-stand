import sys, struct
sys.path.insert(0, 'desktop_app')
from core.comms import build_packet, parse_packet
from core.config_shared import PKT_DATA, PACKET_START_BYTE, PKT_DATA_V2_LEN

def test_pkt_data_v2_round_trip():
    ts_us    = 1_234_567
    raw      = -50000
    filtered = 9.81
    state    = 0x01  # STATE_ARMED
    channel  = 0
    status   = 0x08

    payload = struct.pack('<IifBBB', ts_us, raw, filtered, state, channel, status)
    assert len(payload) == PKT_DATA_V2_LEN, f"payload must be {PKT_DATA_V2_LEN} bytes, got {len(payload)}"

    pkt    = build_packet(PKT_DATA, payload, seq=1)
    result = parse_packet(pkt)
    assert result is not None, "parse_packet returned None"
    assert result['type'] == PKT_DATA
    assert result['payload'] == payload

    ts2, raw2, filt2, state2, ch2, status2 = struct.unpack('<IifBBB', result['payload'])
    assert ts2    == ts_us
    assert raw2   == raw
    assert abs(filt2 - filtered) < 0.001
    assert state2 == state
    assert ch2    == channel
    assert status2 == status
    print(f"PASS PKT_DATA v2 round-trip: ts={ts2}, raw={raw2}, filt={filt2:.3f}, ch={ch2}, status={status2:#04x}")

if __name__ == '__main__':
    test_pkt_data_v2_round_trip()
    print("PASS PKT_DATA v2 test")
