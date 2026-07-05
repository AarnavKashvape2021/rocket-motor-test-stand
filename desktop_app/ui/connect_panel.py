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
        self.port_combo.setMinimumWidth(110)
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
        """Repopulate the COM port dropdown."""
        current = self.port_combo.currentText()
        self.port_combo.clear()
        ports = [p.device for p in serial.tools.list_ports.comports()]
        self.port_combo.addItems(ports)
        # Restore previous selection if it's still present
        if current in ports:
            self.port_combo.setCurrentText(current)

    def _on_connect(self) -> None:
        port = self.port_combo.currentText().strip()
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
