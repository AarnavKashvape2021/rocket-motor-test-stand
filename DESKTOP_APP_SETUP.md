# Desktop App Setup

This guide covers setup and operation for the ARROW desktop application in `desktop_app/`.

## 1. Environment

Recommended runtime:
- Python 3.11
- Windows host with serial COM access

## 2. Install Dependencies

From repository root:

```powershell
cd desktop_app
pip install -r requirements.txt
```

Dependencies include:
- PyQt6
- pyqtgraph
- pyserial
- numpy
- scipy

## 3. Run the App

```powershell
cd desktop_app
python main.py
```

Expected behavior:
- Main window opens with tabs: Live Test, Arm/Fire, Calibration, Results
- Connection controls are available from the toolbar panel

## 4. Connect to Firmware

1. Start firmware on Pico 2W.
2. Identify the correct COM port.
3. Connect through the app's Connect panel.
4. Verify status changes to connected.

## 5. Typical Operator Flow

1. Connect to device
2. Verify continuity status
3. Arm with desired timeout
4. Fire with desired pulse duration
5. Monitor live data
6. Review and export results (`.csv` and `.eng`)

## 6. Data and Analysis

- Analysis pipeline is in `desktop_app/core/analysis.py`
- Export pipeline is in `desktop_app/core/exporter.py`
- Shared protocol constants are in `desktop_app/core/config_shared.py`

## 7. Troubleshooting

### No COM ports shown

1. Reconnect device.
2. Confirm firmware is running.
3. Confirm Windows created a COM device.

### Connected but no data

1. Verify protocol framing and CRC constants match firmware.
2. Verify packet type constants match both sides.
3. Verify firmware is sending `PKT_DATA` and `PKT_STATUS`.

### UI updates but commands do nothing

1. Verify state machine command gating on firmware side.
2. Verify command payload lengths and endianness.
3. Check ACK handling and result codes.

## 8. Related Docs

- [PROTOCOL_REFERENCE.md](PROTOCOL_REFERENCE.md)
- [SAFETY_GUIDE.md](SAFETY_GUIDE.md)
- [FIRMWARE_SETUP.md](FIRMWARE_SETUP.md)
- [plan.md](plan.md)
