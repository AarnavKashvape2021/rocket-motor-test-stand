# The redesigned app, headless, against the simulated stand over a real WebSocket:
# connect, start-up checks, ARM, HOLD TO FIRE, the quiet window, the capture saved and
# analysed, and Esc aborting a countdown. QSettings go to a temp folder.
import os
import time

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
QtWidgets = pytest.importorskip("PyQt6.QtWidgets")
from PyQt6.QtCore import QEventLoop, QSettings, Qt  # noqa: E402
from PyQt6.QtTest import QTest  # noqa: E402

from core.protocol_v3 import defs  # noqa: E402
from link_harness import KEY, fast_config  # noqa: E402
from sim.stand_model import StandModel, wall_clock_ms  # noqa: E402
from sim.ws_server import SimServer  # noqa: E402

S = defs.State


@pytest.fixture(scope="module")
def qapp():
    from ui import theme
    app = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
    app.setStyleSheet(theme.stylesheet())
    return app


def spin(app, cond, timeout_s=25.0):
    end = time.monotonic() + timeout_s
    while not cond():
        if time.monotonic() > end:
            raise AssertionError("timed out")
        app.processEvents(QEventLoop.ProcessEventsFlag.AllEvents, 20)
        time.sleep(0.005)


class Prompts:
    # A modal dialog in a headless run waits forever for a click: the tests answer it.
    def __init__(self) -> None:
        self.asked: list[str] = []
        self.reply = QtWidgets.QMessageBox.StandardButton.Yes

    def question(self, parent, title, text, *args, **kwargs):
        self.asked.append(title)
        return self.reply


@pytest.fixture
def prompts(monkeypatch):
    p = Prompts()
    monkeypatch.setattr(QtWidgets.QMessageBox, "question", p.question)
    return p


@pytest.fixture
def window(qapp, tmp_path, prompts):
    QSettings.setPath(QSettings.Format.IniFormat, QSettings.Scope.UserScope, str(tmp_path / "cfg"))
    server = SimServer(lambda: StandModel(fast_config(countdown_s=4, warn_s=2, capture_s=2, postburn_s=2),
                                          KEY, wall_clock_ms), port=0)
    from ui.main_window import MainWindow
    from ui.pages.settings import Settings
    s = Settings()
    s.set("address", f"127.0.0.1:{server.port}")
    s.set("folder", str(tmp_path / "tests"))
    s.set("auto_connect", False)
    s.set("sounds", False)
    s.set_key(KEY)
    w = MainWindow()
    w.show()
    w.connect_stand()
    spin(qapp, lambda: w.view.state == S.IDLE and w.view.controller and w.view.status is not None)
    yield w, server
    prompts.reply = QtWidgets.QMessageBox.StandardButton.Yes
    w.close()
    server.close()
    qapp.processEvents()


def test_stand_page_fills_every_card(qapp, window):
    w, _ = window
    spin(qapp, lambda: len(w.view.cards()) == 6)
    w.refresh()
    titles = [c.title.text() for c in w.page_stand.subs]
    assert titles == ["Load cell ADC", "SD card", "Arm key and pyro bus", "Igniters",
                      "Wireless link", "Stand system"]
    assert w.page_stand.ready_title.text() == "Ready to arm"
    assert w.page_stand.init_card.chip.text().endswith("7 of 7 passed")
    assert "IDLE" in w.pill_state.text()


def test_arm_hold_to_fire_quiet_capture_and_results(qapp, window):
    w, server = window
    w.go("arm")
    assert w.page_arm.arm_btn.isEnabled()
    w.page_arm.arm_btn.click()
    spin(qapp, lambda: w.view.can_fire)
    w.refresh()
    assert w.page_arm.stack.currentIndex() == 1 and w.page_arm.fire_btn.isEnabled()
    w.page_arm.fire_btn.held.emit()               # what a 1.5 s press produces
    spin(qapp, lambda: server.model.state in (S.COUNTDOWN, S.WARNING))
    spin(qapp, lambda: w.view.tint_key() == "countdown" or w.view.state == S.WARNING)
    spin(qapp, lambda: w.view.quiet)
    w.refresh()
    assert w.page_arm.stack.currentIndex() == 3   # the dark radio-silent panel
    spin(qapp, lambda: w.view.last_capture is not None, timeout_s=30)
    assert w.view.last_capture[1] is True         # CRC verified
    spin(qapp, lambda: w.stack.currentIndex() == 2)   # auto-opened Results
    assert w.page_results.metric["class"].value.text().startswith("J")
    cap = w.page_results.capture
    assert (cap.folder / "BURST_0001.bin").exists() and (cap.folder / "events.log").exists()


def test_escape_aborts_a_countdown(qapp, window):
    w, server = window
    w.page_arm.arm_btn.click()
    spin(qapp, lambda: w.view.can_fire)
    w.page_arm.fire_btn.held.emit()
    spin(qapp, lambda: w.view.state == S.COUNTDOWN)
    QTest.keyClick(w, Qt.Key.Key_Escape)
    spin(qapp, lambda: server.model.state == S.IDLE)
    assert server.model.last_abort == defs.Reason.CLIENT_ABORT
    spin(qapp, lambda: w.view.state == S.IDLE)    # and the app sees it on the next STATUS


def test_closing_while_armed_asks_first(qapp, window, prompts):
    w, server = window
    w.page_arm.arm_btn.click()
    spin(qapp, lambda: w.view.can_fire and w.view.state == S.ARMED)
    prompts.reply = QtWidgets.QMessageBox.StandardButton.No
    assert w.close() is False and w.isVisible()
    assert prompts.asked == ["The stand is live"] and server.model.state == S.ARMED
