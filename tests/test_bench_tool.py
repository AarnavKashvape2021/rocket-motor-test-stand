# tools/bench.py, the helper for bench checks B1-B13, against the simulated stand over a
# real WebSocket, so it still works when it is needed on the bench.
import os
import sys
from pathlib import Path

import numpy as np
import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
QtWidgets = pytest.importorskip("PyQt6.QtWidgets")

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import bench  # noqa: E402
from link_harness import fast_config  # noqa: E402
from sim.stand_model import StandModel, wall_clock_ms  # noqa: E402
from sim.ws_server import SimServer  # noqa: E402

PASSPHRASE = "correct horse battery staple"           # link_harness.KEY


@pytest.fixture(scope="module")
def qapp():
    return QtWidgets.QApplication.instance() or QtWidgets.QApplication([])


@pytest.fixture
def stand(qapp):
    server = SimServer(lambda: StandModel(fast_config(), bench.derive_key(PASSPHRASE), wall_clock_ms), port=0)
    yield f"127.0.0.1:{server.port}"
    server.close()
    qapp.processEvents()


def run(host, *args):
    return bench.main(["--host", host, "--passphrase", PASSPHRASE, *args])


def test_attacks_are_all_refused_without_a_countdown(stand, capsys):
    assert run(stand, "attacks") == 0
    out = capsys.readouterr().out
    assert out.count("PASS ") == 3 and "COUNTDOWN STARTED" not in out


@pytest.mark.parametrize("countdown", [False, True])
def test_linkloss_times_the_abort(stand, capsys, countdown):
    assert run(stand, "linkloss", *(["--countdown"] if countdown else [])) == 0
    assert "LINK_LOST" in capsys.readouterr().out


def test_noise_recovers_a_known_noise_level_from_a_session_csv(tmp_path, capsys):
    rng = np.random.default_rng(3)
    scale, rows = 2.1275e-5, ["t_us,raw_counts,force_n,event"]
    for i in range(6000):
        t = (2**32 - 20_000_000 + i * 10_000) % 2**32          # the micros() clock wraps 20 s in
        raw = int(500 + 4 * i / 6000 + rng.normal(0, 40))       # 40 counts rms on a slow drift
        rows.append(f"{t},{raw},{(raw - 500) * scale:.7f},")
        if i == 100:
            rows.append(f"{t},,,KEY_ON")
    path = tmp_path / "ARROW_0001.csv"
    path.write_text("\n".join(rows) + "\n", encoding="utf-8")
    start = (2**32 - 20_000_000) / 1e6                          # windows are in stand uptime seconds
    assert bench.main(["noise", str(path), "--from", str(start + 5), "--to", str(start + 55)]) == 0
    line = [ln for ln in capsys.readouterr().out.splitlines() if ln.startswith("ARROW_0001.csv")][0]
    std_counts = float(line.split()[-2])
    assert 37 < std_counts < 43
