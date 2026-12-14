#!/usr/bin/env python3
# Renders every page of the desktop app against the simulated stand, headless, to PNGs:
#     python tools/app_screenshots.py OUT_DIR
# Used to check the layout without a screen; also handy for docs.
from __future__ import annotations

import os
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "desktop_app"), str(ROOT / "tests")]
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from qt_env import ensure_qt_plugins  # noqa: E402

ensure_qt_plugins()

from PyQt6.QtCore import QEventLoop, QSettings  # noqa: E402
from PyQt6.QtWidgets import QApplication  # noqa: E402

from core.protocol_v3 import defs  # noqa: E402
from link_harness import KEY, fast_config  # noqa: E402
from sim.stand_model import StandModel, wall_clock_ms  # noqa: E402
from sim.ws_server import SimServer  # noqa: E402
from ui import theme  # noqa: E402


def main(out: Path) -> int:
    out.mkdir(parents=True, exist_ok=True)
    app = QApplication([])
    theme.load_fonts()
    app.setStyleSheet(theme.stylesheet())
    tmp = Path(tempfile.mkdtemp())
    QSettings.setPath(QSettings.Format.IniFormat, QSettings.Scope.UserScope, str(tmp / "cfg"))
    server = SimServer(lambda: StandModel(fast_config(countdown_s=8, warn_s=3, capture_s=3, postburn_s=30),
                                          KEY, wall_clock_ms), port=0)
    from ui.main_window import MainWindow
    from ui.pages.settings import Settings
    s = Settings()
    s.set("address", f"127.0.0.1:{server.port}")
    s.set("folder", str(tmp / "tests"))
    s.set("auto_connect", False)
    s.set("sounds", False)
    s.set_key(KEY)
    w = MainWindow()
    w.resize(1440, 1000)
    w.show()

    def spin(cond, t=30.0):
        end = time.monotonic() + t
        while not cond() and time.monotonic() < end:
            app.processEvents(QEventLoop.ProcessEventsFlag.AllEvents, 20)
            time.sleep(0.005)

    def shot(page: str, name: str) -> None:
        w.go(page)
        for _ in range(30):
            app.processEvents()
            time.sleep(0.01)
        w.grab().save(str(out / f"{name}.png"))
        print("saved", out / f"{name}.png")

    w.connect_stand()
    spin(lambda: w.view.state == defs.State.IDLE and w.view.status is not None)
    spin(lambda: False, 3.5)                       # a few seconds of trend
    shot("stand", "1_stand_idle")
    shot("arm", "2_arm_ready")
    w.page_arm.arm_btn.click()
    spin(lambda: w.view.can_fire)
    shot("arm", "3_armed")
    w.page_arm.fire_btn.held.emit()
    spin(lambda: w.view.state == defs.State.COUNTDOWN)
    spin(lambda: False, 1.5)
    shot("arm", "4_countdown")
    spin(lambda: w.view.quiet)
    spin(lambda: False, 0.8)
    shot("arm", "5_quiet")
    spin(lambda: w.view.last_capture is not None, 40)
    spin(lambda: False, 1.0)
    shot("results", "6_results")
    shot("calibration", "7_calibration")
    shot("settings", "8_settings")
    server.model.state = defs.State.IDLE
    w.view.quiet = False
    w.close()
    server.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main(Path(sys.argv[1] if len(sys.argv) > 1 else "screenshots")))
