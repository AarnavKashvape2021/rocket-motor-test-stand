# Building blocks of the card UI. Everything here is display-only; pages wire the signals.
from __future__ import annotations

from PyQt6.QtCore import QRectF, Qt, QTimer, pyqtSignal
from PyQt6.QtGui import QColor, QPainter, QPainterPath, QPen
from PyQt6.QtWidgets import (QAbstractButton, QFrame, QGridLayout, QHBoxLayout, QLabel,
                             QPushButton, QSizePolicy, QVBoxLayout, QWidget)

from core.stand_view import TONE, Row
from . import theme


def label(text: str = "", name: str = "", wrap: bool = False) -> QLabel:
    lab = QLabel(text)
    if name:
        lab.setObjectName(name)
    lab.setWordWrap(wrap)
    return lab


class Chip(QLabel):
    # Status chip: a dot and a word, never colour alone.
    def __init__(self, text: str = "", tone: str = "off") -> None:
        super().__init__()
        self.set(text, tone)

    def set(self, text: str, tone: str) -> None:
        bg, fg, dot = TONE.get(tone, TONE["off"])
        self.setText(f'<span style="color:{dot}">●</span>&nbsp;{text}')
        self.setStyleSheet(f"background:{bg}; color:{fg}; border-radius:11px; padding:3px 10px;"
                           "font-weight:600; font-size:9pt;")


class Pill(QLabel):
    def set(self, text: str, bg: str, fg: str, dot: str | None = None) -> None:
        dot_html = f'<span style="color:{dot}">●</span>&nbsp;' if dot else ""
        self.setText(dot_html + text)
        self.setStyleSheet(f"background:{bg}; color:{fg}; border-radius:17px; padding:7px 14px;"
                           "font-weight:700;")


class Card(QFrame):
    def __init__(self, title: str = "", chip: bool = False) -> None:
        super().__init__()
        self.setObjectName("card")
        self.body = QVBoxLayout(self)
        self.body.setContentsMargins(20, 18, 20, 18)
        self.body.setSpacing(12)
        self.header = QHBoxLayout()
        self.header.setSpacing(10)
        self.title = label(title, "cardTitle")
        self.header.addWidget(self.title)
        self.chip = Chip() if chip else None
        if self.chip:
            self.header.addWidget(self.chip, 0, Qt.AlignmentFlag.AlignVCenter)
        self.header.addStretch(1)
        if title or chip:
            self.body.addLayout(self.header)


class BigValue(QWidget):
    def __init__(self, size: int = 22) -> None:
        super().__init__()
        lay = QHBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(6)
        self.value = QLabel("—")
        self._css = theme.mono_css(size)
        self.value.setStyleSheet(self._css)
        self.unit = label("", "muted")
        lay.addWidget(self.value, 0, Qt.AlignmentFlag.AlignBaseline)
        lay.addWidget(self.unit, 0, Qt.AlignmentFlag.AlignBaseline)
        lay.addStretch(1)

    def set(self, value: str, unit: str = "", color: str | None = None) -> None:
        self.value.setText(value)
        self.unit.setText(unit)
        self.value.setStyleSheet(self._css + (f" color:{color};" if color else ""))


class RowList(QWidget):
    # label ........ value rows with a divider above each.
    def __init__(self) -> None:
        super().__init__()
        self._lay = QVBoxLayout(self)
        self._lay.setContentsMargins(0, 0, 0, 0)
        self._lay.setSpacing(0)
        self._rows: list[tuple[QFrame, QLabel, QLabel]] = []

    def set_rows(self, rows: list[Row]) -> None:
        while len(self._rows) < len(rows):
            line = QFrame()
            line.setObjectName("divider")
            box = QHBoxLayout()
            box.setContentsMargins(0, 7, 0, 7)
            a, b = label("", "soft"), QLabel()
            box.addWidget(a)
            box.addStretch(1)
            box.addWidget(b)
            self._lay.addWidget(line)
            self._lay.addLayout(box)
            self._rows.append((line, a, b))
        for i, (line, a, b) in enumerate(self._rows):
            visible = i < len(rows)
            line.setVisible(visible)
            a.setVisible(visible)
            b.setVisible(visible)
            if visible:
                a.setText(rows[i].label)
                b.setText(rows[i].value)
                fg = TONE[rows[i].tone][1] if rows[i].tone in TONE else theme.INK
                b.setStyleSheet(theme.mono_css(9, 500) + f" color:{fg};")

class SubsystemCard(Card):
    def __init__(self) -> None:
        super().__init__("", chip=True)
        self.big = BigValue(20)
        self.caption = label("", "caption", wrap=True)
        self.rows = RowList()
        self.body.addWidget(self.big)
        self.body.addWidget(self.caption)
        self.body.addWidget(self.rows)
        self.body.addStretch(1)

    def show_data(self, d) -> None:
        self.title.setText(d.name)
        self.chip.set(d.status, d.tone)
        self.big.set(d.big, d.unit)
        self.caption.setText(d.caption)
        self.rows.set_rows(d.rows)


