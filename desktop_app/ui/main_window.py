"""
Main application window. QMainWindow with tab widget.
Tabs: Live | Calibration | Results | Settings
Status bar shows: connection state | sample count | dropped packets | SPS.
"""
import struct
from PyQt6.QtWidgets import (
    QFrame,
    QHBoxLayout,
    QLabel,
    QMainWindow,
    QStatusBar,
    QTabWidget,
    QToolBar,
    QVBoxLayout,
    QWidget,
)
from PyQt6.QtCore import QTimer
from core.comms import CommsThread
from core.config_shared import (
    PKT_DATA,
    PKT_STATUS,
    CMD_TARE,
    CMD_ARM,
    CMD_FIRE,
    CMD_DISARM,
)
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
        self.setObjectName("mainWindow")

        # Initialize data buffer
        self.data_buffer = DataBuffer()
        self.calibration = {'offset': 0, 'scale': 1.0}

        # Comms thread (initially None, created on connection)
        self.comms_thread = None

        # Create central widget and layout
        central_widget = QWidget()
        central_widget.setObjectName("mainSurface")
        self.setCentralWidget(central_widget)
        layout = QVBoxLayout(central_widget)
        layout.setContentsMargins(16, 16, 16, 16)
        layout.setSpacing(12)

        # Create header surface
        header_card = QFrame()
        header_card.setObjectName("headerCard")
        header_layout = QHBoxLayout(header_card)
        header_layout.setContentsMargins(18, 14, 18, 14)
        header_layout.setSpacing(16)

        title_stack = QVBoxLayout()
        title_stack.setSpacing(2)
        title_label = QLabel("ORBIT Motor Test Stand")
        title_label.setObjectName("titleLabel")
        subtitle_label = QLabel("Live monitoring, safe ignition control, and post-test review")
        subtitle_label.setObjectName("subtitleLabel")
        title_stack.addWidget(title_label)
        title_stack.addWidget(subtitle_label)
        header_layout.addLayout(title_stack)
        header_layout.addStretch()

        chip_column = QVBoxLayout()
        chip_column.setSpacing(6)
        chip_row = QHBoxLayout()
        chip_row.setSpacing(8)
        self.connection_chip = QLabel("Disconnected")
        self.connection_chip.setObjectName("statusChipDisconnected")
        self.samples_chip = QLabel("Samples: 0")
        self.samples_chip.setObjectName("statusChipMuted")
        chip_row.addWidget(self.connection_chip)
        chip_row.addWidget(self.samples_chip)
        chip_column.addLayout(chip_row)

        self.arm_state_chip = QLabel("State: IDLE")
        self.arm_state_chip.setObjectName("statusChipMuted")
        chip_column.addWidget(self.arm_state_chip)
        header_layout.addLayout(chip_column)

        layout.addWidget(header_card)

        # Create tab widget
        self.tabs = QTabWidget()
        self.tabs.setDocumentMode(True)
        layout.addWidget(self.tabs)

        # Create tab panels
        self.live_plot = LivePlotWidget(self.data_buffer)
        self.arm_panel = ArmPanel()
        self.calibration_panel = CalibrationPanel()
        self.results_panel = ResultsPanel()

        self.tabs.addTab(self.live_plot, "Live Test")
        self.tabs.addTab(self.arm_panel, "Arm/Fire")
        self.tabs.addTab(self.calibration_panel, "Calibration")
        self.tabs.addTab(self.results_panel, "Results")

        # Create toolbar with connect panel
        self.connect_panel = ConnectPanel()
        self.connect_toolbar = QToolBar("Connection")
        self.connect_toolbar.setObjectName("connectionToolbar")
        self.connect_toolbar.setMovable(False)
        self.connect_toolbar.addWidget(self.connect_panel)
        self.addToolBar(self.connect_toolbar)

        # Create status bar
        self.statusbar = QStatusBar()
        self.setStatusBar(self.statusbar)
        self.status_label = QLabel("Disconnected")
        self.status_label.setObjectName("statusBarText")
        self.statusbar.addWidget(self.status_label)
        self.samples_label = QLabel("Samples: 0")
        self.samples_label.setObjectName("statusBarTextMuted")
        self.statusbar.addPermanentWidget(self.samples_label)

        self._apply_modern_theme()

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

    def _apply_modern_theme(self) -> None:
        """Apply a cohesive industrial-style theme to the application window."""
        self.setStyleSheet(
            """
            #mainWindow {
                background: #0c1118;
                color: #e5eef8;
                font-family: 'Segoe UI', sans-serif;
                font-size: 10.5pt;
            }
            QToolBar#connectionToolbar {
                background: #101720;
                border: none;
                padding: 6px 10px;
                spacing: 8px;
            }
            QFrame#headerCard {
                background: #111a24;
                border: 1px solid #243244;
                border-radius: 14px;
            }
            QLabel#titleLabel {
                color: #f4f7fb;
                font-size: 19px;
                font-weight: 700;
            }
            QLabel#subtitleLabel {
                color: #93a7bd;
                font-size: 10pt;
            }
            QLabel#statusChipMuted,
            QLabel#statusChipDisconnected,
            QLabel#statusChipConnected,
            QLabel#statusChipWarning,
            QLabel#statusChipArmed,
            QLabel#connectStatusDisconnected,
            QLabel#connectStatusConnected,
            QLabel#armStateChipIdle,
            QLabel#armStateChipArmed,
            QLabel#armStateChipFiring,
            QLabel#armStateChipCooldown,
            QLabel#armStateChipFault,
            QLabel#armContinuityChipUnknown,
            QLabel#armContinuityChipGood,
            QLabel#armContinuityChipOpen,
            QLabel#armContinuityChipShort,
            QLabel#armMetaChip,
            QLabel#armStatusLabel,
            QLabel#panelHelpText,
            QLabel#panelStatusText,
            QLabel#liveForceLabel,
            QLabel#resultsTitle,
            QLabel#resultsValue {
                padding: 7px 12px;
                border-radius: 999px;
                font-size: 9.5pt;
            QLabel#connectStatusDisconnected,
            QLabel#armContinuityChipUnknown {
                background: #242c36;
                color: #c7d4e3;
                border: 1px solid #324252;
            }
            QLabel#connectStatusConnected,
            QLabel#armStateChipIdle,
            QLabel#armContinuityChipGood {
                background: #13251f;
                color: #a7f3d0;
                border: 1px solid #1f5c45;
            }
            QLabel#armStateChipArmed,
            QLabel#armStateChipCooldown,
            QLabel#armMetaChip {
                background: #2a1f10;
                color: #ffd28a;
                border: 1px solid #7d4d11;
            }
            QLabel#armStateChipFiring,
            QLabel#armStateChipFault,
            QLabel#armContinuityChipShort {
                background: #2a1820;
                color: #ffb8c4;
                border: 1px solid #4b2230;
            }
            QLabel#armContinuityChipOpen {
                background: #2e220f;
                color: #ffd79a;
                border: 1px solid #6d4e1b;
            }
            QLabel#armStatusLabel {
                background: transparent;
                color: #f4f7fb;
                font-size: 14px;
                padding: 0;
            }
            QLabel#panelHelpText {
                background: transparent;
                color: #93a7bd;
                padding: 0;
                font-size: 10pt;
            }
            QLabel#panelStatusText {
                background: transparent;
                color: #dbe7f3;
                padding: 0;
            }
            QLabel#liveForceLabel,
            QLabel#resultsTitle {
                background: transparent;
                color: #f4f7fb;
                font-size: 16px;
                font-weight: 700;
                padding: 0;
            }
            QLabel#resultsValue {
                background: transparent;
                color: #dbe7f3;
                padding: 0;
            }
                font-weight: 600;
            }
            QLabel#statusChipMuted {
                background: #18212c;
                color: #c7d4e3;
                border: 1px solid #2a394a;
            }
            QLabel#statusChipDisconnected {
                background: #2a1820;
                color: #ffb8c4;
                border: 1px solid #4b2230;
            }
            QLabel#statusChipConnected {
                background: #13251f;
                color: #a7f3d0;
                border: 1px solid #1f5c45;
            }
            QLabel#statusChipWarning {
                background: #2e220f;
                color: #ffd79a;
                border: 1px solid #6d4e1b;
            }
            QLabel#statusChipArmed {
                background: #2b2010;
                color: #ffd28a;
                border: 1px solid #7d4d11;
            }
            QTabWidget::pane {
                border: 1px solid #243244;
                border-radius: 14px;
                top: -1px;
                background: #101720;
            }
            QTabBar::tab {
                background: #16202b;
                color: #9fb1c5;
                padding: 10px 16px;
                border-top-left-radius: 10px;
                border-top-right-radius: 10px;
                margin-right: 4px;
                min-width: 110px;
            }
            QTabBar::tab:selected {
                background: #101720;
                color: #f4f7fb;
                border: 1px solid #243244;
                border-bottom-color: #101720;
            }
            QTabBar::tab:hover:!selected {
                background: #1b2836;
                color: #dbe7f3;
            }
            QStatusBar {
                background: #101720;
                border-top: 1px solid #243244;
                color: #9fb1c5;
            }
            QLabel#statusBarText {
                color: #f4f7fb;
                font-weight: 600;
            }
            QLabel#statusBarTextMuted {
                color: #9fb1c5;
            }
            QPushButton {
                background: #243244;
                color: #f4f7fb;
                border: 1px solid #33475e;
                border-radius: 10px;
                padding: 8px 14px;
            }
            QPushButton:hover {
                background: #2d4056;
                border-color: #4d6782;
            }
            QPushButton:pressed {
                background: #1c2836;
            }
            QGroupBox {
                color: #dce6f2;
                border: 1px solid #243244;
                border-radius: 12px;
                margin-top: 14px;
                padding: 14px 12px 10px 12px;
                font-weight: 600;
            }
            QGroupBox::title {
                subcontrol-origin: margin;
                subcontrol-position: top left;
                padding: 0 6px;
                left: 10px;
            }
            QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox {
                background: #0d141c;
                color: #f4f7fb;
                border: 1px solid #33475e;
                border-radius: 8px;
                padding: 6px 10px;
                min-height: 20px;
            }
            QComboBox::drop-down {
                border: none;
                width: 22px;
            }
            QProgressBar {
                background: #18212c;
                border: 1px solid #243244;
                border-radius: 8px;
                text-align: center;
                color: #e5eef8;
            }
            QProgressBar::chunk {
                background: #39c0ba;
                border-radius: 8px;
            }
            QPushButton#armButton {
                background: #2a6f62;
                border-color: #3d8f80;
            }
            QPushButton#armButton:hover {
                background: #328574;
            }
            QPushButton#fireButton {
                background: #8d2632;
                border-color: #b33c4b;
            }
            QPushButton#fireButton:hover {
                background: #a93442;
            }
            QPushButton#disarmButton {
                background: #39485b;
                border-color: #55697f;
            }
            QPushButton#primaryPanelButton {
                background: #2a6f62;
                border-color: #3d8f80;
            }
            QPushButton#primaryPanelButton:hover {
                background: #328574;
            }
            QPushButton#secondaryPanelButton {
                background: #243244;
                border-color: #33475e;
            }
            """
        )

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
            self.status_label.setText("Connected")
            self.status_label.setObjectName("statusBarText")
            self.connection_chip.setText("Connected")
            self.connection_chip.setObjectName("statusChipConnected")
        else:
            self.status_label.setText("Disconnected")
            self.status_label.setObjectName("statusBarText")
            self.connection_chip.setText("Disconnected")
            self.connection_chip.setObjectName("statusChipDisconnected")

        self.connection_chip.style().unpolish(self.connection_chip)
        self.connection_chip.style().polish(self.connection_chip)
        self.status_label.style().unpolish(self.status_label)
        self.status_label.style().polish(self.status_label)

    def _on_packet_received(self, seq: int, pkt_type: int, payload: bytes) -> None:
        """Handle incoming packet from Pico."""
        if pkt_type == PKT_DATA:
            if len(payload) != 9:
                return

            timestamp_us, raw_adc, state = struct.unpack('<IiB', payload)
            self.data_buffer.append(timestamp_us, raw_adc, self.calibration)
            self.samples_label.setText(f"Samples: {self.data_buffer.count}")
            state_name = self._state_name(state)
            self.arm_state_chip.setText(f"State: {state_name}")
            self.arm_state_chip.setObjectName("statusChipMuted")
            self.status_label.setText(f"Connected | {state_name}")
            self.samples_chip.setText(f"Samples: {self.data_buffer.count}")
            return

        if pkt_type == PKT_STATUS:
            if len(payload) != 7:
                return

            state, continuity, battery_mv, arm_remaining_s, packet_loss_pct = struct.unpack('<BBHHB', payload)
            self.arm_panel.update_status(state, continuity)
            state_name = self._state_name(state)
            continuity_name = self._continuity_name(continuity)
            if state == 0x01:
                self.arm_state_chip.setObjectName("statusChipArmed")
            elif state == 0xFF:
                self.arm_state_chip.setObjectName("statusChipWarning")
            else:
                self.arm_state_chip.setObjectName("statusChipMuted")
            self.arm_state_chip.setText(f"State: {state_name} | {continuity_name}")
            self.arm_state_chip.style().unpolish(self.arm_state_chip)
            self.arm_state_chip.style().polish(self.arm_state_chip)
            self.status_label.setText(
                f"{state_name} | Arm {arm_remaining_s}s | {battery_mv}mV | Loss {packet_loss_pct}%"
            )
            return

    def _on_arm_requested(self, window_s: int) -> None:
        """Send ARM command to Pico."""
        if self.comms_thread:
            payload = struct.pack('<H', window_s)
            self.comms_thread.send_command(CMD_ARM, payload)

    def _on_fire_requested(self, pulse_ms: int) -> None:
        """Send FIRE command to Pico."""
        if self.comms_thread:
            payload = struct.pack('<H', pulse_ms)
            self.comms_thread.send_command(CMD_FIRE, payload)

    def _on_disarm_requested(self) -> None:
        """Send DISARM command to Pico."""
        if self.comms_thread:
            self.comms_thread.send_command(CMD_DISARM, b'')

    def _on_tare_requested(self) -> None:
        """Send TARE command to Pico."""
        if self.comms_thread:
            self.comms_thread.send_command(CMD_TARE, b'')

    def _on_update_timer(self) -> None:
        """Update GUI at regular interval."""
        # Update plot
        self.live_plot.update_plot()

    def _state_name(self, state: int) -> str:
        """Return a human-friendly name for a state byte."""
        state_names = {
            0x00: "IDLE",
            0x01: "ARMED",
            0x02: "FIRING",
            0x03: "COOLDOWN",
            0xFF: "FAULT",
        }
        return state_names.get(state, f"STATE {state}")

    def _continuity_name(self, continuity: int) -> str:
        """Return a human-friendly continuity label."""
        continuity_names = {
            0x00: "UNKNOWN",
            0x01: "CONTINUITY GOOD",
            0x02: "OPEN",
            0x03: "SHORT",
        }
        return continuity_names.get(continuity, "CONTINUITY")

    def closeEvent(self, event) -> None:
        """Clean up on window close."""
        if self.comms_thread:
            self.comms_thread.stop()
        self.update_timer.stop()
        event.accept()
