"""Compile and run the C++ protocol host tests with the system g++ (MinGW on Windows)."""
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
GXX = shutil.which("g++")
pytestmark = pytest.mark.skipif(GXX is None, reason="g++ not installed")


def test_firmware_protocol_host(tmp_path):
    exe = tmp_path / ("protocol_tests.exe" if sys.platform == "win32" else "protocol_tests")
    sources = sorted((ROOT / "esp32_firmware" / "src" / "protocol").glob("*.cpp"))
    sources += sorted((ROOT / "tests" / "firmware_host").glob("*.cpp"))
    cmd = [GXX, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
           "-I", str(ROOT / "esp32_firmware" / "src" / "protocol"),
           "-I", str(ROOT / "tests" / "firmware_host"),
           *map(str, sources), "-o", str(exe)]
    build = subprocess.run(cmd, capture_output=True, text=True)
    assert build.returncode == 0, build.stderr
    run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
    assert run.returncode == 0, run.stdout + run.stderr
