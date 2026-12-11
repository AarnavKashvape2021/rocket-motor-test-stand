# ARROW desktop app entry point:  cd desktop_app && python main.py
import sys

from qt_env import ensure_qt_plugins

ensure_qt_plugins()

from PyQt6.QtWidgets import QApplication  # noqa: E402

from ui import theme  # noqa: E402
from ui.main_window import MainWindow  # noqa: E402


def main() -> None:
    app = QApplication(sys.argv)
    app.setApplicationName("ARROW Test Stand")
    theme.load_fonts()
    app.setStyleSheet(theme.stylesheet())
    window = MainWindow()
    window.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
