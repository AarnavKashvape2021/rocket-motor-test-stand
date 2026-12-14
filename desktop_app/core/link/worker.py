# LinkWorker: runs a StandClient over a QWebSocket and downloads files, on its own thread.
#
# The UI talks to it only through Qt signals and queued slots (CLAUDE.md: never touch
# widgets from the comms thread). Typical use:
#     worker = LinkWorker(); thread = QThread(); worker.moveToThread(thread)
#     thread.started.connect(worker.start); thread.start()
#     ui_signal_connect.connect(worker.connect_to)      # (address, key)
from __future__ import annotations

import time

from PyQt6.QtCore import QByteArray, QObject, QTimer, QUrl, pyqtSignal, pyqtSlot
from PyQt6.QtNetwork import QAbstractSocket
from PyQt6.QtWebSockets import QWebSocket

from ..protocol_v3 import defs
from .client import StandClient
from .files import FileFetcher

RECONNECT_MS = (500, 1000, 2000, 4000)


def stand_url(address: str) -> str:
    # "192.168.4.1" -> ws://192.168.4.1/ws ; "127.0.0.1:8765" -> ws://127.0.0.1:8765/ws
    address = address.strip()
    if address.startswith(("ws://", "wss://")):
        return address
    return f"ws://{address}/ws"


