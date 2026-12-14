"""Make the desktop package, tools and test helpers importable from any test."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
for path in (ROOT / "desktop_app", ROOT / "tools", ROOT / "tests"):
    if str(path) not in sys.path:
        sys.path.insert(0, str(path))

from qt_env import ensure_qt_plugins  # noqa: E402

ensure_qt_plugins()
