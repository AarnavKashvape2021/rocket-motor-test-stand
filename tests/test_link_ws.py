# The real transport: LinkWorker (QWebSocket) against SimServer (QWebSocketServer) on
# localhost. Same fast simulator settings as test_link_sim.py; wall clock, real sockets.
import time

import pytest

QtCore = pytest.importorskip("PyQt6.QtCore")
pytest.importorskip("PyQt6.QtWebSockets")

from core.link.worker import LinkWorker, stand_url  # noqa: E402
from core.protocol_v3 import defs  # noqa: E402
from link_harness import KEY, fast_config  # noqa: E402
from sim.stand_model import StandModel, wall_clock_ms  # noqa: E402
from sim.ws_server import SimServer  # noqa: E402


@pytest.fixture(scope="module")
def app():
    return QtCore.QCoreApplication.instance() or QtCore.QCoreApplication([])


def wait_for(app, cond, timeout_s=20.0):
    end = time.monotonic() + timeout_s
    while not cond():
        if time.monotonic() > end:
            raise AssertionError("timed out")
        app.processEvents(QtCore.QEventLoop.ProcessEventsFlag.AllEvents, 20)
        time.sleep(0.005)


def test_stand_url():
    assert stand_url("192.168.4.1") == "ws://192.168.4.1/ws"
    assert stand_url("127.0.0.1:8765") == "ws://127.0.0.1:8765/ws"


def test_worker_boots_arms_fires_and_downloads_over_a_websocket(app):
    server = SimServer(lambda: StandModel(fast_config(countdown_s=3, warn_s=1, capture_s=2,
                                                      postburn_s=1), KEY, wall_clock_ms), port=0)
    worker = LinkWorker()
    worker.start()
    got = {"status": [], "init": [], "done": [], "quiet": []}
    worker.status.connect(lambda d: got["status"].append(d))
    worker.initStep.connect(lambda d: got["init"].append(d))
    worker.transferDone.connect(lambda d: got["done"].append(d))
    worker.quietChanged.connect(lambda on: got["quiet"].append(on))
    try:
        worker.connect_to(f"127.0.0.1:{server.port}", KEY)
        wait_for(app, lambda: server.model.state == defs.State.IDLE)
        wait_for(app, lambda: len(got["init"]) == 7)       # the last step is still in flight
        worker.command("request_arm", {"window_s": 60})
        wait_for(app, lambda: worker._client.session_nonce is not None)   # ARM ACK received
        worker.command("fire", {})
        wait_for(app, lambda: len(got["done"]) == 2, timeout_s=30)
        assert got["quiet"][:2] == [True, False]
        assert all(d["verified"] for d in got["done"])
        bin_file = next(d for d in got["done"] if d["kind"] == defs.FileKind.BURST_BIN)
        assert bin_file["data"] == server.model.files[(defs.FileKind.BURST_BIN, 1)]
    finally:
        worker.disconnect_from()
        server.close()
        app.processEvents()
