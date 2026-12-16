# Crash log for runs with no console.
#
# The desktop shortcut starts the app with pythonw.exe, which has no console: a traceback has
# nowhere to go, so a failed start looks like the window never opening, and a crash like it
# vanishing. install() does nothing in a terminal. With no console it:
#   - sends print() output and tracebacks to ~/Documents/ARROW/app.log (next to the tests),
#   - dumps native crashes there too (faulthandler),
#   - on an unhandled Python error, writes the traceback, shows a message box naming the log,
#     and ends the process at once.
# Ending at once matters: with a custom excepthook PyQt6 no longer aborts on an error in a
# slot, it carries on. A half-broken app must not keep the stand link alive, so this hook
# ends the process just as PyQt's default would, and the message box runs as a separate
# process so nothing waits on it.
from __future__ import annotations

import faulthandler
import os
import subprocess
import sys
import traceback
from datetime import datetime
from pathlib import Path
from typing import TextIO

LOG_PATH = Path.home() / "Documents" / "ARROW" / "app.log"
MAX_BYTES = 1_000_000                   # past this the old log is moved to app.old.log

_log: TextIO | None = None
_log_path: Path | None = None


def install(path: Path = LOG_PATH) -> Path | None:
    """Log to `path` and report unhandled errors, if there is no console. Call first thing."""
    global _log, _log_path
    if sys.stderr is not None:
        return None                     # a terminal shows tracebacks itself
    _log, _log_path = open_log(path), path
    sys.stdout = sys.stderr = _log
    faulthandler.enable(_log)
    sys.excepthook = _excepthook
    return path


def open_log(path: Path) -> TextIO:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and path.stat().st_size > MAX_BYTES:
        path.replace(path.with_name(f"{path.stem}.old{path.suffix}"))
    log = open(path, "a", encoding="utf-8", buffering=1)
    log.write(f"\n=== {datetime.now():%Y-%m-%d %H:%M:%S}  {sys.executable} {' '.join(sys.argv)}\n")
    return log


def show_error(text: str) -> None:
    """A message box in its own process, so this one can end without waiting on it."""
    code = ("import ctypes, sys; "
            "ctypes.windll.user32.MessageBoxW(None, sys.argv[1], 'ARROW Test Stand', 0x10 | 0x10000 | 0x40000)")
    subprocess.Popen([sys.executable, "-I", "-c", code, text], close_fds=True,
                     creationflags=subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP)


def _excepthook(exc_type, exc, tb) -> None:
    try:
        traceback.print_exception(exc_type, exc, tb, file=_log)
        _log.flush()
        show_error(f"ARROW Test Stand stopped on an error:\n\n{exc_type.__name__}: {exc}\n\n"
                   f"The details are in\n{_log_path}")
    finally:
        os._exit(1)
