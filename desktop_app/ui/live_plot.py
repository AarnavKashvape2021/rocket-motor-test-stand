"""
Real-time thrust curve plot widget using pyqtgraph.
Displays last PLOT_WINDOW_S seconds of data. Refreshed at 30Hz by MainWindow timer.
"""
import numpy as np
import pyqtgraph as pg
from PyQt6.QtWidgets import QFrame, QWidget, QVBoxLayout
from PyQt6.QtCore import Qt
from core.config_shared import *

pg.setConfigOptions(antialias=True)


class LivePlotWidget(QWidget):
    """Live thrust curve plotting widget."""

    def __init__(self, buffer, parent=None):
        """
        Initialize plot widget.

        Args:
            buffer: DataBuffer instance
            parent: parent widget
        """
        super().__init__(parent)
        self.buffer = buffer
        self.setObjectName("livePlotPanel")

        # Create layout
        layout = QVBoxLayout(self)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(10)

        title_row = QVBoxLayout()
        self.title_label = QWidget()

        # Create pyqtgraph plot
        self.plot_widget = pg.PlotWidget()
        self.plot_widget.setLabel('bottom', 'Time', units='s')
        self.plot_widget.setLabel('left', 'Thrust', units='N')
        self.plot_widget.setTitle('Live Thrust Curve')
        self.plot_widget.addLegend()
        layout.addWidget(self.plot_widget)

        # Plot line
        self.curve = self.plot_widget.plot(
            pen=pg.mkPen(color='#56cfe1', width=2.5),
            name='Thrust'
        )

        # Enable grid
        self.plot_widget.showGrid(True, True, alpha=0.3)
        self.plot_widget.setBackground('#0f1720')
        self.plot_widget.getPlotItem().setTitle("Live Thrust Curve", color="#f4f7fb", size="12pt")
        self.plot_widget.getPlotItem().getAxis('left').setPen(pg.mkPen('#93a7bd'))
        self.plot_widget.getPlotItem().getAxis('bottom').setPen(pg.mkPen('#93a7bd'))
        self.plot_widget.getPlotItem().getAxis('left').setTextPen(pg.mkPen('#dbe7f3'))
        self.plot_widget.getPlotItem().getAxis('bottom').setTextPen(pg.mkPen('#dbe7f3'))
        self.plot_widget.getPlotItem().setContentsMargins(10, 10, 10, 10)

    def update_plot(self) -> None:
        """Update plot with latest data."""
        timestamps_s, force_n = self.buffer.get_latest(PLOT_WINDOW_S)

        if len(timestamps_s) == 0:
            return

        # Update curve
        self.curve.setData(timestamps_s, force_n)

        # Auto-scale
        self.plot_widget.autoRange()
