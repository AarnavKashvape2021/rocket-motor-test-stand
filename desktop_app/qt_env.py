# Finds Qt's platform plugins when PyQt6's own copy is missing.
#
# On this machine PyQt6 is a pip wheel without its PyQt6-Qt6 companion, so Qt's DLLs come
# from conda (miniconda3/Library) and PyQt6 looks for plugins in a folder that does not
# exist. QApplication then fails to load a platform plugin and blocks behind an error box.
# The proper fix is `pip install PyQt6-Qt6==<PyQt6 version>`; until then, point Qt at the
# conda plugins. Call before creating a QApplication.
from __future__ import annotations

import os
import sys
from pathlib import Path


def ensure_qt_plugins() -> str | None:
    if os.environ.get("QT_PLUGIN_PATH"):
        return os.environ["QT_PLUGIN_PATH"]
    try:
        import PyQt6
    except ImportError:
        return None
    if (Path(PyQt6.__file__).parent / "Qt6" / "plugins" / "platforms").is_dir():
        return None
    for cand in (Path(sys.prefix) / "Library" / "lib" / "qt6" / "plugins",
                 Path(sys.prefix) / "Library" / "plugins"):
        if (cand / "platforms").is_dir():
            os.environ["QT_PLUGIN_PATH"] = str(cand)
            return str(cand)
    return None
