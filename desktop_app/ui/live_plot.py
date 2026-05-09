"""
Real-time thrust curve plot widget using pyqtgraph.
Displays last PLOT_WINDOW_S seconds of data. Refreshed at 30Hz by MainWindow timer.
"""
import numpy as np
import pyqtgraph as pg
from PyQt6.QtWidgets import QWidget, QVBoxLayout
from PyQt6.QtCore import Qt
from core.config_shared import *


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

        # Create layout
        layout = QVBoxLayout()
        self.setLayout(layout)

        # Create pyqtgraph plot
        self.plot_widget = pg.PlotWidget()
        self.plot_widget.setLabel('bottom', 'Time', units='s')
        self.plot_widget.setLabel('left', 'Thrust', units='N')
        self.plot_widget.setTitle('Live Thrust Curve')
        self.plot_widget.addLegend()
        layout.addWidget(self.plot_widget)

        # Plot line
        self.curve = self.plot_widget.plot(
            pen=pg.mkPen(color='blue', width=2),
            name='Thrust'
        )

        # Enable grid
        self.plot_widget.showGrid(True, True, alpha=0.3)

    def update_plot(self) -> None:
        """Update plot with latest data."""
        timestamps_s, force_n = self.buffer.get_latest(PLOT_WINDOW_S)

        if len(timestamps_s) == 0:
            return

        # Update curve
        self.curve.setData(timestamps_s, force_n)

        # Auto-scale
        self.plot_widget.autoRange()
