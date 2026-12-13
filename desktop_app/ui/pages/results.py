# Results: the capture transfer, motor numbers, thrust curve, radio-quiet check, export,
# and the files on the stand with per-file download.
from __future__ import annotations

import numpy as np
import pyqtgraph as pg
from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import (QDialog, QDialogButtonBox, QDoubleSpinBox, QFileDialog, QFormLayout,
                             QGridLayout, QHBoxLayout, QLineEdit, QMessageBox, QProgressBar,
                             QPushButton, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget)

from core import exporter
from core.captures import Capture
from core.protocol_v3 import defs
from core.protocol_v3.fields import file_name
from core.stand_view import TONE
from .. import theme
from ..widgets import BigValue, Card, label

WHAT = {defs.FileKind.BURST_BIN: "Full-rate capture", defs.FileKind.BURST_JSON: "Capture details",
        defs.FileKind.SESSION_CSV: "Session log, 100 SPS"}


def rise_time_s(t: np.ndarray, f: np.ndarray, start: int, peak_t: float) -> float | None:
    # 10% to 90% of peak on the way up.
    seg = (t >= t[start]) & (t <= peak_t)
    if not seg.any():
        return None
    tt, ff = t[seg], f[seg]
    peak = float(np.max(f))
    try:
        t10 = tt[np.argmax(ff >= 0.1 * peak)]
        t90 = tt[np.argmax(ff >= 0.9 * peak)]
    except ValueError:
        return None
    return float(t90 - t10) if t90 >= t10 else None


