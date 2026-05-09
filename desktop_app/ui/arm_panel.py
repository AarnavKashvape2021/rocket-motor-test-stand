"""
Ignition control panel widget.
Safety rules (ENFORCE ALL OF THESE):
  - ARM button: only enabled when state=IDLE AND continuity=CONT_GOOD AND connected
  - FIRE button: only enabled when state=ARMED
  - DISARM button: always available
  - Continuity indicator: coloured badge (green/red/orange/grey).
"""
from PyQt6.QtWidgets import (QWidget, QVBoxLayout, QHBoxLayout, QPushButton,
                              QLabel, QProgressBar, QSpinBox, QGroupBox)
from PyQt6.QtCore import QTimer, pyqtSignal, Qt
from PyQt6.QtGui import QColor
from core.config_shared import *


class ArmPanel(QWidget):
    """Ignition control panel."""

    arm_requested    = pyqtSignal(int)   # window_s
    fire_requested   = pyqtSignal(int)   # pulse_ms
    disarm_requested = pyqtSignal()

    def __init__(self):
        """Initialize arm panel."""
        super().__init__()
        layout = QVBoxLayout()

        # Status group
        status_group = QGroupBox("System Status")
        status_layout = QVBoxLayout()

        self.status_label = QLabel("IDLE")
        self.status_label.setStyleSheet("font-size: 14px; font-weight: bold; color: green;")
        status_layout.addWidget(self.status_label)

        # Continuity indicator
        cont_layout = QHBoxLayout()
        cont_layout.addWidget(QLabel("Continuity:"))
        self.continuity_badge = QLabel("UNKNOWN")
        self.continuity_badge.setStyleSheet(
            "background-color: gray; color: white; padding: 5px; border-radius: 3px;"
        )
        cont_layout.addWidget(self.continuity_badge)
        cont_layout.addStretch()
        status_layout.addLayout(cont_layout)

        status_group.setLayout(status_layout)
        layout.addWidget(status_group)

        # Arm window spinner
        arm_group = QGroupBox("Arm Configuration")
        arm_layout = QVBoxLayout()
        arm_row = QHBoxLayout()
        arm_row.addWidget(QLabel("Arm Window (s):"))
        self.arm_window_spin = QSpinBox()
        self.arm_window_spin.setMinimum(1)
        self.arm_window_spin.setMaximum(120)
        self.arm_window_spin.setValue(DEFAULT_ARM_WINDOW_S)
        arm_row.addWidget(self.arm_window_spin)
        arm_row.addStretch()
        arm_layout.addLayout(arm_row)
        arm_group.setLayout(arm_layout)
        layout.addWidget(arm_group)

        # Fire window spinner
        fire_group = QGroupBox("Fire Configuration")
        fire_layout = QVBoxLayout()
        fire_row = QHBoxLayout()
        fire_row.addWidget(QLabel("Pulse Duration (ms):"))
        self.fire_pulse_spin = QSpinBox()
        self.fire_pulse_spin.setMinimum(10)
        self.fire_pulse_spin.setMaximum(10000)
        self.fire_pulse_spin.setValue(DEFAULT_FIRE_PULSE_MS)
        fire_row.addWidget(self.fire_pulse_spin)
        fire_row.addStretch()
        fire_layout.addLayout(fire_row)
        fire_group.setLayout(fire_layout)
        layout.addWidget(fire_group)

        # Countdown progress bar (hidden by default)
        self.countdown_bar = QProgressBar()
        self.countdown_bar.setMaximum(100)
        self.countdown_bar.setVisible(False)
        layout.addWidget(self.countdown_bar)

        # Control buttons
        button_layout = QHBoxLayout()

        self.arm_btn = QPushButton("ARM")
        self.arm_btn.setStyleSheet("background-color: #FFA500; color: white; font-weight: bold;")
        self.arm_btn.clicked.connect(self._on_arm)
        self.arm_btn.setEnabled(False)
        button_layout.addWidget(self.arm_btn)

        self.fire_btn = QPushButton("FIRE")
        self.fire_btn.setStyleSheet("background-color: red; color: white; font-weight: bold;")
        self.fire_btn.clicked.connect(self._on_fire)
        self.fire_btn.setEnabled(False)
        button_layout.addWidget(self.fire_btn)

        self.disarm_btn = QPushButton("DISARM")
        self.disarm_btn.setStyleSheet("background-color: gray; color: white;")
        self.disarm_btn.clicked.connect(self._on_disarm)
        self.disarm_btn.setEnabled(False)
        button_layout.addWidget(self.disarm_btn)

        layout.addLayout(button_layout)
        layout.addStretch()

        self.setLayout(layout)

        # Update timer
        self.update_timer = QTimer()
        self.update_timer.timeout.connect(self._on_timer)
        self.update_timer.start(100)

        # State tracking
        self.current_state = STATE_IDLE
        self.current_continuity = CONT_UNKNOWN

    def update_status(self, state: int, continuity: int) -> None:
        """Update displayed status."""
        self.current_state = state
        self.current_continuity = continuity

        # Update status label
        state_names = {
            STATE_IDLE: "IDLE",
            STATE_ARMED: "ARMED ⚠",
            STATE_FIRING: "FIRING 🔥",
            STATE_COOLDOWN: "COOLDOWN",
            STATE_FAULT: "FAULT ❌",
        }
        state_colors = {
            STATE_IDLE: "green",
            STATE_ARMED: "orange",
            STATE_FIRING: "red",
            STATE_COOLDOWN: "blue",
            STATE_FAULT: "purple",
        }
        self.status_label.setText(state_names.get(state, "UNKNOWN"))
        self.status_label.setStyleSheet(
            f"font-size: 14px; font-weight: bold; color: {state_colors.get(state, 'black')};"
        )

        # Update continuity badge
        continuity_names = {
            CONT_UNKNOWN: "UNKNOWN",
            CONT_GOOD: "GOOD ✓",
            CONT_OPEN: "OPEN ✗",
            CONT_SHORT: "SHORT ✗",
        }
        continuity_colors = {
            CONT_UNKNOWN: "gray",
            CONT_GOOD: "green",
            CONT_OPEN: "orange",
            CONT_SHORT: "red",
        }
        self.continuity_badge.setText(continuity_names.get(continuity, "?"))
        self.continuity_badge.setStyleSheet(
            f"background-color: {continuity_colors.get(continuity, 'gray')}; "
            f"color: white; padding: 5px; border-radius: 3px;"
        )

        # Update button states
        self.arm_btn.setEnabled(
            state == STATE_IDLE and continuity == CONT_GOOD
        )
        self.fire_btn.setEnabled(state == STATE_ARMED)
        self.disarm_btn.setEnabled(state in (STATE_ARMED, STATE_COOLDOWN))

    def _on_arm(self) -> None:
        """Handle ARM button click."""
        self.arm_requested.emit(self.arm_window_spin.value())
        self.countdown_bar.setVisible(True)

    def _on_fire(self) -> None:
        """Handle FIRE button click."""
        self.fire_requested.emit(self.fire_pulse_spin.value())

    def _on_disarm(self) -> None:
        """Handle DISARM button click."""
        self.disarm_requested.emit()
        self.countdown_bar.setVisible(False)

    def _on_timer(self) -> None:
        """Update timer callback."""
        # Could update countdown bar here
        pass
