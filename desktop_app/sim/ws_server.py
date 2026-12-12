# Serves a StandModel over a WebSocket, the way the stand does (binary frames, one frame
# per message). Runs on any Qt event loop; tools/stand_sim.py wraps it in a CLI and the
# app's Settings page can start one in-process for a demo.
from __future__ import annotations

from typing import Callable

from PyQt6.QtCore import QByteArray, QObject, QTimer, pyqtSignal
from PyQt6.QtNetwork import QHostAddress
from PyQt6.QtWebSockets import QWebSocket, QWebSocketServer

from .stand_model import StandModel, wall_clock_ms


class SimServer(QObject):
    log = pyqtSignal(str)

    def __init__(self, make_model: Callable[[], StandModel], port: int = 8765,
                 host: QHostAddress | None = None, parent: QObject | None = None) -> None:
        super().__init__(parent)
        self._make_model = make_model
        self.model = make_model()
        self._server = QWebSocketServer("ARROW-Stand-Sim", QWebSocketServer.SslMode.NonSecureMode, self)
        self._sockets: dict[int, QWebSocket] = {}
        if not self._server.listen(host or QHostAddress(QHostAddress.SpecialAddress.LocalHost), port):
            raise OSError(f"could not listen on port {port}: {self._server.errorString()}")
        self._server.newConnection.connect(self._on_new_connection)
        self._timer = QTimer(self)
        self._timer.timeout.connect(self._tick)
        self._timer.start(10)

    @property
    def port(self) -> int:
        return self._server.serverPort()

    def _on_new_connection(self) -> None:
        sock = self._server.nextPendingConnection()
        try:
            cid = self.model.connect(lambda frame, s=sock: s.sendBinaryMessage(QByteArray(frame)))
        except ConnectionRefusedError:
            sock.close()
            return
        self._sockets[cid] = sock
        sock.binaryMessageReceived.connect(lambda data, c=cid: self.model.receive(c, bytes(data)))
        sock.disconnected.connect(lambda c=cid: self._on_disconnected(c))
        self.log.emit(f"client {cid} connected")

    def _on_disconnected(self, cid: int) -> None:
        sock = self._sockets.pop(cid, None)
        self.model.disconnect(cid)
        if sock is not None:
            sock.deleteLater()
        self.log.emit(f"client {cid} disconnected")

    def _tick(self) -> None:
        self.model.tick()
        if self.model.reboot_requested:
            self.log.emit("REBOOT: dropping every client and starting over")
            for sock in list(self._sockets.values()):
                sock.close()
            self.model = self._make_model()

    def close(self) -> None:
        # Unhook each socket before closing it: otherwise its disconnected signal can fire
        # while Qt destroys this object and call back into a deleted SimServer.
        self._timer.stop()
        for cid, sock in list(self._sockets.items()):
            sock.disconnected.disconnect()
            sock.binaryMessageReceived.disconnect()
            sock.close()
            self.model.disconnect(cid)
        self._sockets.clear()
        self._server.close()


__all__ = ["SimServer", "wall_clock_ms"]
