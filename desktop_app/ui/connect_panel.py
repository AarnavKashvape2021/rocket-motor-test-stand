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
        """Initialize connect panel."""
        super().__init__()
        self.layout = QHBoxLayout()

        # Label
        self.label = QLabel("BT Port:")
        self.layout.addWidget(self.label)

        # Port dropdown
        self.port_combo = QComboBox()
        self.layout.addWidget(self.port_combo)

        # Refresh button
        self.refresh_btn = QPushButton("Refresh")
        self.refresh_btn.clicked.connect(self._refresh_ports)
        self.layout.addWidget(self.refresh_btn)

        # Connect button
        self.connect_btn = QPushButton("Connect")
        self.connect_btn.clicked.connect(self._on_connect)
        self.layout.addWidget(self.connect_btn)

        # Disconnect button
        self.disconnect_btn = QPushButton("Disconnect")
        self.disconnect_btn.clicked.connect(self._on_disconnect)
        self.disconnect_btn.setEnabled(False)
        self.layout.addWidget(self.disconnect_btn)

        self.setLayout(self.layout)

        # Auto-refresh timer
        self.refresh_timer = QTimer()
        self.refresh_timer.timeout.connect(self._refresh_ports)
        self.refresh_timer.start(2000)  # Refresh every 2 seconds

        self._refresh_ports()

    def _refresh_ports(self) -> None:
        """Refresh list of available ports."""
        ports = list_bt_ports()
        self.port_combo.clear()
        self.port_combo.addItems(ports)

    def _on_connect(self) -> None:
        """Handle connect button click."""
        port = self.port_combo.currentText()
        if port:
            self.connect_requested.emit(port)
            self.connect_btn.setEnabled(False)
            self.disconnect_btn.setEnabled(True)

    def _on_disconnect(self) -> None:
        """Handle disconnect button click."""
        self.disconnect_requested.emit()
        self.connect_btn.setEnabled(True)
        self.disconnect_btn.setEnabled(False)
