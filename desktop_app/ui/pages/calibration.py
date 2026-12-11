# Calibration: the stand's current scale, a live reading, and the known-mass wizard that
# fits a new scale and saves it to the stand (SET_CALIB, IDLE only).
from __future__ import annotations

from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import (QDoubleSpinBox, QHBoxLayout, QPushButton, QTableWidget,
                             QTableWidgetItem, QVBoxLayout, QWidget)

from core.calibration_fit import G, Fit, fit_calibration
from core.protocol_v3 import defs
from core.stand_view import StandView
from ..widgets import BigValue, Card, Chip, RowList, label
from core.stand_view import Row

THEORETICAL = 2.1406e-5      # N/count from the cell's datasheet sensitivity (config.h)


class CalibrationPage(QWidget):
    command = pyqtSignal(str, object)

    def __init__(self) -> None:
        super().__init__()
        self.points: list[tuple[float, int]] = []
        self.fit: Fit | None = None
        self._view: StandView | None = None
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(20)

        top = QHBoxLayout()
        top.setSpacing(20)
        cur = Card("Current calibration", chip=True)
        self.scale = BigValue(26)
        self.cur_rows = RowList()
        cur.body.addWidget(self.scale)
        cur.body.addWidget(self.cur_rows)
        btns = QHBoxLayout()
        tare = QPushButton("Tare now")
        tare.clicked.connect(lambda: self.command.emit("tare", {}))
        theo = QPushButton("Use the theoretical scale")
        theo.clicked.connect(self._use_theoretical)
        btns.addWidget(tare)
        btns.addWidget(theo)
        btns.addStretch(1)
        cur.body.addLayout(btns)
        self.cur = cur
        top.addWidget(cur, 3)
        live = Card("Reading now", chip=True)
        self.grams = BigValue(36)
        self.live_detail = label("", "soft")
        live.body.addWidget(self.grams)
        live.body.addWidget(self.live_detail)
        live.body.addWidget(label('Mean of the last second. Wait for "Steady" before recording a point.',
                                  "caption", wrap=True))
        live.body.addStretch(1)
        self.live = live
        top.addWidget(live, 2)
        root.addLayout(top)

        wiz = Card("Calibrate with known masses")
        wiz.body.addWidget(label("1. Unload the cell and record the zero.  2. Put a weighed mass on the "
                                 "cell, wait for Steady, type its weight and record it.  3. Repeat, "
                                 "loading and unloading.  4. Check the fit and save it to the stand.",
                                 "soft", wrap=True))
        row = QHBoxLayout()
        row.addWidget(label("Weighed mass (g)", "soft"))
        self.mass = QDoubleSpinBox()
        self.mass.setRange(0.0, 300000.0)
        self.mass.setDecimals(1)
        row.addWidget(self.mass)
        rec = QPushButton("Record point")
        rec.setObjectName("primary")
        rec.clicked.connect(self._record)
        clear = QPushButton("Clear points")
        clear.clicked.connect(self._clear)
        row.addWidget(rec)
        row.addWidget(clear)
        row.addStretch(1)
        wiz.body.addLayout(row)
        body = QHBoxLayout()
        self.table = QTableWidget(0, 4)
        self.table.setHorizontalHeaderLabels(["Mass on the cell", "Reading (counts)", "Fit says", "Error"])
        self.table.verticalHeader().setVisible(False)
        self.table.horizontalHeader().setStretchLastSection(True)
        self.table.setMinimumHeight(220)
        body.addWidget(self.table, 2)
        fit_card = Card("Fit", chip=True)
        self.fit_big = BigValue(22)
        self.fit_rows = RowList()
        self.save = QPushButton("Save to the stand")
        self.save.setObjectName("primary")
        self.save.setEnabled(False)
        self.save.clicked.connect(self._save)
        fit_card.body.addWidget(self.fit_big)
        fit_card.body.addWidget(self.fit_rows)
        fit_card.body.addWidget(self.save)
        fit_card.body.addWidget(label("Writes the scale and zero to the stand's memory. Only while the "
                                      "stand is idle.", "caption", wrap=True))
        self.fit_card = fit_card
        body.addWidget(fit_card, 1)
        wiz.body.addLayout(body)
        root.addWidget(wiz)
        root.addStretch(1)
        self._show_fit()

    def _steady(self, v: StandView) -> bool:
        # Steady = the last 3 one-second means agree within 2 g at the current scale.
        if len(v.trend) < 3 or not v.status:
            return False
        means = [t[1] for t in list(v.trend)[-3:]]
        return max(means) - min(means) < 2e-3 * G

    def refresh(self, v: StandView) -> None:
        self._view = v
        s = v.status
        if not s:
            return
        scale = s["cal_scale"]
        diff = (scale / THEORETICAL - 1) * 100
        self.scale.set(f"{scale:.5g}", "N per count")
        self.cur.chip.set("Theoretical" if abs(diff) < 0.01 else "Calibrated", "info" if abs(diff) < 0.01 else "ok")
        self.cur_rows.set_rows([Row("Versus theoretical", f"{diff:+.2f}%"),
                                Row("Tare (zero)", f"{s['tare_offset']:,} counts"),
                                Row("Sensitivity", f"{G * 1e-3 / scale:.2f} counts/g")])
        mean, _, _, n = v.force()
        if n:
            self.grams.set(f"{mean / G * 1000:,.0f}", "g")
            self.live_detail.setText(f"{mean:.2f} N · {s['lc_mean'] - s['tare_offset']:,} counts above zero")
            steady = self._steady(v)
            self.live.chip.set("Steady" if steady else "Settling", "ok" if steady else "warn")
        else:
            self.grams.set("—", "g")
            self.live.chip.set("No readings", "off")
        self.save.setEnabled(self.fit is not None and v.state == defs.State.IDLE and v.controller)

    def _record(self) -> None:
        v = self._view
        if not v or not v.status or not v.status["lc_n"]:
            return
        self.points.append((self.mass.value(), int(v.status["lc_mean"])))
        self._refit()

    def _clear(self) -> None:
        self.points.clear()
        self._refit()

    def _refit(self) -> None:
        try:
            self.fit = fit_calibration(self.points)
        except ValueError as exc:
            self.fit = None
            self.fit_card.chip.set(str(exc) if len(self.points) >= 2 else "Needs two points", "off")
        self.table.setRowCount(len(self.points))
        for i, (g, c) in enumerate(self.points):
            err = self.fit.residuals_g[i] if self.fit else None
            for col, text in enumerate((f"{g:,.1f} g", f"{c:,}",
                                        f"{g + err:,.1f} g" if err is not None else "—",
                                        f"{err:+.1f} g" if err is not None else "—")):
                self.table.setItem(i, col, QTableWidgetItem(text))
        self._show_fit()
        if self._view:
            self.refresh(self._view)

    def _show_fit(self) -> None:
        f = self.fit
        if f is None:
            self.fit_big.set("—", "counts per gram")
            self.fit_rows.set_rows([])
            if not self.points:
                self.fit_card.chip.set("No points yet", "off")
            return
        good = f.worst_g < 10
        self.fit_card.chip.set("Good fit" if good else "Check the points", "ok" if good else "warn")
        self.fit_big.set(f"{f.counts_per_gram:.2f}", "counts per gram")
        self.fit_rows.set_rows([Row("Scale", f"{f.scale_n_per_count:.5g} N/count"),
                                Row("Zero", f"{f.offset_counts:,} counts"),
                                Row("Error, rms", f"{f.rms_g:.1f} g"),
                                Row("Error, worst", f"{f.worst_g:.1f} g", "" if good else "warn")])

    def _save(self) -> None:
        if self.fit:
            self.command.emit("set_calib", {"offset": self.fit.offset_counts,
                                            "scale": self.fit.scale_n_per_count})

    def _use_theoretical(self) -> None:
        if self._view and self._view.status:
            self.command.emit("set_calib", {"offset": self._view.status["tare_offset"],
                                            "scale": THEORETICAL})
