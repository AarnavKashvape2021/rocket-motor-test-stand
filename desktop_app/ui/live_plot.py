"""
Real-time sensor plot widget using pyqtgraph.
Shows the last PLOT_WINDOW_S seconds on two stacked plots:
  - Thrust (N) from CH_LOADCELL
  - Chamber pressure (MPa) from CH_STRAIN
Plus live thermal readouts for MLX90614 and thermistor.
Refreshed at 30 Hz by the MainWindow timer.
"""
import math
import numpy as np
import pyqtgraph as pg
from PyQt6.QtWidgets import QWidget, QVBoxLayout, QHBoxLayout, QLabel, QFrame
from PyQt6.QtCore import Qt
from core.config_shared import PLOT_WINDOW_S

pg.setConfigOptions(antialias=True)

_PLOT_BG    = '#0f1720'
_AXIS_PEN   = pg.mkPen('#93a7bd')
_AXIS_TEXT  = pg.mkPen('#dbe7f3')
_TITLE_CLR  = '#f4f7fb'


def _style_plot(pw: pg.PlotWidget, title: str, y_label: str, y_units: str) -> None:
    pw.setBackground(_PLOT_BG)
    pw.showGrid(True, True, alpha=0.3)
    pw.getPlotItem().setTitle(title, color=_TITLE_CLR, size="11pt")
    pw.setLabel('bottom', 'Time', units='s')
    pw.setLabel('left', y_label, units=y_units)
    for axis in ('left', 'bottom'):
        pw.getPlotItem().getAxis(axis).setPen(_AXIS_PEN)
        pw.getPlotItem().getAxis(axis).setTextPen(_AXIS_TEXT)
    pw.getPlotItem().setContentsMargins(10, 10, 10, 10)


class LivePlotWidget(QWidget):
    """Live thrust + pressure + thermal display widget."""

    def __init__(self, buffer, parent=None):
        super().__init__(parent)
        self.buffer = buffer
        self.setObjectName("livePlotPanel")

        layout = QVBoxLayout(self)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(8)

        # ── Thrust plot ───────────────────────────────────────────────────────
        self.thrust_plot = pg.PlotWidget()
        _style_plot(self.thrust_plot, "Live Thrust Curve", "Thrust", "N")
        self.thrust_curve = self.thrust_plot.plot(
            pen=pg.mkPen(color='#56cfe1', width=2.5),
            name='Thrust (N)',
        )
        self.thrust_plot.addLegend()
        layout.addWidget(self.thrust_plot, stretch=3)

        # ── Pressure plot ─────────────────────────────────────────────────────
        self.pressure_plot = pg.PlotWidget()
        _style_plot(self.pressure_plot, "Chamber Pressure", "Pressure", "MPa")
        self.pressure_curve = self.pressure_plot.plot(
            pen=pg.mkPen(color='#f4a261', width=2.5),
            name='Pressure (MPa)',
        )
        self.pressure_plot.addLegend()
        layout.addWidget(self.pressure_plot, stretch=2)

        # ── Thermal readout row ───────────────────────────────────────────────
        thermal_frame = QFrame()
        thermal_frame.setObjectName("thermalRow")
        thermal_layout = QHBoxLayout(thermal_frame)
        thermal_layout.setContentsMargins(8, 6, 8, 6)
        thermal_layout.setSpacing(12)

        self.lbl_mlx_obj = QLabel("IR Object: --")
        self.lbl_mlx_obj.setObjectName("thermalChip")
        self.lbl_mlx_amb = QLabel("IR Ambient: --")
        self.lbl_mlx_amb.setObjectName("thermalChip")
        self.lbl_therm = QLabel("Thermistor: --")
        self.lbl_therm.setObjectName("thermalChip")

        thermal_layout.addWidget(self.lbl_mlx_obj)
        thermal_layout.addWidget(self.lbl_mlx_amb)
        thermal_layout.addWidget(self.lbl_therm)
        thermal_layout.addStretch()
        layout.addWidget(thermal_frame)

        self._last_thrust_count   = 0
        self._last_pressure_count = 0

    def update_plot(self) -> None:
        """Called at 30 Hz by MainWindow timer."""
        self._update_thrust()
        self._update_pressure()
        self._update_thermal()

    def _update_thrust(self) -> None:
        ts, fn = self.buffer.get_latest_thrust(PLOT_WINDOW_S)
        if len(ts) == 0:
            return
        self.thrust_curve.setData(ts, fn)
        self.thrust_plot.autoRange()

    def _update_pressure(self) -> None:
        ts, pa = self.buffer.get_latest_pressure(PLOT_WINDOW_S)
        if len(ts) == 0:
            return
        self.pressure_curve.setData(ts, pa / 1e6)   # Pa → MPa
        self.pressure_plot.autoRange()

    def _update_thermal(self) -> None:
        def fmt(v: float, unit: str = "°C") -> str:
            return f"{v:.1f} {unit}" if not math.isnan(v) else "--"

        self.lbl_mlx_obj.setText(f"IR Object: {fmt(self.buffer.thermal_mlx_obj)}")
        self.lbl_mlx_amb.setText(f"IR Ambient: {fmt(self.buffer.thermal_mlx_amb)}")
        self.lbl_therm.setText(f"Thermistor: {fmt(self.buffer.thermal_therm)}")
