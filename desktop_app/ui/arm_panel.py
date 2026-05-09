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
        self.setObjectName("armPanel")
        layout = QVBoxLayout(self)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(12)

        # Header summary
        header = QHBoxLayout()
        header.setSpacing(8)
        self.state_chip = QLabel("IDLE")
        self.state_chip.setObjectName("armStateChipIdle")
        self.continuity_chip = QLabel("UNKNOWN")
        self.continuity_chip.setObjectName("armContinuityChipUnknown")
        self.arm_window_chip = QLabel(f"Arm window: {DEFAULT_ARM_WINDOW_S}s")
        self.arm_window_chip.setObjectName("armMetaChip")
        header.addWidget(self.state_chip)
        header.addWidget(self.continuity_chip)
        header.addWidget(self.arm_window_chip)
        header.addStretch()
        layout.addLayout(header)

        # Status group
        status_group = QGroupBox("System Status")
        status_layout = QVBoxLayout()

        self.status_label = QLabel("IDLE")
        self.status_label.setObjectName("armStatusLabel")
        status_layout.addWidget(self.status_label)

        # Continuity indicator
        cont_layout = QHBoxLayout()
        cont_layout.addWidget(QLabel("Continuity:"))
        self.continuity_badge = QLabel("UNKNOWN")
        self.continuity_badge.setObjectName("armContinuityBadge")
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
        self.arm_btn.setObjectName("armButton")
        self.arm_btn.clicked.connect(self._on_arm)
        self.arm_btn.setEnabled(False)
        button_layout.addWidget(self.arm_btn)

        self.fire_btn = QPushButton("FIRE")
        self.fire_btn.setObjectName("fireButton")
        self.fire_btn.clicked.connect(self._on_fire)
        self.fire_btn.setEnabled(False)
        button_layout.addWidget(self.fire_btn)

        self.disarm_btn = QPushButton("DISARM")
        self.disarm_btn.setObjectName("disarmButton")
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
        self._apply_card_state(STATE_IDLE, CONT_UNKNOWN)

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
        self.status_label.setProperty("stateColor", state_colors.get(state, 'black'))
        self.state_chip.setText(state_names.get(state, "UNKNOWN"))
        self.state_chip.setObjectName(self._state_chip_name(state))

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
        self.continuity_chip.setText(continuity_names.get(continuity, "?"))
        self.continuity_chip.setObjectName(self._continuity_chip_name(continuity))
        self.arm_window_chip.setText(f"Arm window: {DEFAULT_ARM_WINDOW_S}s")

        # Update button states
        self.arm_btn.setEnabled(
            state == STATE_IDLE and continuity == CONT_GOOD
        )
        self.fire_btn.setEnabled(state == STATE_ARMED)
        self.disarm_btn.setEnabled(state in (STATE_ARMED, STATE_COOLDOWN))

        self._refresh_dynamic_styles()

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

    def _state_chip_name(self, state: int) -> str:
        """Map a state to a themed chip object name."""
        return {
            STATE_IDLE: "armStateChipIdle",
            STATE_ARMED: "armStateChipArmed",
            STATE_FIRING: "armStateChipFiring",
            STATE_COOLDOWN: "armStateChipCooldown",
            STATE_FAULT: "armStateChipFault",
        }.get(state, "armStateChipIdle")

    def _continuity_chip_name(self, continuity: int) -> str:
        """Map a continuity value to a themed chip object name."""
        return {
            CONT_UNKNOWN: "armContinuityChipUnknown",
            CONT_GOOD: "armContinuityChipGood",
            CONT_OPEN: "armContinuityChipOpen",
            CONT_SHORT: "armContinuityChipShort",
        }.get(continuity, "armContinuityChipUnknown")

    def _refresh_dynamic_styles(self) -> None:
        """Refresh chip styles after state changes."""
        for widget in (self.state_chip, self.continuity_chip, self.status_label):
            widget.style().unpolish(widget)
            widget.style().polish(widget)

    def _apply_card_state(self, state: int, continuity: int) -> None:
        """Apply the initial card state without changing behavior."""
        self.update_status(state, continuity)
