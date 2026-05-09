"""
Main application window. QMainWindow with tab widget.
Tabs: Live | Calibration | Results | Settings
Status bar shows: connection state | sample count | dropped packets | SPS.
"""
from PyQt6.QtWidgets import QMainWindow, QTabWidget, QStatusBar, QLabel, QVBoxLayout, QWidget
from PyQt6.QtCore import QTimer, Qt
from core.comms import CommsThread, list_bt_ports
from core.data_buffer import DataBuffer
from ui.connect_panel import ConnectPanel
from ui.live_plot import LivePlotWidget
from ui.arm_panel import ArmPanel
from ui.calibration_panel import CalibrationPanel
from ui.results_panel import ResultsPanel


class MainWindow(QMainWindow):
    """Main application window."""

    def __init__(self):
        """Initialize main window and all components."""
        super().__init__()
        self.setWindowTitle("ORBIT Motor Test Stand")
        self.setGeometry(100, 100, 1200, 800)

        # Initialize data buffer
        self.data_buffer = DataBuffer()
        self.calibration = {'offset': 0, 'scale': 1.0}

        # Comms thread (initially None, created on connection)
        self.comms_thread = None

        # Create central widget and layout
        central_widget = QWidget()
        self.setCentralWidget(central_widget)
        layout = QVBoxLayout(central_widget)

        # Create tab widget
        self.tabs = QTabWidget()
        layout.addWidget(self.tabs)

        # Create tab panels
        self.live_plot = LivePlotWidget(self.data_buffer)
        self.arm_panel = ArmPanel()
        self.calibration_panel = CalibrationPanel()
        self.results_panel = ResultsPanel()

        self.tabs.addTab(self.live_plot, "Live Test")
        self.tabs.addTab(self.calibration_panel, "Calibration")
        self.tabs.addTab(self.results_panel, "Results")

        # Create toolbar with connect panel
        self.connect_panel = ConnectPanel()
        self.addToolBar(self.connect_panel)

        # Create status bar
        self.statusbar = QStatusBar()
        self.setStatusBar(self.statusbar)
        self.status_label = QLabel("Disconnected")
        self.statusbar.addWidget(self.status_label)

        # Connect signals
        self.connect_panel.connect_requested.connect(self._on_connect_requested)
        self.connect_panel.disconnect_requested.connect(self._on_disconnect_requested)
        self.arm_panel.arm_requested.connect(self._on_arm_requested)
        self.arm_panel.fire_requested.connect(self._on_fire_requested)
        self.arm_panel.disarm_requested.connect(self._on_disarm_requested)
        self.calibration_panel.tare_requested.connect(self._on_tare_requested)

        # Update timer for GUI refresh
        self.update_timer = QTimer()
        self.update_timer.timeout.connect(self._on_update_timer)
        self.update_timer.start(33)  # ~30 Hz

    def _on_connect_requested(self, port: str) -> None:
        """Handle connect request."""
        if self.comms_thread and self.comms_thread.isRunning():
            self.comms_thread.stop()

        self.comms_thread = CommsThread(port)
        self.comms_thread.connection_changed.connect(self._on_connection_changed)
        self.comms_thread.packet_received.connect(self._on_packet_received)
        self.comms_thread.start()

    def _on_disconnect_requested(self) -> None:
        """Handle disconnect request."""
        if self.comms_thread:
            self.comms_thread.stop()
            self.comms_thread = None

    def _on_connection_changed(self, connected: bool) -> None:
        """Update UI when connection state changes."""
        if connected:
            self.status_label.setText("Connected ✓")
            self.status_label.setStyleSheet("color: green;")
        else:
            self.status_label.setText("Disconnected ✗")
            self.status_label.setStyleSheet("color: red;")

    def _on_packet_received(self, seq: int, pkt_type: int, payload: bytes) -> None:
        """Handle incoming packet from Pico."""
        # Process based on packet type
        # This will be implemented in the actual comms handling
        pass

    def _on_arm_requested(self, window_s: int) -> None:
        """Send ARM command to Pico."""
        if self.comms_thread:
            import struct
            payload = struct.pack('<H', window_s)
            self.comms_thread.send_command(0x11, payload)  # CMD_ARM

    def _on_fire_requested(self, pulse_ms: int) -> None:
        """Send FIRE command to Pico."""
        if self.comms_thread:
            import struct
            payload = struct.pack('<H', pulse_ms)
            self.comms_thread.send_command(0x12, payload)  # CMD_FIRE

    def _on_disarm_requested(self) -> None:
        """Send DISARM command to Pico."""
        if self.comms_thread:
            self.comms_thread.send_command(0x13, b'')  # CMD_DISARM

    def _on_tare_requested(self) -> None:
        """Send TARE command to Pico."""
        if self.comms_thread:
            self.comms_thread.send_command(0x10, b'')  # CMD_TARE

    def _on_update_timer(self) -> None:
        """Update GUI at regular interval."""
        # Update plot
        self.live_plot.update_plot()

    def closeEvent(self, event) -> None:
        """Clean up on window close."""
        if self.comms_thread:
            self.comms_thread.stop()
        self.update_timer.stop()
        event.accept()
