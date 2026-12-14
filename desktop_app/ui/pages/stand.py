# Stand screen: thrust and state cards, six subsystem cards, start-up checks, activity.
from __future__ import annotations

import html

from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import (QButtonGroup, QGridLayout, QHBoxLayout, QPushButton, QTextBrowser,
                             QVBoxLayout, QWidget)

from core.stand_view import TONE, StandView
from .. import theme
from ..widgets import BigValue, Card, CheckList, SubsystemCard, TrendWidget, label

DOT = {"ok": "#34C77B", "warn": "#F0A829", "bad": "#FF6B70", "cmd": "#5B9BFF", "info": "#8795A5"}
UNITS = {"N": (1.0, "N"), "kgf": (1 / 9.80665, "kgf"), "lbf": (1 / 4.448222, "lbf")}


class StandPage(QWidget):
    command = pyqtSignal(str, object)
    navigate = pyqtSignal(str)

    def __init__(self) -> None:
        super().__init__()
        self.unit = "N"
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(20)

        hero = QHBoxLayout()
        hero.setSpacing(20)
        self.thrust = Card("Thrust")
        self.thrust.header.addWidget(label("1 Hz · mean of the last second", "caption"))
        tare = QPushButton("Tare now")
        tare.clicked.connect(lambda: self.command.emit("tare", {}))
        self.thrust.header.addWidget(tare)
        self.force = BigValue(40)
        self.stats = label("", "soft")
        self.trend = TrendWidget()
        self.scale = label("", "caption")
        for w in (self.force, self.stats, self.trend, label("Last 5 minutes · band = min to max of each second",
                                                          "caption"), self.scale):
            self.thrust.body.addWidget(w)
        hero.addWidget(self.thrust, 2)

        self.state_card = Card("Stand state")
        self.state_name = label("", "h1")
        self.state_sub = label("", "muted")
        self.ready = Card()
        self.ready_title = label("", "cardTitle")
        self.ready_detail = label("", "", wrap=True)
        self.ready.body.addWidget(self.ready_title)
        self.ready.body.addWidget(self.ready_detail)
        self.facts = label("", "soft")
        go = QPushButton("Go to Arm && Fire  →")
        go.setObjectName("primary")
        go.setMinimumHeight(48)
        go.clicked.connect(lambda: self.navigate.emit("arm"))
        for w in (self.state_name, self.state_sub, self.ready, self.facts):
            self.state_card.body.addWidget(w)
        self.state_card.body.addStretch(1)
        self.state_card.body.addWidget(go)
        hero.addWidget(self.state_card, 1)
        root.addLayout(hero)

        root.addWidget(label("Subsystems", "h2"))
        self.grid = QGridLayout()
        self.grid.setSpacing(20)
        self.subs = [SubsystemCard() for _ in range(6)]
        root.addLayout(self.grid)
        self._columns = 0
        self._place_cards(3)

        bottom = QHBoxLayout()
        bottom.setSpacing(20)
        self.init_card = Card("Start-up checks", chip=True)
        self.init_list = CheckList()
        self.init_card.body.addWidget(self.init_list)
        btns = QHBoxLayout()
        self.retry = QPushButton("Retry start-up checks")
        self.retry.clicked.connect(lambda: self.command.emit("retry_init", {}))
        btns.addWidget(self.retry)
        btns.addStretch(1)
        self.init_card.body.addLayout(btns)
        self.init_card.body.addStretch(1)
        bottom.addWidget(self.init_card, 1)

        self.log_card = Card("Activity")
        self.filter = "all"
        group = QButtonGroup(self)
        for key, text in (("all", "All"), ("warn", "Warnings"), ("cmd", "Commands")):
            b = QPushButton(text)
            b.setObjectName("filter")
            b.setCheckable(True)
            b.setChecked(key == "all")
            b.clicked.connect(lambda _=False, k=key: self._set_filter(k))
            group.addButton(b)
            self.log_card.header.addWidget(b)
        self.log = QTextBrowser()
        self.log.setMinimumHeight(320)
        self.log_card.body.addWidget(self.log)
        bottom.addWidget(self.log_card, 2)
        root.addLayout(bottom)
        self._view: StandView | None = None

    def _place_cards(self, columns: int) -> None:
        if columns == self._columns:
            return
        self._columns = columns
        for card in self.subs:
            self.grid.removeWidget(card)
        for i, card in enumerate(self.subs):
            self.grid.addWidget(card, i // columns, i % columns)

    def resizeEvent(self, event) -> None:
        w = event.size().width()
        self._place_cards(3 if w >= 1000 else 2 if w >= 640 else 1)
        super().resizeEvent(event)

    def _set_filter(self, key: str) -> None:
        self.filter = key
        if self._view:
            self._render_log(self._view)

    def _render_log(self, v: StandView) -> None:
        keep = {"all": None, "warn": {"warn", "bad"}, "cmd": {"cmd"}}[self.filter]
        rows = []
        for a in list(v.activity)[:120]:
            if keep and a.tone not in keep:
                continue
            rows.append(
                f'<tr><td style="color:{theme.MUTED}; font-family:{theme.MONO}; padding:6px 12px 6px 0">'
                f'{a.time}</td><td style="color:{DOT.get(a.tone, DOT["info"])}; padding:6px 8px 6px 0">●</td>'
                f'<td style="padding:6px 0"><b>{html.escape(a.title)}</b><br>'
                f'<span style="color:{theme.MUTED}">{html.escape(a.detail)}</span></td></tr>')
        empty = f'<p style="color:{theme.MUTED}">Nothing yet.</p>'
        self.log.setHtml(f'<table width="100%">{"".join(rows)}</table>' if rows else empty)

    def refresh(self, v: StandView) -> None:
        self._view = v
        k, unit = UNITS[self.unit]
        mean, lo, hi, n = v.force()
        if n:
            shown = round(mean * k, 1) or 0.0           # never "-0.0"
            self.force.set(f"{shown:.1f}", unit)
            self.stats.setText(f"Min {lo * k:.1f} {unit}   ·   Max {hi * k:.1f} {unit}   ·   {n:,} samples")
        else:
            self.force.set("—", unit)
            self.stats.setText("No readings yet: the ADC starts after the start-up checks")
        self.trend.set_points([(t, a * k, b * k, c * k) for t, a, b, c in v.trend])
        if v.status:
            s = v.status
            self.scale.setText(f"Scale {s['cal_scale']:.5g} N/count · tare {s['tare_offset']:,} counts")
        name, sub = v.state_text()
        self.state_name.setText(name)
        self.state_sub.setText(sub)
        ready = v.ready_to_arm()
        tone = "ok" if ready else ("bad" if name in ("FAULT",) else "warn")
        bg, fg, _ = TONE[tone]
        self.ready.setStyleSheet(f"#card {{ background:{bg}; border:none; }} QLabel {{ color:{fg}; }}")
        self.ready_title.setText("Ready to arm" if ready else "Not ready to arm")
        self.ready_detail.setText(self._ready_detail(v) if ready else v.why_not_ready())
        if v.hello:
            h = v.hello
            self.facts.setText(f"Countdown {h['countdown_s']} s   ·   Pulse {h['pulse_ms'] / 1000:.1f} s   ·   "
                               f"Capture {h['capture_s'] + h['pretrigger_ms'] / 1000:.0f} s")
        for card, data in zip(self.subs, v.cards()):
            card.show_data(data)
        rows = v.init_rows()
        passed = sum(1 for _, key, _ in rows if key in ("pass", "info"))
        failed = any(key == "fail" for _, key, _ in rows)
        self.init_card.chip.set(f"{passed} of {len(rows)} passed" if not failed else "Failed",
                                "bad" if failed else "ok" if passed == len(rows) else "info")
        self.init_list.set_items(rows)
        self.retry.setVisible(failed)
        self._render_log(v)

    @staticmethod
    def _ready_detail(v: StandView) -> str:
        j9, j10 = v.continuity()
        open_ = [n for n, c in (("J9", j9), ("J10", j10)) if c != 1]
        extra = f" {' and '.join(open_)} will not fire." if open_ else ""
        return f"All {len(v.checks())} checks pass.{extra}"
