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


def ensure_qt_dlls(prefix: str | Path | None = None) -> list[str]:
    """Put this conda Python's DLL folders at the front of PATH, so PyQt6 loads conda's Qt.

    Conda's PyQt6 finds Qt6Core.dll, Qt6Gui.dll ... by searching PATH. `conda activate` puts
    Library\\bin first, but the desktop shortcut starts pythonw.exe without activating, so the
    machine PATH comes first, and there KeePassXC ships its own Qt (6.11 against conda's 6.9).
    PyQt6 then dies on import with "DLL load failed: The specified procedure could not be
    found", and under pythonw nothing shows. Call before importing any PyQt6 module.
    Returns the folders it put first ([] when not a conda Python on Windows).
    """
    if sys.platform != "win32":
        return []
    prefix = Path(prefix or sys.prefix)
    if not (prefix / "Library" / "bin").is_dir():
        return []                       # not conda: pip's PyQt6 bundles and finds its own Qt
    # The DLL folders `conda activate` prepends, in its order.
    dirs = [str(d) for d in (prefix, prefix / "Library" / "mingw-w64" / "bin",
                             prefix / "Library" / "usr" / "bin", prefix / "Library" / "bin")
            if d.is_dir()]

    def norm(p: str) -> str:
        return os.path.normcase(os.path.normpath(p))

    first = {norm(d) for d in dirs}
    rest = [p for p in os.environ.get("PATH", "").split(os.pathsep) if p and norm(p) not in first]
    os.environ["PATH"] = os.pathsep.join(dirs + rest)
    return dirs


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