class LinkWorker(QObject):
    linkChanged = pyqtSignal(bool, str)          # up, reason
    hello = pyqtSignal(dict)
    status = pyqtSignal(dict)
    standEvent = pyqtSignal(dict)
    initStep = pyqtSignal(dict)
    ack = pyqtSignal(dict)
    roleChanged = pyqtSignal(bool)
    quietChanged = pyqtSignal(bool)
    fileInfo = pyqtSignal(dict)
    transferProgress = pyqtSignal(int, int, float)    # kind, number, 0..1
    transferDone = pyqtSignal(dict)                   # kind, number, data, verified, crc32
    transferFailed = pyqtSignal(int, int, str)

    def __init__(self) -> None:
        super().__init__()
        self._ws: QWebSocket | None = None
        self._client: StandClient | None = None
        self._timer: QTimer | None = None
        self._url = ""
        self._key: bytes | None = None
        self._want_connected = False
        self._retry = 0
        self._next_retry_ms = 0
        self._fetches: list[FileFetcher] = []
        self.auto_download = True

    @staticmethod
    def _now() -> int:
        return int(time.monotonic() * 1000)

    @pyqtSlot()
    def start(self) -> None:
        # Create the socket and timer here, so they live on the worker's thread.
        self._ws = QWebSocket()
        self._ws.connected.connect(self._on_connected)
        self._ws.disconnected.connect(self._on_disconnected)
        self._ws.binaryMessageReceived.connect(self._on_message)
        self._client = StandClient(self._send, self._now, listener=self._on_client)
        self._timer = QTimer(self)
        self._timer.timeout.connect(self._tick)
        self._timer.start(50)

    # -- connection --------------------------------------------------------------

    @pyqtSlot(str, object)
    def connect_to(self, address: str, key: object) -> None:
        self._url = stand_url(address)
        self._key = key if isinstance(key, (bytes, bytearray)) and len(key) == defs.KDF_DKLEN else None
        self._client.key = self._key
        self._want_connected = True
        self._retry = 0
        self._open()

    @pyqtSlot()
    def disconnect_from(self) -> None:
        self._want_connected = False
        if self._client.controller and self._client.state in (defs.State.IDLE, defs.State.FAULT):
            self._client.release()
        self._ws.close()

    def _open(self) -> None:
        self._ws.abort()
        self._ws.open(QUrl(self._url))

    def _on_connected(self) -> None:
        self._retry = 0
        self._client.connection_opened()
        for f in self._fetches:
            f.restart_inflight()

    def _on_disconnected(self) -> None:
        self._client.connection_closed("closed")
        if self._want_connected:
            delay = RECONNECT_MS[min(self._retry, len(RECONNECT_MS) - 1)]
            self._retry += 1
            self._next_retry_ms = self._now() + delay

    def _send(self, frame: bytes) -> None:
        self._ws.sendBinaryMessage(QByteArray(frame))

    def _on_message(self, data: QByteArray) -> None:
        self._client.feed(bytes(data))

    # -- client events -> signals ---------------------------------------------------

    def _on_client(self, kind: str, data: dict) -> None:
        if kind == "link":
            self.linkChanged.emit(data["up"], data["reason"])
            if not data["up"] and data["reason"] == "silent" and self._want_connected:
                self._ws.abort()                          # force a clean reconnect
        elif kind == "hello":
            self.hello.emit(data)
        elif kind == "status":
            self.status.emit(data)
        elif kind == "event":
            self.standEvent.emit(data)
        elif kind == "init_step":
            self.initStep.emit(data)
        elif kind == "ack":
            self.ack.emit(data)
        elif kind == "role":
            self.roleChanged.emit(data["controller"])
            if data["controller"]:
                now = time.time()
                self._client.set_time(int(now), int((now % 1) * 1000))
        elif kind == "quiet":
            self.quietChanged.emit(data["on"])
        elif kind == "file_info":
            self.fileInfo.emit(data)
            if self.auto_download and data["purpose"] == defs.FilePurpose.READY:
                self.fetch_file(data["kind"], data["number"], data["size"], data["crc32"])
        elif kind == "file_chunk":
            for f in self._fetches:
                if (f.kind, f.number) == (data["kind"], data["number"]):
                    if f.on_chunk(data["offset"], data["data"]):
                        self.transferProgress.emit(f.kind, f.number, f.progress)
                    break

    # -- commands from the UI ----------------------------------------------------------

    @pyqtSlot(str, object)
    def command(self, name: str, args: object) -> None:
        # name is a StandClient method: claim, request_arm, fire, abort, tare, set_calib,
        # retry_init, reboot, file_list, get_status, release.
        args = args if isinstance(args, dict) else {}
        try:
            getattr(self._client, name)(**args)
        except RuntimeError as exc:
            self.ack.emit({"command": name.upper(), "seq": -1, "result": "LOCAL_ERROR",
                           "detail": 0, "message": str(exc)})

    @pyqtSlot(int, int, object, object)          # object: a CRC-32 does not fit a signed C int
    def fetch_file(self, kind: int, number: int, size: int, crc32: int) -> None:
        if any((f.kind, f.number) == (kind, number) for f in self._fetches):
            return
        self._fetches.append(FileFetcher(kind, number, size, crc32))
        self.transferProgress.emit(kind, number, 0.0)

    @pyqtSlot(bool)
    def set_auto_download(self, on: bool) -> None:
        self.auto_download = on

    # -- timer -----------------------------------------------------------------------

    def _tick(self) -> None:
        now = self._now()
        if (self._want_connected and not self._client.connected
                and self._ws.state() == QAbstractSocket.SocketState.UnconnectedState):
            if not self._next_retry_ms:                    # a failed attempt: back off
                self._next_retry_ms = now + RECONNECT_MS[min(self._retry, len(RECONNECT_MS) - 1)]
                self._retry += 1
            elif now >= self._next_retry_ms:
                self._next_retry_ms = 0
                self._open()
        self._client.tick()
        if not self._client.connected or self._client.quiet:
            return
        for f in list(self._fetches):
            if f.done:
                self._fetches.remove(f)
                self.transferDone.emit({"kind": f.kind, "number": f.number, "data": f.data(),
                                        "verified": f.verified(), "crc32": f.crc32})
                continue
            if f.failed:
                self._fetches.remove(f)
                self.transferFailed.emit(f.kind, f.number, "no answer from the stand")
                continue
            for off, n in f.next_requests(now):
                self._client.file_read(f.kind, f.number, off, n)
            break                                          # one file at a time
