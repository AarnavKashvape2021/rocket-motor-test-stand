"""qt_env.ensure_qt_dlls: the app's own conda Qt wins over other Qt copies on PATH."""
import os
import sys

import pytest

from qt_env import ensure_qt_dlls

pytestmark = pytest.mark.skipif(sys.platform != "win32", reason="Windows DLL search only")


def _conda_prefix(tmp_path):
    prefix = tmp_path / "conda"
    for sub in ("Library/bin", "Library/mingw-w64/bin", "Library/usr/bin"):
        (prefix / sub).mkdir(parents=True)
    return prefix


def test_conda_dirs_go_ahead_of_another_qt_on_path(tmp_path, monkeypatch):
    # The desktop shortcut starts pythonw without `conda activate`, so the machine PATH
    # (with KeePassXC's own Qt6Gui.dll) comes before conda's Library\bin.
    prefix = _conda_prefix(tmp_path)
    other_qt = str(tmp_path / "KeePassXC")
    monkeypatch.setenv("PATH", os.pathsep.join([other_qt, r"C:\Windows\system32", str(prefix / "Library" / "bin")]))

    added = ensure_qt_dlls(prefix)

    parts = os.environ["PATH"].split(os.pathsep)
    library_bin = str(prefix / "Library" / "bin")
    assert library_bin in added
    assert parts.index(library_bin) < parts.index(other_qt)
    assert parts.count(library_bin) == 1          # moved to the front, not duplicated
    assert r"C:\Windows\system32" in parts         # the rest of PATH is kept


def test_running_twice_leaves_path_unchanged(tmp_path, monkeypatch):
    prefix = _conda_prefix(tmp_path)
    monkeypatch.setenv("PATH", r"C:\Windows\system32")

    ensure_qt_dlls(prefix)
    once = os.environ["PATH"]
    ensure_qt_dlls(prefix)

    assert os.environ["PATH"] == once


def test_not_a_conda_python_is_left_alone(tmp_path, monkeypatch):
    monkeypatch.setenv("PATH", r"C:\Windows\system32")

    assert ensure_qt_dlls(tmp_path) == []
    assert os.environ["PATH"] == r"C:\Windows\system32"
