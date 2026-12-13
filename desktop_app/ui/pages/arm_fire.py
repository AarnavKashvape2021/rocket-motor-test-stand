# Arm & Fire: a sequence stepper and one panel per phase. ABORT is the largest control
# whenever anything is live; Esc and Space abort from anywhere (main_window.py).
from __future__ import annotations

from PyQt6.QtCore import Qt, pyqtSignal
from PyQt6.QtWidgets import (QHBoxLayout, QLabel, QProgressBar, QPushButton, QSpinBox,
                             QStackedWidget, QVBoxLayout, QWidget)

from core.protocol_v3 import defs
from core.stand_view import TONE, StandView
from .. import theme
from ..widgets import Card, CheckList, HoldButton, label

S = defs.State
STEPS = ["Armed", "Fire sent", "Countdown", "Firing", "Capture sent", "Results"]


class ArmFirePage(QWidget):
    command = pyqtSignal(str, object)
    navigate = pyqtSignal(str)

    def __init__(self) -> None:
        super().__init__()
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(20)

        stepper = Card()
        row = QHBoxLayout()
        self.step_labels: list[QLabel] = []
        for i, name in enumerate(STEPS):
            lab = QLabel()
            lab.setTextFormat(Qt.TextFormat.RichText)
            row.addWidget(lab, 1)
            self.step_labels.append(lab)
        stepper.body.addLayout(row)
        root.addWidget(stepper)

        main = QHBoxLayout()
        main.setSpacing(20)
        self.panel = Card()
        self.stack = QStackedWidget()
        self.panel.body.addWidget(self.stack)
        self._build_panels()
        main.addWidget(self.panel, 2)

        side = QVBoxLayout()
        side.setSpacing(20)
        self.checks_card = Card("Live checks")
        self.checks = CheckList()
        self.checks_note = label("", "caption", wrap=True)
        self.checks_card.body.addWidget(self.checks)
        self.checks_card.body.addWidget(self.checks_note)
        side.addWidget(self.checks_card)
        nxt = Card("What happens next")
        for when, color, text in (("T−5", "#FFC85C", "Buzzer on and the red light goes solid at the stand."),
                                  ("T−0", "#FF8A8A", "The igniters fire. The radio goes silent while the "
                                                     "stand captures, for up to 20 s."),
                                  ("After", "#9CC0FF", "The capture is sent here, checked, saved and opened "
                                                       "in Results.")):
            line = QHBoxLayout()
            w = QLabel(when)
            w.setStyleSheet(theme.mono_css(10) + f" color:{color};")
            w.setFixedWidth(56)
            line.addWidget(w, 0, Qt.AlignmentFlag.AlignTop)
            line.addWidget(label(text, "soft", wrap=True), 1)
            nxt.body.addLayout(line)
        side.addWidget(nxt)
        side.addStretch(1)
        main.addLayout(side, 1)
        root.addLayout(main)
        root.addStretch(1)

    def _page(self) -> tuple[QWidget, QVBoxLayout]:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(16)
        self.stack.addWidget(w)
        return w, lay

    def _build_panels(self) -> None:
        # 0 ready to arm
        _, lay = self._page()
        lay.addWidget(label("Arm the stand", "h1"))
        self.ready_text = label("", "soft", wrap=True)
        lay.addWidget(self.ready_text)
        row = QHBoxLayout()
        row.addWidget(label("Arm window", "soft"))
        self.window_s = QSpinBox()
        self.window_s.setRange(20, 300)
        self.window_s.setValue(60)
        self.window_s.setSuffix(" s")
        row.addWidget(self.window_s)
        row.addStretch(1)
        lay.addLayout(row)
        self.arm_btn = QPushButton("ARM")
        self.arm_btn.setObjectName("primary")
        self.arm_btn.setMinimumHeight(64)
        self.arm_btn.clicked.connect(lambda: self.command.emit("request_arm", {"window_s": self.window_s.value()}))
        lay.addWidget(self.arm_btn)
        self.last_capture = QPushButton()
        self.last_capture.clicked.connect(lambda: self.navigate.emit("results"))
        lay.addWidget(self.last_capture)
        lay.addStretch(1)
        # 1 armed
        _, lay = self._page()
        lay.addWidget(label("Armed", "h1"))
        self.armed_text = label("", "soft", wrap=True)
        lay.addWidget(self.armed_text)
        self.fire_btn = HoldButton("HOLD TO FIRE")
        self.fire_btn.held.connect(lambda: self.command.emit("fire", {}))
        lay.addWidget(self.fire_btn)
        disarm = QPushButton("Disarm")
        disarm.setObjectName("dangerOutline")
        disarm.clicked.connect(lambda: self.command.emit("abort", {}))
        lay.addWidget(disarm)
        lay.addStretch(1)
        # 2 countdown
        _, lay = self._page()
        self.cd_chip = label("", "")
        lay.addWidget(self.cd_chip, 0, Qt.AlignmentFlag.AlignLeft)
        self.cd_big = QLabel("T−30")
        self.cd_big.setStyleSheet(theme.mono_css(72))
        lay.addWidget(self.cd_big)
        self.cd_bar = QProgressBar()
        self.cd_bar.setTextVisible(False)
        lay.addWidget(self.cd_bar)
        self.cd_text = label("", "soft", wrap=True)
        lay.addWidget(self.cd_text)
        abort = QPushButton("ABORT")
        abort.setObjectName("danger")
        abort.setMinimumHeight(110)
        abort.setAccessibleName("Abort the countdown")
        abort.clicked.connect(lambda: self.command.emit("abort", {}))
        lay.addWidget(abort)
        lay.addWidget(label("Esc or Space also aborts, from any screen.", "muted"), 0,
                      Qt.AlignmentFlag.AlignHCenter)
        lay.addStretch(1)
        # 3 quiet window
        _, lay = self._page()
        dark = Card()
        dark.setObjectName("quietPanel")
        dark.body.addWidget(label("Firing · radio silent", "h1"))
        dark.body.addWidget(label("The stand is capturing and not transmitting, so the load cell supply "
                                  "stays quiet. It is still connected. Nothing is wrong.", "soft", wrap=True))
        self.q_big = QLabel("20 s")
        self.q_big.setStyleSheet(theme.mono_css(48))
        dark.body.addWidget(self.q_big)
        dark.body.addWidget(label("until it reports back (20 s at most)", "muted"))
        self.q_bar = QProgressBar()
        self.q_bar.setTextVisible(False)
        dark.body.addWidget(self.q_bar)
        q_abort = QPushButton("ABORT still works: it cuts the pulse if it is on")
        q_abort.setObjectName("dangerOutline")
        q_abort.setMinimumHeight(56)
        q_abort.clicked.connect(lambda: self.command.emit("abort", {}))
        dark.body.addWidget(q_abort)
        lay.addWidget(dark)
        lay.addStretch(1)
        # 4 after the burn
        _, lay = self._page()
        self.post_title = label("", "h1")
        self.post_text = label("", "soft", wrap=True)
        self.post_bar = QProgressBar()
        self.post_bar.setTextVisible(False)
        open_results = QPushButton("Open results")
        open_results.setObjectName("primary")
        open_results.clicked.connect(lambda: self.navigate.emit("results"))
        for w in (self.post_title, self.post_text, self.post_bar, open_results):
            lay.addWidget(w)
        lay.addStretch(1)
        # 5 not available
        _, lay = self._page()
        self.na_title = label("", "h1")
        self.na_text = label("", "soft", wrap=True)
        go = QPushButton("Go to Stand")
        go.clicked.connect(lambda: self.navigate.emit("stand"))
        for w in (self.na_title, self.na_text, go):
            lay.addWidget(w)
        lay.addStretch(1)

    def _stepper(self, current: int, aborted: bool = False) -> None:
        for i, (lab, name) in enumerate(zip(self.step_labels, STEPS)):
            if i < current:
                bg, fg, glyph, text = TONE["ok"][0], TONE["ok"][1], "✓", theme.INK
            elif i == current:
                tone = "bad" if aborted else "info"
                bg, fg, glyph, text = TONE[tone][2], "white", "×" if aborted else str(i + 1), theme.INK
            else:
                bg, fg, glyph, text = theme.DIVIDER, theme.MUTED, str(i + 1), theme.MUTED
            lab.setText(f'<span style="background:{bg}; color:{fg}; font-weight:700">&nbsp;{glyph}&nbsp;'
                        f'</span>&nbsp;&nbsp;<span style="color:{text}; font-weight:600">{name}</span>')

    def refresh(self, v: StandView) -> None:
        st = v.state
        h = v.hello or {}
        self.checks.set_items([(c.name, "pass" if c.ok else "fail", c.value) for c in v.checks()]
                              if not v.quiet else [(c.name, "pending", "—") for c in v.checks()])
        self.checks_note.setText("Not reported while the radio is silent." if v.quiet else
                                 "If any of these fails while armed or counting down, the stand "
                                 "aborts by itself.")
        if v.quiet or st == S.FIRING:
            self.stack.setCurrentIndex(3)
            left = max(0.0, (h.get("quiet_max_ms", 20000) / 1000.0) - v.quiet_elapsed_s())
            self.q_big.setText(f"{left:.0f} s")
            self.q_bar.setValue(int(100 * v.quiet_elapsed_s() / max(1.0, h.get("quiet_max_ms", 20000) / 1000)))
            self._stepper(3)
        elif not v.link_up:
            self._na("Not connected", "Connect to the stand from Settings. If it was armed, it has "
                                      "aborted by itself: losing the link aborts an armed stand.")
            self._stepper(-1)
        elif st in (S.COUNTDOWN, S.WARNING):
            self.stack.setCurrentIndex(2)
            rem = v.remaining_s()
            total = h.get("countdown_s", 30)
            warn = st == S.WARNING
            self.cd_big.setText(f"T−{int(rem + 0.999):02d}")
            self.cd_big.setStyleSheet(theme.mono_css(72) + f" color:{'#FF8A8A' if warn else theme.INK};")
            self.cd_bar.setValue(int(100 * (total - rem) / max(1, total)))
            bg, fg, _ = TONE["bad" if warn else "warn"]
            self.cd_chip.setText("Warning: buzzer on at the stand" if warn else "Stand is counting down")
            self.cd_chip.setStyleSheet(f"background:{bg}; color:{fg}; border-radius:11px; padding:3px 10px;"
                                       "font-weight:600;")
            j9, j10 = v.continuity()
            firing = [n for n, c in (("J9", j9), ("J10", j10)) if c == 1]
            self.cd_text.setText(f"Firing {' and '.join(firing) or 'nothing'} for "
                                 f"{h.get('pulse_ms', 5000) / 1000:.1f} s.")
            self._stepper(2)
        elif st == S.ARMED:
            self.stack.setCurrentIndex(1)
            self.armed_text.setText(f"Arm window: {v.remaining_s():.0f} s left. Hold FIRE for 1.5 s to start "
                                    f"the {h.get('countdown_s', 30)} s countdown at the stand.")
            self.fire_btn.setEnabled(v.can_fire)
            self._stepper(0)
        elif st == S.POSTBURN or v.transfer is not None:
            self.stack.setCurrentIndex(4)
            if v.transfer is not None:
                kind, number, prog = v.transfer
                self.post_title.setText("Receiving the capture")
                self.post_text.setText(f"BURST_{number:04d} · checked chunk by chunk as it arrives")
                self.post_bar.setValue(int(prog * 100))
                self._stepper(4)
            elif v.last_capture:
                self.post_title.setText("Capture received and verified" if v.last_capture[1] else
                                        "Capture received")
                self.post_text.setText(f"BURST_{v.last_capture[0]:04d} is saved on this laptop.")
                self.post_bar.setValue(100)
                self._stepper(5)
            else:
                self.post_title.setText("Waiting for the capture")
                self.post_text.setText("The stand is closing the file on its SD card.")
                self.post_bar.setValue(0)
                self._stepper(4)
        elif st == S.IDLE:
            self.stack.setCurrentIndex(0)
            ready = v.ready_to_arm()
            self.arm_btn.setEnabled(ready)
            self.ready_text.setText("All checks pass. ARM opens the arm window; FIRE then starts the "
                                    "stand's countdown." if ready else v.why_not_ready())
            self.last_capture.setVisible(v.last_capture is not None)
            if v.last_capture:
                self.last_capture.setText(f"Last capture BURST_{v.last_capture[0]:04d}: open results")
            self._stepper(6 if v.last_capture and v.just_fired else -1, aborted=False)
        else:
            name, sub = v.state_text()
            self._na(f"The stand is {name}", sub + ". Arming needs the stand IDLE.")
            self._stepper(-1)

    def _na(self, title: str, text: str) -> None:
        self.stack.setCurrentIndex(5)
        self.na_title.setText(title)
        self.na_text.setText(text)
