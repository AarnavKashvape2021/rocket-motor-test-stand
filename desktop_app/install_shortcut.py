# Puts an "ARROW Test Stand" shortcut on the Windows desktop that starts this app with no
# console window, and draws the app icon (ui/assets/arrow.ico and arrow.png) if it is missing.
#
#   cd desktop_app && python install_shortcut.py
#
# Run it with the Python that has the app's packages (PyQt6, pyqtgraph, ...): the shortcut
# uses that interpreter's pythonw.exe. Run it again after moving the repo or changing Python.
# If the shortcut ever opens nothing, the error is in ~/Documents/ARROW/app.log (see crash_log.py).
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ASSETS = HERE / "ui" / "assets"
ICON = ASSETS / "arrow.ico"
PNG = ASSETS / "arrow.png"
NAME = "ARROW Test Stand"


def make_icon() -> None:
    # The theme's colours (ui/theme.py): an arrow on the dark ground, red exhaust below.
    from PIL import Image, ImageDraw
    size = 1024
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((32, 32, size - 32, size - 32), radius=210, fill="#1E2227", outline="#454D58", width=28)
    d.polygon([(512, 150), (270, 480), (754, 480)], fill="#5B9BFF")          # arrowhead
    d.rectangle((432, 470, 592, 760), fill="#5B9BFF")                         # shaft
    d.polygon([(432, 790), (592, 790), (512, 920)], fill="#C8282F")          # exhaust
    ASSETS.mkdir(parents=True, exist_ok=True)
    img.save(ICON, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    img.resize((256, 256), Image.LANCZOS).save(PNG)


def _ps(text: object) -> str:
    return str(text).replace("'", "''")          # inside a single-quoted PowerShell string


def make_shortcut() -> Path:
    pythonw = Path(sys.executable).with_name("pythonw.exe")
    if not pythonw.exists():
        pythonw = Path(sys.executable)
    desktop = subprocess.run(["powershell", "-NoProfile", "-Command", "[Environment]::GetFolderPath('Desktop')"],
                             capture_output=True, text=True, check=True).stdout.strip()
    lnk = Path(desktop) / f"{NAME}.lnk"
    script = (f"$s = (New-Object -ComObject WScript.Shell).CreateShortcut('{_ps(lnk)}'); "
              f"$s.TargetPath = '{_ps(pythonw)}'; "
              f"$s.Arguments = '\"{_ps(HERE / 'main.py')}\"'; "
              f"$s.WorkingDirectory = '{_ps(HERE)}'; "
              f"$s.IconLocation = '{_ps(ICON)},0'; "
              f"$s.Description = 'ARROW rocket motor test stand'; "
              f"$s.Save()")
    subprocess.run(["powershell", "-NoProfile", "-Command", script], check=True)
    return lnk


def main() -> None:
    if sys.platform != "win32":
        sys.exit("Windows only: start the app with `python main.py`.")
    if not ICON.exists() or not PNG.exists():
        make_icon()
    print(f"Shortcut: {make_shortcut()}")


if __name__ == "__main__":
    main()
