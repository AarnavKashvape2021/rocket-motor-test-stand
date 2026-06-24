"""
WiFi TCP connection widget.
Shows IP address input, port spinbox, and Connect/Disconnect buttons.
Defaults to the ESP32-CAM AP address (192.168.4.1:8888).
"""
from PyQt6.QtWidgets import (
    QWidget, QHBoxLayout, QLineEdit, QSpinBox, QPushButton, QLabel
)
from PyQt6.QtCore import pyqtSignal
from core.config_shared import WIFI_DEFAULT_HOST, WIFI_TCP_PORT


class ConnectPanel(QWidget):
    """IP/port entry and connection control widget."""

    connect_requested    = pyqtSignal(str, int)  # (host, port)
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

        ip_label = QLabel("IP")
        ip_label.setObjectName("connectLabel")
        layout.addWidget(ip_label)

        self.host_input = QLineEdit(WIFI_DEFAULT_HOST)
        self.host_input.setMinimumWidth(130)
        self.host_input.setPlaceholderText("192.168.4.1")
        layout.addWidget(self.host_input)

        port_label = QLabel("Port")
        port_label.setObjectName("connectLabel")
        layout.addWidget(port_label)

        self.port_input = QSpinBox()
        self.port_input.setRange(1, 65535)
        self.port_input.setValue(WIFI_TCP_PORT)
        self.port_input.setMinimumWidth(70)
        layout.addWidget(self.port_input)

        self.connect_btn = QPushButton("Connect")
        self.connect_btn.clicked.connect(self._on_connect)
        layout.addWidget(self.connect_btn)

        self.disconnect_btn = QPushButton("Disconnect")
        self.disconnect_btn.clicked.connect(self._on_disconnect)
        self.disconnect_btn.setEnabled(False)
        self.disconnect_btn.setObjectName("disconnectButton")
        layout.addWidget(self.disconnect_btn)

        self._pending_address = ""

    def _on_connect(self) -> None:
        host = self.host_input.text().strip()
        port = self.port_input.value()
        if host:
            self._pending_address = f"{host}:{port}"
            self.connect_requested.emit(host, port)
            # Do not call set_connected here — wait for connection_changed signal
            # so the UI only shows Connected once TCP is actually established.

    def _on_disconnect(self) -> None:
        self.disconnect_requested.emit()
        self.set_disconnected()

    def set_connected(self, address: str) -> None:
        """Update UI for active connection."""
        self.status_chip.setText(f"Connected {address}")
        self.status_chip.setObjectName("connectStatusConnected")
        self.connect_btn.setEnabled(False)
        self.disconnect_btn.setEnabled(True)
        self.host_input.setEnabled(False)
        self.port_input.setEnabled(False)
        self.status_chip.style().unpolish(self.status_chip)
        self.status_chip.style().polish(self.status_chip)

    def set_disconnected(self) -> None:
        """Update UI for no active connection."""
        self.status_chip.setText("Disconnected")
        self.status_chip.setObjectName("connectStatusDisconnected")
        self.connect_btn.setEnabled(True)
        self.disconnect_btn.setEnabled(False)
        self.host_input.setEnabled(True)
        self.port_input.setEnabled(True)
        self.status_chip.style().unpolish(self.status_chip)
        self.status_chip.style().polish(self.status_chip)