class CheckList(QWidget):
    # Icon + name + value rows; keys: pass | fail | info | pending.
    ICON = {"pass": ("✓", "ok"), "fail": ("✕", "bad"), "info": ("i", "info"),
            "pending": ("·", "off"), "warn": ("!", "warn")}

    def __init__(self) -> None:
        super().__init__()
        self._grid = QGridLayout(self)
        self._grid.setContentsMargins(0, 0, 0, 0)
        self._grid.setHorizontalSpacing(12)
        self._grid.setVerticalSpacing(8)
        self._items: list[tuple[QLabel, QLabel, QLabel]] = []

    def set_items(self, items: list[tuple[str, str, str]]) -> None:
        while len(self._items) < len(items):
            r = len(self._items)
            icon, name, value = QLabel(), QLabel(), QLabel()
            icon.setFixedSize(24, 24)
            icon.setAlignment(Qt.AlignmentFlag.AlignCenter)
            value.setStyleSheet(theme.mono_css(9, 500) + f" color:{theme.SOFT};")
            self._grid.addWidget(icon, r, 0)
            self._grid.addWidget(name, r, 1)
            self._grid.addWidget(value, r, 2, Qt.AlignmentFlag.AlignRight)
            self._items.append((icon, name, value))
        self._grid.setColumnStretch(1, 1)
        for i, (icon, name, value) in enumerate(self._items):
            vis = i < len(items)
            for w in (icon, name, value):
                w.setVisible(vis)
            if vis:
                n, key, v = items[i]
                glyph, tone = self.ICON.get(key, self.ICON["pending"])
                bg, fg, _ = TONE[tone]
                icon.setText(glyph)
                icon.setStyleSheet(f"background:{bg}; color:{fg}; border-radius:12px; font-weight:700;")
                name.setText(n)
                value.setText(v)


class Toggle(QAbstractButton):
    # A switch: a real checkable button (keyboard and screen readers work), painted as a track.
    def __init__(self, checked: bool = False, locked: bool = False) -> None:
        super().__init__()
        self.setCheckable(True)
        self.setChecked(checked)
        self.setEnabled(not locked)
        self.setFixedSize(60, 44)
        self.setCursor(Qt.CursorShape.PointingHandCursor)

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        track = QRectF(4, 7, 52, 30)
        p.setOpacity(1.0 if self.isEnabled() else 0.6)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor(theme.BLUE if self.isChecked() else "#56606C"))
        p.drawRoundedRect(track, 15, 15)
        x = track.right() - 27 if self.isChecked() else track.left() + 3
        p.setBrush(QColor("white"))
        p.drawEllipse(QRectF(x, track.top() + 3, 24, 24))
        if self.hasFocus():
            p.setPen(QPen(QColor(theme.BLUE_LINE), 2))
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.drawRoundedRect(track.adjusted(-2, -2, 2, 2), 17, 17)


class HoldButton(QPushButton):
    # HOLD TO FIRE: emits held() only after the button stays pressed for hold_ms.
    held = pyqtSignal()

    def __init__(self, text: str, hold_ms: int = 1500) -> None:
        super().__init__(text)
        self.setObjectName("primary")
        self.setMinimumHeight(96)
        self.hold_ms = hold_ms
        self._elapsed = 0
        self._timer = QTimer(self)
        self._timer.setInterval(30)
        self._timer.timeout.connect(self._step)
        self.pressed.connect(self._start)
        self.released.connect(self._stop)

    def _start(self) -> None:
        self._elapsed = 0
        self._timer.start()

    def _stop(self) -> None:
        self._timer.stop()
        self._elapsed = 0
        self.update()

    def _step(self) -> None:
        self._elapsed += self._timer.interval()
        self.update()
        if self._elapsed >= self.hold_ms:
            self._timer.stop()
            self._elapsed = 0
            self.held.emit()

    def paintEvent(self, event) -> None:
        super().paintEvent(event)
        if self._elapsed:
            p = QPainter(self)
            p.setRenderHint(QPainter.RenderHint.Antialiasing)
            frac = min(1.0, self._elapsed / self.hold_ms)
            path = QPainterPath()
            path.addRoundedRect(QRectF(self.rect()), 10, 10)
            p.setClipPath(path)
            p.fillRect(QRectF(0, 0, self.width() * frac, self.height()), QColor(255, 255, 255, 60))


class TrendWidget(QWidget):
    # 5-minute force trend: min-max band and mean line, from StandView.trend.
    def __init__(self) -> None:
        super().__init__()
        self.setMinimumHeight(120)
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self._pts: list[tuple[float, float, float, float]] = []

    def set_points(self, pts) -> None:
        self._pts = list(pts)[-300:]
        self.update()

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        w, h = self.width(), self.height()
        p.setPen(QPen(QColor(theme.CARD_BORDER), 1, Qt.PenStyle.DashLine))
        p.drawLine(0, h // 2, w, h // 2)
        if len(self._pts) < 2:
            return
        lo = min(pt[2] for pt in self._pts)
        hi = max(pt[3] for pt in self._pts)
        span = max(hi - lo, 2.0)
        mid = (hi + lo) / 2
        y = lambda v: h / 2 - (v - mid) / span * (h - 12)  # noqa: E731
        n = len(self._pts)
        x = lambda i: i * (w - 1) / (n - 1)  # noqa: E731
        band = QPainterPath()
        band.moveTo(x(0), y(self._pts[0][3]))
        for i, pt in enumerate(self._pts):
            band.lineTo(x(i), y(pt[3]))
        for i in range(n - 1, -1, -1):
            band.lineTo(x(i), y(self._pts[i][2]))
        band.closeSubpath()
        p.fillPath(band, QColor("#2D4B7A"))
        line = QPainterPath()
        line.moveTo(x(0), y(self._pts[0][1]))
        for i, pt in enumerate(self._pts):
            line.lineTo(x(i), y(pt[1]))
        p.setPen(QPen(QColor(theme.BLUE_LINE), 2))
        p.drawPath(line)


def hline() -> QFrame:
    line = QFrame()
    line.setObjectName("divider")
    return line
