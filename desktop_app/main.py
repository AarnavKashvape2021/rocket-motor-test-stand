# ARROW desktop app entry point:  cd desktop_app && python main.py
# (or the desktop shortcut: python install_shortcut.py)
import sys
from pathlib import Path

import crash_log

crash_log.install()                     # no console (the shortcut): errors go to ~/Documents/ARROW/app.log

from qt_env import ensure_qt_dlls, ensure_qt_plugins  # noqa: E402

ensure_qt_dlls()
ensure_qt_plugins()

from PyQt6.QtGui import QIcon  # noqa: E402
from PyQt6.QtWidgets import QApplication  # noqa: E402

from ui import theme  # noqa: E402
from ui.main_window import MainWindow  # noqa: E402

ICON = Path(__file__).resolve().parent / "ui" / "assets" / "arrow.png"


def main() -> None:
    if sys.platform == "win32":
        import ctypes
        # Its own taskbar button and icon, not Python's, when started from the shortcut.
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("ARROW.TestStand")
    app = QApplication(sys.argv)
    app.setApplicationName("ARROW Test Stand")
    if ICON.exists():
        app.setWindowIcon(QIcon(str(ICON)))
    theme.load_fonts()
    app.setStyleSheet(theme.stylesheet())
    window = MainWindow()
    window.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
