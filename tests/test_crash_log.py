"""crash_log: a console-less run (pythonw, the desktop shortcut) leaves a log and a message."""
import subprocess
import sys
import textwrap
from pathlib import Path

import pytest

import crash_log

APP = Path(__file__).resolve().parent.parent / "desktop_app"
PYTHONW = Path(sys.executable).with_name("pythonw.exe")


def test_terminal_run_is_left_alone(tmp_path):
    hook = sys.excepthook
    assert crash_log.install(tmp_path / "app.log") is None      # pytest has a stderr
    assert sys.excepthook is hook
    assert not (tmp_path / "app.log").exists()


def test_a_big_log_is_set_aside(tmp_path):
    log = tmp_path / "app.log"
    log.write_text("x" * (crash_log.MAX_BYTES + 1))

    crash_log.open_log(log).close()

    assert (tmp_path / "app.old.log").stat().st_size == crash_log.MAX_BYTES + 1
    assert log.read_text(encoding="utf-8").lstrip().startswith("===")


@pytest.mark.skipif(not PYTHONW.exists(), reason="needs pythonw.exe")
def test_pythonw_error_is_logged_shown_and_ends_the_app(tmp_path):
    # The real no-console interpreter. The message box is swapped for a file so the test
    # does not block; everything else is what the shortcut gets.
    log, shown = tmp_path / "app.log", tmp_path / "shown.txt"
    script = tmp_path / "boom.py"
    script.write_text(textwrap.dedent(f"""
        import sys
        sys.path.insert(0, {str(APP)!r})
        import crash_log
        crash_log.show_error = lambda text: open({str(shown)!r}, "w", encoding="utf-8").write(text)
        crash_log.install(__import__("pathlib").Path({str(log)!r}))
        print("hello from pythonw")
        raise RuntimeError("boom at start-up")
    """))

    done = subprocess.run([str(PYTHONW), "-I", str(script)], timeout=60)

    assert done.returncode == 1
    text = log.read_text(encoding="utf-8")
    assert "hello from pythonw" in text
    assert "RuntimeError: boom at start-up" in text and "Traceback" in text
    message = shown.read_text(encoding="utf-8")
    assert "RuntimeError: boom at start-up" in message and str(log) in message