class ResultsPage(QWidget):
    command = pyqtSignal(str, object)
    fetch = pyqtSignal(int, int, object, object)   # kind, number, size, crc32 (object: a CRC-32 overflows int)
    download_latest = pyqtSignal()
    open_folder = pyqtSignal(object)             # Path or None

    def __init__(self) -> None:
        super().__init__()
        self.capture: Capture | None = None
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(20)

        actions = QHBoxLayout()
        dl = QPushButton("⤓  Download firing data")
        dl.setObjectName("primary")
        dl.setToolTip("The latest fire only: shown below as soon as it is in. Older files are in "
                      "Files on the stand.")
        dl.clicked.connect(self.download_latest.emit)
        self.download_btn = dl
        self.open_btn = QPushButton("Open test folder")
        self.open_btn.clicked.connect(lambda: self.open_folder.emit(self.capture.folder if self.capture else None))
        load = QPushButton("Open a saved test…")
        load.clicked.connect(self._load)
        for b in (dl, self.open_btn, load):
            actions.addWidget(b)
        actions.addStretch(1)
        root.addLayout(actions)

        self.transfer = Card()
        top = QHBoxLayout()
        self.t_icon = label("", "")
        self.t_icon.setFixedSize(44, 44)
        top.addWidget(self.t_icon)
        col = QVBoxLayout()
        self.t_title = label("No capture yet", "cardTitle")
        self.t_detail = label("After a burn the stand sends its capture here automatically.", "soft", wrap=True)
        self.t_bar = QProgressBar()
        self.t_bar.setTextVisible(False)
        for w in (self.t_title, self.t_detail, self.t_bar):
            col.addWidget(w)
        top.addLayout(col, 1)
        self.t_saved = label("", "caption", wrap=True)
        top.addWidget(self.t_saved, 0)
        self.transfer.body.addLayout(top)
        root.addWidget(self.transfer)

        metrics = QGridLayout()
        metrics.setSpacing(16)
        self.metric: dict[str, BigValue] = {}
        for i, (key, name) in enumerate((("class", "Motor class"), ("impulse", "Total impulse"),
                                         ("peak", "Peak thrust"), ("avg", "Average thrust"),
                                         ("burn", "Burn time"), ("rise", "Rise time (10-90%)"))):
            c = Card()
            if key == "class":
                c.setStyleSheet(f"#card {{ background:{theme.BLUE}; border:none; }}")
            c.body.addWidget(label(name, "muted" if key != "class" else ""))
            bv = BigValue(20)
            c.body.addWidget(bv)
            self.metric[key] = bv
            metrics.addWidget(c, 0, i)
        root.addLayout(metrics)

        mid = QHBoxLayout()
        mid.setSpacing(20)
        curve = Card("Thrust curve")
        self.plot = pg.PlotWidget()
        self.plot.setBackground(theme.CARD)
        self.plot.showGrid(x=True, y=True, alpha=0.15)
        self.plot.setLabel("bottom", "Time since gates on", units="s")
        self.plot.setLabel("left", "Thrust", units="N")
        self.plot.setMinimumHeight(320)
        self.plot.getAxis("left").enableAutoSIPrefix(False)
        self.plot.getAxis("bottom").enableAutoSIPrefix(False)
        curve.body.addWidget(self.plot)
        self.curve_note = label("", "caption", wrap=True)
        curve.body.addWidget(self.curve_note)
        mid.addWidget(curve, 2)
        side = QVBoxLayout()
        side.setSpacing(20)
        quiet = Card("Radio quiet check")
        quiet.body.addWidget(label("Load-cell noise with the radio on and while it was silent, "
                                   "from this capture.", "caption", wrap=True))
        self.noise_before = label("—", "")
        self.noise_quiet = label("—", "")
        for name, lab in (("Before T−0, radio on", self.noise_before),
                          ("After T−0, radio silent", self.noise_quiet)):
            row = QHBoxLayout()
            row.addWidget(label(name, "soft"))
            row.addStretch(1)
            lab.setStyleSheet(theme.mono_css(10))
            row.addWidget(lab)
            quiet.body.addLayout(row)
        side.addWidget(quiet)
        export = Card("Export")
        row = QHBoxLayout()
        for text, fn in ((".eng", self._export_eng), (".csv", self._export_csv), (".png", self._export_png)):
            b = QPushButton(text)
            b.clicked.connect(fn)
            row.addWidget(b)
        export.body.addLayout(row)
        export.body.addWidget(label("The .eng asks for the motor's size and masses.", "caption", wrap=True))
        side.addWidget(export)
        side.addStretch(1)
        mid.addLayout(side, 1)
        root.addLayout(mid)

        files = Card("Files on the stand")
        files.header.addWidget(label("Downloads run while the stand is idle. Arming waits until "
                                     "they finish.", "caption"))
        refresh = QPushButton("Refresh list")
        refresh.clicked.connect(lambda: self.command.emit("file_list", {}))
        files.header.addWidget(refresh)
        self.table = QTableWidget(0, 5)
        self.table.setHorizontalHeaderLabels(["File", "What it is", "Size", "On this laptop", ""])
        self.table.verticalHeader().setVisible(False)
        self.table.horizontalHeader().setStretchLastSection(True)
        self.table.setMinimumHeight(240)
        files.body.addWidget(self.table)
        root.addWidget(files)
        self._listing: list[dict] = []
        self._show_transfer_idle()

    # -- transfer card -------------------------------------------------------------

    def _icon(self, glyph: str, tone: str) -> None:
        bg, fg, _ = TONE[tone]
        self.t_icon.setText(glyph)
        self.t_icon.setStyleSheet(f"background:{bg}; color:{fg}; border-radius:22px; font-size:16pt;"
                                  "font-weight:700; qproperty-alignment: AlignCenter;")

    def _show_transfer_idle(self) -> None:
        self._icon("·", "off")
        self.t_bar.setValue(0)

    def show_waiting(self) -> None:
        self._icon("⤓", "info")
        self.t_title.setText("Fetching the latest fire")
        self.t_detail.setText("Asking the stand for its newest capture. It appears below as soon as it is in.")
        self.t_bar.setValue(0)

    def show_no_capture(self) -> None:
        self._show_transfer_idle()
        self.t_title.setText("No capture on the stand yet")
        self.t_detail.setText("After a burn the stand sends its capture here automatically.")

    def set_transfer(self, kind: int, number: int, progress: float) -> None:
        self._icon("⤓", "info")
        self.t_title.setText("Downloading from the stand")
        self.t_detail.setText(f"{file_name(kind, number)} · {progress * 100:.0f}% · checked chunk by chunk")
        self.t_bar.setValue(int(progress * 100))

    def transfer_failed(self, kind: int, number: int, why: str) -> None:
        self._icon("!", "bad")
        self.t_title.setText("Download stopped")
        self.t_detail.setText(f"{file_name(kind, number)}: {why}. Use Download firing data to try again; "
                              "the stand keeps its copy.")

    # -- showing a capture ------------------------------------------------------------

    def show_capture(self, cap: Capture) -> None:
        self.capture = cap
        ok = cap.verified
        self._icon("✓" if ok else "·", "ok" if ok else "info")
        self.t_title.setText("Capture received and verified" if ok else f"BURST_{cap.number:04d}")
        size = len(cap.times) * 4 / 1024
        self.t_detail.setText(f"BURST_{cap.number:04d}: {len(cap.times):,} samples (~{size:.0f} KB)"
                              + (". CRC-32 matches the stand." if ok else ""))
        self.t_bar.setValue(100)
        self.t_saved.setText(f"Saved to\n{cap.folder}")
        r = cap.result
        if r:
            self.metric["class"].set(f"{r['motor_class']}{r['average_thrust_n']:.0f}", "")
            self.metric["impulse"].set(f"{r['total_impulse_ns']:.1f}", "N·s")
            self.metric["peak"].set(f"{r['peak_thrust_n']:,.0f}", "N")
            self.metric["avg"].set(f"{r['average_thrust_n']:,.0f}", "N")
            self.metric["burn"].set(f"{r['burn_time_s']:.3f}", "s")
            rise = rise_time_s(cap.times, cap.force, r["burn_start_idx"], r["peak_thrust_time_s"])
            self.metric["rise"].set(f"{rise * 1000:.0f}" if rise else "—", "ms")
        else:
            for bv in self.metric.values():
                bv.set("—")
        self.noise_before.setText(f"{cap.noise_before:.2f} N rms" if cap.noise_before else "—")
        self.noise_quiet.setText(f"{cap.noise_quiet:.2f} N rms" if cap.noise_quiet else "—")
        self._plot(cap)

    def _plot(self, cap: Capture) -> None:
        self.plot.clear()
        step = max(1, len(cap.times) // 20000)
        self.plot.plot(cap.times[::step], cap.force[::step], pen=pg.mkPen(theme.BLUE_LINE, width=2))
        r = cap.result
        if r:
            t0, t1 = cap.times[r["burn_start_idx"]], cap.times[r["burn_end_idx"]]
            region = pg.LinearRegionItem((t0, t1), movable=False, brush=pg.mkBrush(58, 47, 23, 120))
            self.plot.addItem(region)
            self.plot.plot([r["peak_thrust_time_s"]], [r["peak_thrust_n"]], pen=None, symbol="o",
                           symbolBrush=theme.CARD, symbolPen=pg.mkPen(theme.BLUE_LINE, width=2))
            pad = 0.3 * (t1 - t0) + 0.1
            self.plot.setXRange(t0 - pad, t1 + pad)
            self.curve_note.setText(f"Thrust starts {t0:.2f} s after the gates switched on. The whole "
                                    f"capture, including the pre-trigger, is in the saved file.")
        else:
            self.curve_note.setText("No burn found in this capture (peak under 20 N).")

    # -- files on the stand -------------------------------------------------------------

    def set_listing(self, items: list[dict], saved: set[tuple[int, int]]) -> None:
        self._listing = items
        self.table.setRowCount(len(items))
        for row, it in enumerate(items):
            name = file_name(it["kind"], it["number"])
            size = it["size"]
            size_txt = f"{size / 1e6:.1f} MB" if size >= 1e6 else f"{size / 1024:.0f} KB"
            have = (it["kind"], it["number"]) in saved
            for col, text in enumerate((name, WHAT[it["kind"]], size_txt,
                                        "Saved · verified" if have else "Not downloaded")):
                self.table.setItem(row, col, QTableWidgetItem(text))
            btn = QPushButton("Download again" if have else "Download")
            btn.clicked.connect(lambda _=False, i=it: self.fetch.emit(i["kind"], i["number"], i["size"], i["crc32"]))
            self.table.setCellWidget(row, 4, btn)
        self.table.resizeColumnsToContents()

    # -- export ------------------------------------------------------------------

    def _need_capture(self) -> bool:
        if self.capture is None or self.capture.result is None:
            QMessageBox.information(self, "Export", "Open a capture with a burn first.")
            return False
        return True

    def _export_csv(self) -> None:
        if self._need_capture():
            path = exporter.export_csv(self.capture.folder, self.capture.times, self.capture.force,
                                       self.capture.result, f"BURST_{self.capture.number:04d}")
            self.t_saved.setText(f"Saved\n{path}")

    def _export_png(self) -> None:
        if self.capture is not None:
            path = self.capture.folder / f"BURST_{self.capture.number:04d}.png"
            self.plot.grab().save(str(path))
            self.t_saved.setText(f"Saved\n{path}")

    def _export_eng(self) -> None:
        if not self._need_capture():
            return
        dlg = QDialog(self)
        dlg.setWindowTitle("Motor details for the .eng file")
        form = QFormLayout(dlg)
        name = QLineEdit(f"ARROW_{self.capture.number:04d}")
        spins = {}
        for key, text, val in (("d", "Diameter (mm)", 38.0), ("l", "Length (mm)", 250.0),
                               ("p", "Propellant mass (g)", 400.0), ("t", "Total mass (g)", 900.0)):
            sp = QDoubleSpinBox()
            sp.setRange(0.0, 100000.0)
            sp.setValue(val)
            spins[key] = sp
            form.addRow(text, sp)
        form.insertRow(0, "Motor name", name)
        box = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        box.accepted.connect(dlg.accept)
        box.rejected.connect(dlg.reject)
        form.addRow(box)
        if dlg.exec() == QDialog.DialogCode.Accepted:
            path = exporter.export_eng(self.capture.folder, self.capture.times, self.capture.force,
                                       self.capture.result, name.text(), spins["d"].value(),
                                       spins["l"].value(), spins["p"].value(), spins["t"].value())
            self.t_saved.setText(f"Saved\n{path}")

    def _load(self) -> None:
        folder = QFileDialog.getExistingDirectory(self, "Open a saved test folder")
        if folder:
            self.command.emit("open_saved", {"folder": folder})
