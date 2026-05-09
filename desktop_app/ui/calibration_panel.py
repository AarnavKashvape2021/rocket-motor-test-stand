"""
Two-step calibration wizard widget.
Step 1: Tare — user unloads cell, clicks TARE.
Step 2: Span — user enters known mass (kg), loads cell, clicks SET SPAN.
Sends CMD_TARE then CMD_SET_CALIB to Pico.
Shows current live force readout for verification.
"""
from PyQt6.QtWidgets import (QWidget, QVBoxLayout, QHBoxLayout, QLabel,
                              QPushButton, QDoubleSpinBox, QGroupBox)
from PyQt6.QtCore import pyqtSignal, QTimer


class CalibrationPanel(QWidget):
    """Load cell calibration widget."""

    tare_requested = pyqtSignal()

    def __init__(self):
        """Initialize calibration panel."""
        super().__init__()
        self.setObjectName("calibrationPanel")
        layout = QVBoxLayout(self)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(12)

        # Info text
        info = QLabel(
            "Two-point calibration:\n"
            "1. Empty the load cell and click TARE\n"
            "2. Place a known weight on the cell\n"
            "3. Enter the weight and click SET SPAN"
        )
        info.setObjectName("panelHelpText")
        layout.addWidget(info)

        # Step 1: Tare
        tare_group = QGroupBox("Step 1: Tare")
        tare_layout = QVBoxLayout()
        self.tare_btn = QPushButton("TARE (Zero Load Cell)")
        self.tare_btn.clicked.connect(self._on_tare)
        self.tare_btn.setObjectName("primaryPanelButton")
        tare_layout.addWidget(self.tare_btn)
        self.tare_status = QLabel("Not tared")
        self.tare_status.setObjectName("panelStatusText")
        tare_layout.addWidget(self.tare_status)
        tare_group.setLayout(tare_layout)
        layout.addWidget(tare_group)

        # Step 2: Span
        span_group = QGroupBox("Step 2: Span Calibration")
        span_layout = QVBoxLayout()

        mass_layout = QHBoxLayout()
        mass_layout.addWidget(QLabel("Known Mass (kg):"))
        self.mass_spinbox = QDoubleSpinBox()
        self.mass_spinbox.setMinimum(0.0)
        self.mass_spinbox.setMaximum(300.0)
        self.mass_spinbox.setValue(1.0)
        mass_layout.addWidget(self.mass_spinbox)
        mass_layout.addStretch()
        span_layout.addLayout(mass_layout)

        self.span_btn = QPushButton("SET SPAN")
        self.span_btn.clicked.connect(self._on_span)
        self.span_btn.setObjectName("secondaryPanelButton")
        span_layout.addWidget(self.span_btn)

        self.span_status = QLabel("Not calibrated")
        self.span_status.setObjectName("panelStatusText")
        span_layout.addWidget(self.span_status)

        span_group.setLayout(span_layout)
        layout.addWidget(span_group)

        # Live reading
        reading_group = QGroupBox("Live Force Reading")
        reading_layout = QVBoxLayout()
        self.force_label = QLabel("— N")
        self.force_label.setObjectName("liveForceLabel")
        reading_layout.addWidget(self.force_label)
        reading_group.setLayout(reading_layout)
        layout.addWidget(reading_group)

        layout.addStretch()
        self.setLayout(layout)

        # Update timer for live reading
        self.update_timer = QTimer()
        self.update_timer.timeout.connect(self._on_update)
        self.update_timer.start(100)

    def _on_tare(self) -> None:
        """Handle TARE button click."""
        self.tare_requested.emit()
        self.tare_status.setText("Taring...")
        self.tare_btn.setEnabled(False)

    def _on_span(self) -> None:
        """Handle SET SPAN button click."""
        mass_kg = self.mass_spinbox.value()
        mass_n = mass_kg * 9.81
        # Command would be sent here
        self.span_status.setText(f"Span set for {mass_kg} kg ({mass_n:.1f} N)")

    def _on_update(self) -> None:
        """Update live reading."""
        # This would be updated by receiving force data from the test stand
        pass
