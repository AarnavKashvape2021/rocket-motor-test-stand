"""
Bluetooth COM port discovery and connection widget.
Lives in the toolbar of MainWindow.
Auto-scans for ports on open. Shows dropdown + Connect/Disconnect button.
"""
from PyQt6.QtWidgets import QWidget, QHBoxLayout, QComboBox, QPushButton, QLabel
from PyQt6.QtCore import pyqtSignal, QTimer
from core.comms import list_bt_ports


class ConnectPanel(QWidget):
    """Port selection and connection control widget."""

    connect_requested    = pyqtSignal(str)   # port name
    disconnect_requested = pyqtSignal()

    def __init__(self):
        super().__init__()
        self.setObjectName("connectPanel")
        self.layout = QHBoxLayout(self)
        self.layout.setContentsMargins(0, 0, 0, 0)
        self.layout.setSpacing(8)

        self.status_chip = QLabel("Disconnected")
        self.status_chip.setObjectName("connectStatusDisconnected")
        self.layout.addWidget(self.status_chip)

        self.label = QLabel("Port")
        self.label.setObjectName("connectLabel")
        self.layout.addWidget(self.label)

        self.port_combo = QComboBox()
        self.port_combo.setMinimumWidth(160)
        self.layout.addWidget(self.port_combo)

        self.refresh_btn = QPushButton("Refresh")
        self.refresh_btn.clicked.connect(self._refresh_ports)
        self.layout.addWidget(self.refresh_btn)

        self.connect_btn = QPushButton("Connect")
        self.connect_btn.clicked.connect(self._on_connect)
        self.layout.addWidget(self.connect_btn)

        self.disconnect_btn = QPushButton("Disconnect")
        self.disconnect_btn.clicked.connect(self._on_disconnect)
        self.disconnect_btn.setEnabled(False)
        self.disconnect_btn.setObjectName("disconnectButton")
        self.layout.addWidget(self.disconnect_btn)

        # Port auto-refresh — stopped when connected to avoid unnecessary syscalls
        self.refresh_timer = QTimer()
        self.refresh_timer.timeout.connect(self._refresh_ports)
        self.refresh_timer.start(2000)

        self._refresh_ports()

    def _refresh_ports(self) -> None:
        """Refresh list of available COM ports."""
        ports = list_bt_ports()
        current = self.port_combo.currentText()
        self.port_combo.clear()
        self.port_combo.addItems(ports)
        if current and current in ports:
            self.port_combo.setCurrentText(current)
        elif ports:
            preferred = next((p for p in ports if "ORBIT" in p.upper()), ports[0])
            self.port_combo.setCurrentText(preferred)

    def _on_connect(self) -> None:
        port = self.port_combo.currentText()
        if port:
            self.connect_requested.emit(port)
            self.set_connected(port)

    def _on_disconnect(self) -> None:
        self.disconnect_requested.emit()
        self.set_disconnected()

    def set_connected(self, port: str) -> None:
        """Update UI for active connection and stop the port-scan timer."""
        self.refresh_timer.stop()
        self.status_chip.setText(f"Connected {port}")
        self.status_chip.setObjectName("connectStatusConnected")
        self.connect_btn.setEnabled(False)
        self.disconnect_btn.setEnabled(True)
        self.port_combo.setEnabled(False)
        self.refresh_btn.setEnabled(False)
        self.status_chip.style().unpolish(self.status_chip)
        self.status_chip.style().polish(self.status_chip)

    def set_disconnected(self) -> None:
        """Update UI for no active connection and restart the port-scan timer."""
        self.refresh_timer.start(2000)
        self.status_chip.setText("Disconnected")
        self.status_chip.setObjectName("connectStatusDisconnected")
        self.connect_btn.setEnabled(True)
        self.disconnect_btn.setEnabled(False)
        self.port_combo.setEnabled(True)
        self.refresh_btn.setEnabled(True)
        self.status_chip.style().unpolish(self.status_chip)
        self.status_chip.style().polish(self.status_chip)
