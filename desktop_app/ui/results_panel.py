"""
Post-test results display. Shown automatically after COOLDOWN state detected.
Displays full analysis and provides export buttons.
"""
from PyQt6.QtWidgets import (QWidget, QVBoxLayout, QLabel,
                              QPushButton, QHBoxLayout, QDialog,
                              QLineEdit, QFormLayout, QDialogButtonBox,
                              QGroupBox, QDoubleSpinBox)
from PyQt6.QtCore import pyqtSignal, Qt
import pyqtgraph as pg
import numpy as np
from core.config_shared import *


class ResultsPanel(QWidget):
    """Post-test results display and export."""

    export_csv_requested = pyqtSignal()
    export_eng_requested = pyqtSignal()

    def __init__(self):
        """Initialize results panel."""
        super().__init__()
        self.setObjectName("resultsPanel")
        layout = QVBoxLayout(self)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(12)

        # Title
        title = QLabel("Test Results")
        title.setObjectName("resultsTitle")
        layout.addWidget(title)

        # Results group
        results_group = QGroupBox("Motor Performance")
        results_layout = QFormLayout()

        self.motor_class_label = QLabel("—")
        self.motor_class_label.setObjectName("resultsValue")
        results_layout.addRow("Motor Class:", self.motor_class_label)

        self.impulse_label = QLabel("— Ns")
        self.impulse_label.setObjectName("resultsValue")
        results_layout.addRow("Total Impulse:", self.impulse_label)

        self.peak_thrust_label = QLabel("— N")
        self.peak_thrust_label.setObjectName("resultsValue")
        results_layout.addRow("Peak Thrust:", self.peak_thrust_label)

        self.avg_thrust_label = QLabel("— N")
        self.avg_thrust_label.setObjectName("resultsValue")
        results_layout.addRow("Average Thrust:", self.avg_thrust_label)

        self.burn_time_label = QLabel("— s")
        self.burn_time_label.setObjectName("resultsValue")
        results_layout.addRow("Burn Time:", self.burn_time_label)

        results_group.setLayout(results_layout)
        layout.addWidget(results_group)

        # Results plot
        self.results_plot = pg.PlotWidget()
        self.results_plot.setLabel('bottom', 'Time', units='s')
        self.results_plot.setLabel('left', 'Thrust', units='N')
        self.results_plot.setTitle('Final Thrust Curve')
        self.results_curve = self.results_plot.plot(pen=pg.mkPen(color='#56cfe1', width=2.5))
        self.results_plot.showGrid(True, True, alpha=0.3)
        self.results_plot.setBackground('#0f1720')
        self.results_plot.getPlotItem().getAxis('left').setPen(pg.mkPen('#93a7bd'))
        self.results_plot.getPlotItem().getAxis('bottom').setPen(pg.mkPen('#93a7bd'))
        self.results_plot.getPlotItem().getAxis('left').setTextPen(pg.mkPen('#dbe7f3'))
        self.results_plot.getPlotItem().getAxis('bottom').setTextPen(pg.mkPen('#dbe7f3'))
        layout.addWidget(self.results_plot)

        # Export buttons
        button_layout = QHBoxLayout()
        self.csv_btn = QPushButton("Export CSV")
        self.csv_btn.clicked.connect(self._on_export_csv)
        self.csv_btn.setObjectName("secondaryPanelButton")
        button_layout.addWidget(self.csv_btn)

        self.eng_btn = QPushButton("Export .ENG (OpenRocket)")
        self.eng_btn.clicked.connect(self._on_export_eng)
        self.eng_btn.setObjectName("primaryPanelButton")
        button_layout.addWidget(self.eng_btn)

        button_layout.addStretch()
        layout.addLayout(button_layout)

        layout.addStretch()
        self.setLayout(layout)

        self.current_analysis = None
        self.timestamps_s = None
        self.force_n = None

    def display_results(self, analysis: dict, timestamps_s: np.ndarray,
                       force_n: np.ndarray) -> None:
        """
        Display test results.

        Args:
            analysis: analysis results dict
            timestamps_s: time array
            force_n: force array
        """
        self.current_analysis = analysis
        self.timestamps_s = timestamps_s
        self.force_n = force_n

        # Update labels
        self.motor_class_label.setText(f"{analysis['motor_class']}")
        self.impulse_label.setText(f"{analysis['total_impulse_ns']:.1f} Ns")
        self.peak_thrust_label.setText(f"{analysis['peak_thrust_n']:.1f} N")
        self.avg_thrust_label.setText(f"{analysis['average_thrust_n']:.1f} N")
        self.burn_time_label.setText(f"{analysis['burn_time_s']:.3f} s")

        # Update plot
        self.results_curve.setData(timestamps_s, force_n)
        self.results_plot.autoRange()

    def _on_export_csv(self) -> None:
        """Handle CSV export."""
        # Dialog to get motor name
        dialog = self._get_motor_info_dialog()
        if dialog.exec() == QDialog.DialogCode.Accepted:
            motor_name = dialog.motor_name_edit.text()
            # Emit signal with metadata
            # This would trigger the main window to save the file
            self.export_csv_requested.emit()

    def _on_export_eng(self) -> None:
        """Handle .ENG export."""
        # Dialog to get motor info
        dialog = self._get_motor_eng_dialog()
        if dialog.exec() == QDialog.DialogCode.Accepted:
            motor_name = dialog.motor_name_edit.text()
            diameter_mm = dialog.diameter_spin.value()
            length_mm = dialog.length_spin.value()
            propellant_mass_g = dialog.propellant_spin.value()
            # Emit signal with metadata
            self.export_eng_requested.emit()

    def _get_motor_info_dialog(self) -> QDialog:
        """Create dialog for motor name input."""
        dialog = QDialog(self)
        dialog.setWindowTitle("Export CSV")
        layout = QFormLayout()

        dialog.motor_name_edit = QLineEdit()
        dialog.motor_name_edit.setText("Motor_Test")
        layout.addRow("Motor Name:", dialog.motor_name_edit)

        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok |
                                   QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        layout.addRow(buttons)

        dialog.setLayout(layout)
        return dialog

    def _get_motor_eng_dialog(self) -> QDialog:
        """Create dialog for .ENG export parameters."""
        dialog = QDialog(self)
        dialog.setWindowTitle("Export .ENG")
        layout = QFormLayout()

        dialog.motor_name_edit = QLineEdit()
        dialog.motor_name_edit.setText("Motor_Test")
        layout.addRow("Motor Name:", dialog.motor_name_edit)

        dialog.diameter_spin = QDoubleSpinBox()
        dialog.diameter_spin.setValue(54)
        layout.addRow("Diameter (mm):", dialog.diameter_spin)

        dialog.length_spin = QDoubleSpinBox()
        dialog.length_spin.setValue(70)
        layout.addRow("Length (mm):", dialog.length_spin)

        dialog.propellant_spin = QDoubleSpinBox()
        dialog.propellant_spin.setValue(500)
        layout.addRow("Propellant Mass (g):", dialog.propellant_spin)

        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok |
                                   QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        layout.addRow(buttons)

        dialog.setLayout(layout)
        return dialog
