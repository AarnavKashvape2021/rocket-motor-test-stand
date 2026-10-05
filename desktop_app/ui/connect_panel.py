"""
Bluetooth serial connection widget.
Shows COM port dropdown, refresh button, and Connect/Disconnect buttons.
"""
import serial.tools.list_ports
from PyQt6.QtWidgets import (
    QWidget, QHBoxLayout, QComboBox, QPushButton, QLabel
)
from PyQt6.QtCore import pyqtSignal
from core.config_shared import BT_BAUD_RATE


def _get_outgoing_bt_ports() -> set[str]:
    """Return COM port names that are Windows BT SPP outgoing (client) ports.

    On Windows, pairing a BT SPP device creates two COM ports — one Outgoing
    (PC initiates RFCOMM to device) and one Incoming (device connects to PC).
    Only the Outgoing port will cause SerialBT.connected() to return true on
    the ESP32. Registry keys under BTHENUM prefixed with 'Dev_' identify the
    outgoing entries and carry the assigned COM port name.

    Returns an empty set on non-Windows, missing registry key, or any error.
    """
    try:
        import winreg
        ports: set[str] = set()
        bthenum = r"SYSTEM\CurrentControlSet\Enum\BTHENUM"
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, bthenum) as root:
            i = 0
            while True:
                try:
                    dev_name = winreg.EnumKey(root, i)
                    i += 1
                    if not dev_name.startswith("Dev_"):
                        continue
                    with winreg.OpenKey(root, dev_name) as dev_key:
                        j = 0
                        while True:
                            try:
                                instance = winreg.EnumKey(dev_key, j)
                                j += 1
                                try:
                                    params = f"{dev_name}\\{instance}\\Device Parameters"
                                    with winreg.OpenKey(root, params) as pk:
                                        name, _ = winreg.QueryValueEx(pk, "PortName")
                                        if isinstance(name, str) and name.startswith("COM"):
                                            ports.add(name)
                                except OSError:
                                    pass
                            except OSError:
                                break
                except OSError:
                    break
        return ports
    except Exception:
        return set()


class ConnectPanel(QWidget):
    """COM port selector and connection control widget."""

    connect_requested    = pyqtSignal(str, int)  # (port, baud)
    disconnect_requested = pyqtSignal()

    def __init__(self):
        super().__init__()
        self.setObjectName("connectPanel")
        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(8)

        self.status_chip = QLabel("Disconnected")
        self.status_chip.setObjectName("connectStatusDisconnected")
        layout.addWidget(self.status_chip)

        port_label = QLabel("Port")
        port_label.setObjectName("connectLabel")
        layout.addWidget(port_label)

        self.port_combo = QComboBox()
        self.port_combo.setMinimumWidth(260)
        self._port_devices: list[str] = []
        layout.addWidget(self.port_combo)

        self.refresh_btn = QPushButton("↻")
        self.refresh_btn.setFixedWidth(32)
        self.refresh_btn.setToolTip("Refresh COM port list")
        self.refresh_btn.clicked.connect(self._refresh_ports)
        layout.addWidget(self.refresh_btn)

        self.connect_btn = QPushButton("Connect")
        self.connect_btn.clicked.connect(self._on_connect)
        layout.addWidget(self.connect_btn)

        self.disconnect_btn = QPushButton("Disconnect")
        self.disconnect_btn.clicked.connect(self._on_disconnect)
        self.disconnect_btn.setEnabled(False)
        self.disconnect_btn.setObjectName("disconnectButton")
        layout.addWidget(self.disconnect_btn)

        self._pending_address = ""
        self._refresh_ports()

    def _refresh_ports(self) -> None:
        """Repopulate the COM port dropdown with port name, description, and BT direction."""
        prev_device = self._current_device()
        self.port_combo.clear()
        self._port_devices = []
        outgoing = _get_outgoing_bt_ports()
        first_outgoing_idx = -1
        for p in serial.tools.list_ports.comports():
            desc = (p.description or "").strip()
            # Windows appends "(COMx)" to BT descriptions — strip it to avoid redundancy
            desc = desc.replace(f"({p.device})", "").strip().rstrip("(").strip()
            display = f"{p.device} — {desc}" if desc and desc != p.device else p.device
            if p.device in outgoing:
                display += " [Outgoing]"
                if first_outgoing_idx == -1:
                    first_outgoing_idx = len(self._port_devices)
            self._port_devices.append(p.device)
            self.port_combo.addItem(display)
        # Restore previous selection; auto-select the outgoing BT port as fallback
        if prev_device in self._port_devices:
            self.port_combo.setCurrentIndex(self._port_devices.index(prev_device))
        elif first_outgoing_idx != -1:
            self.port_combo.setCurrentIndex(first_outgoing_idx)

    def _current_device(self) -> str:
        """Return the raw COM port name for the currently selected dropdown entry."""
        idx = self.port_combo.currentIndex()
        if 0 <= idx < len(self._port_devices):
            return self._port_devices[idx]
        return ""

    def _on_connect(self) -> None:
        port = self._current_device()
        if port:
            self._pending_address = port
            self.connect_requested.emit(port, BT_BAUD_RATE)

    def _on_disconnect(self) -> None:
        self.disconnect_requested.emit()
        self.set_disconnected()

    def set_connected(self, address: str) -> None:
        """Update UI for active connection."""
        self.status_chip.setText(f"Connected {address}")
        self.status_chip.setObjectName("connectStatusConnected")
        self.connect_btn.setEnabled(False)
        self.disconnect_btn.setEnabled(True)
        self.port_combo.setEnabled(False)
        self.refresh_btn.setEnabled(False)
        self.status_chip.style().unpolish(self.status_chip)
        self.status_chip.style().polish(self.status_chip)

    def set_disconnected(self) -> None:
        """Update UI for no active connection."""
        self.status_chip.setText("Disconnected")
        self.status_chip.setObjectName("connectStatusDisconnected")
        self.connect_btn.setEnabled(True)
        self.disconnect_btn.setEnabled(False)
        self.port_combo.setEnabled(True)
        self.refresh_btn.setEnabled(True)
        self.status_chip.style().unpolish(self.status_chip)
        self.status_chip.style().polish(self.status_chip)
