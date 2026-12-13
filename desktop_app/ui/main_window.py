# Main window: dark sidebar, a stage whose ground colour follows the stand state, and five
# pages (Stand, Arm & Fire, Results, Calibration, Settings). The LinkWorker runs on its own
# thread; everything reaches the widgets through queued Qt signals (CLAUDE.md rule).
from __future__ import annotations

import time
from pathlib import Path

from PyQt6.QtCore import QThread, QTimer, QUrl, QVariantAnimation, Qt, pyqtSignal
from PyQt6.QtGui import QColor, QDesktopServices, QKeySequence, QPainter, QShortcut
from PyQt6.QtWidgets import (QApplication, QFrame, QHBoxLayout, QMainWindow, QMessageBox,
                             QPushButton, QScrollArea, QStackedWidget, QVBoxLayout, QWidget)

from core.captures import CaptureStore, save_log
from core.link.worker import LinkWorker
from core.protocol_v3 import defs
from core.protocol_v3.fields import file_name
from core.stand_view import TINT, TONE, StandView
from . import theme
from .pages.arm_fire import ArmFirePage
from .pages.calibration import CalibrationPage
from .pages.results import ResultsPage
from .pages.settings import Settings, SettingsPage
from .pages.stand import StandPage
from .widgets import Pill, label

S = defs.State
PAGES = [("stand", "Stand", "Live status from the stand, refreshed every second"),
         ("arm", "Arm && Fire", "The stand runs the countdown. Any failed check aborts it by itself."),
         ("results", "Results", "Captures from the stand, analysed and saved on this laptop"),
         ("calibration", "Calibration", "Turns load-cell counts into newtons, saved on the stand"),
         ("settings", "Settings", "Stored on this laptop")]
LIVE = (S.ARMED, S.COUNTDOWN, S.WARNING, S.FIRING)


class Stage(QWidget):
    # Paints the ground colour itself, so fading it never restyles the widgets on top.
    def __init__(self) -> None:
        super().__init__()
        self.color = QColor(theme.GROUND)

    def paintEvent(self, _event) -> None:
        QPainter(self).fillRect(self.rect(), self.color)


class MainWindow(QMainWindow):
    sigConnect = pyqtSignal(str, object)
    sigDisconnect = pyqtSignal()
    sigCommand = pyqtSignal(str, object)
    # kind, number, size, crc32. size and crc32 are Python ints (object): a PyQt int is a signed
    # 32-bit C int, so a CRC-32 at or above 0x80000000 went negative, never verified, and was
    # downloaded again forever.
    sigFetch = pyqtSignal(int, int, object, object)
    sigAutoDownload = pyqtSignal(bool)

    def __init__(self, start_link: bool = True) -> None:
        super().__init__()
        self.setWindowTitle("ARROW Motor Test Stand")
        self.resize(1440, 900)
        self.settings = Settings()
        self.view = StandView()
        self.store = CaptureStore(Path(self.settings.get("folder")))
        self.saved: set[tuple[int, int]] = set()
        self._listing: list[dict] = []
        self._ready: dict[int, dict[int, dict]] = {}
        self._want_latest = False
        self._want_csv: int | None = None        # the session whose log the next listing should fetch
        self._crc_retries: dict[tuple[int, int], int] = {}
        self._beeped = -1
        self._sim = None

        central = QWidget()
        lay = QHBoxLayout(central)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(0)
        lay.addWidget(self._sidebar())
        self.stage = Stage()
        lay.addWidget(self.stage, 1)
        self.setCentralWidget(central)
        self._build_stage()
        self._tint = QVariantAnimation(self)
        self._tint.setDuration(600)
        self._tint.valueChanged.connect(self._paint_tint)

        self.worker = LinkWorker()
        self.thread_ = QThread(self)
        self.worker.moveToThread(self.thread_)
        self.thread_.started.connect(self.worker.start)
        self._wire_worker()
        if start_link:
            self.thread_.start()
            if self.settings.get("auto_connect") and self.settings.key():
                QTimer.singleShot(300, self.connect_stand)
        for keyseq in (Qt.Key.Key_Escape, Qt.Key.Key_Space):
            sc = QShortcut(QKeySequence(keyseq), self)
            sc.setContext(Qt.ShortcutContext.ApplicationShortcut)
            sc.activated.connect(self._hotkey_abort)
        self._refresh_timer = QTimer(self)
        self._refresh_timer.timeout.connect(self.refresh)
        self._refresh_timer.start(200)
        self.go("stand")

    # -- layout ------------------------------------------------------------------

    def _sidebar(self) -> QFrame:
        side = QFrame()
        side.setObjectName("sidebar")
        side.setFixedWidth(232)
        lay = QVBoxLayout(side)
        lay.setContentsMargins(14, 22, 14, 18)
        lay.setSpacing(4)
        brand = QHBoxLayout()
        arrow = label("➚", "")
        arrow.setStyleSheet(f"color:{theme.BLUE_LINE}; font-size:20pt;")
        col = QVBoxLayout()
        col.setSpacing(0)
        col.addWidget(label("ARROW", "brand"))
        col.addWidget(label("Motor test stand", "brandSub"))
        brand.addWidget(arrow)
        brand.addLayout(col, 1)
        lay.addLayout(brand)
        lay.addSpacing(18)
        self.nav: dict[str, QPushButton] = {}
        icons = {"stand": "◔", "arm": "▲", "results": "∿", "calibration": "⚖", "settings": "⚙"}
        for key, name, _ in PAGES:
            b = QPushButton(f"{icons[key]}   {name}")
            b.setObjectName("nav")
            b.setCheckable(True)
            b.clicked.connect(lambda _=False, k=key: self.go(k))
            lay.addWidget(b)
            self.nav[key] = b
        lay.addStretch(1)
        box = QFrame()
        box.setObjectName("standBox")
        bl = QVBoxLayout(box)
        bl.setContentsMargins(14, 12, 14, 12)
        self.side_status = label("Not connected", "brandSub")
        self.side_name = label("ARROW-Stand", "")
        self.side_addr = label(self.settings.get("address"), "brandSub")
        self.side_btn = QPushButton("Connect")
        self.side_btn.clicked.connect(self._toggle_connection)
        for w in (self.side_status, self.side_name, self.side_addr, self.side_btn):
            bl.addWidget(w)
        lay.addWidget(box)
        return side

    def _build_stage(self) -> None:
        lay = QVBoxLayout(self.stage)
        lay.setContentsMargins(28, 22, 28, 0)
        lay.setSpacing(18)
        head = QHBoxLayout()
        titles = QVBoxLayout()
        self.title = label("", "h1")
        self.subtitle = label("", "muted")
        titles.addWidget(self.title)
        titles.addWidget(self.subtitle)
        head.addLayout(titles, 1)
        self.pill_link, self.pill_role, self.pill_state = Pill(), Pill(), Pill()
        for p in (self.pill_link, self.pill_role, self.pill_state):
            head.addWidget(p, 0, Qt.AlignmentFlag.AlignBottom)
        lay.addLayout(head)
        self.stack = QStackedWidget()
        lay.addWidget(self.stack, 1)
        self.page_stand = StandPage()
        self.page_arm = ArmFirePage()
        self.page_results = ResultsPage()
        self.page_cal = CalibrationPage()
        self.page_settings = SettingsPage(self.settings)
        self.pages = {"stand": self.page_stand, "arm": self.page_arm, "results": self.page_results,
                      "calibration": self.page_cal, "settings": self.page_settings}
        for key, _, _ in PAGES:
            scroll = QScrollArea()
            scroll.setWidgetResizable(True)
            scroll.setFrameShape(QFrame.Shape.NoFrame)
            holder = QWidget()
            hl = QVBoxLayout(holder)
            hl.setContentsMargins(0, 0, 4, 28)
            hl.addWidget(self.pages[key])
            scroll.setWidget(holder)
            self.stack.addWidget(scroll)
        for page in self.pages.values():
            page.command.connect(self._route_command)
            if hasattr(page, "navigate"):
                page.navigate.connect(self.go)
        self.page_results.fetch.connect(self.sigFetch)
        self.page_results.download_latest.connect(self._download_latest)
        self.page_results.open_folder.connect(self._open_folder)
        self.page_settings.connect_requested.connect(self.connect_stand)
        self.page_settings.disconnect_requested.connect(self.sigDisconnect)
        self.page_settings.simulator_requested.connect(self._start_simulator)
        self.page_settings.changed.connect(self._setting_changed)
        self.page_stand.unit = self.settings.get("units")
        self.page_arm.fire_btn.hold_ms = self.settings.get("hold_ms")

    def go(self, key: str) -> None:
        idx = [p[0] for p in PAGES].index(key)
        self.stack.setCurrentIndex(idx)
        for k, b in self.nav.items():
            b.setChecked(k == key)
        self.title.setText(PAGES[idx][1].replace("&&", "&"))
        self.subtitle.setText(PAGES[idx][2])
        self.refresh()

    # -- link --------------------------------------------------------------------

    def _wire_worker(self) -> None:
        w, v = self.worker, self.view
        self.sigConnect.connect(w.connect_to)
        self.sigDisconnect.connect(w.disconnect_from)
        self.sigCommand.connect(w.command)
        self.sigFetch.connect(w.fetch_file)
        self.sigAutoDownload.connect(w.set_auto_download)
        w.linkChanged.connect(lambda up, why: v.on_link(up, why))
        w.hello.connect(v.on_hello)
        w.status.connect(v.on_status)
        w.standEvent.connect(v.on_event)
        w.initStep.connect(v.on_init_step)
        w.ack.connect(v.on_ack)
        w.roleChanged.connect(v.on_role)
        w.quietChanged.connect(v.on_quiet)
        w.fileInfo.connect(self._on_file_info)
        w.transferProgress.connect(self._on_progress)
        w.transferDone.connect(self._on_transfer_done)
        w.transferFailed.connect(self._on_transfer_failed)
        self.sigAutoDownload.emit(bool(self.settings.get("auto_download")))

    def connect_stand(self) -> None:
        key = self.settings.key()
        if key is None:
            self.go("settings")
            QMessageBox.information(self, "Control key needed",
                                    "Enter the stand's control passphrase in Settings first. Without it "
                                    "the app can watch the stand but not control it.")
        self.side_addr.setText(self.settings.get("address"))
        self.sigConnect.emit(self.settings.get("address"), key)

    def _toggle_connection(self) -> None:
        if self.view.link_up:
            if self.view.state in LIVE:
                return                                   # never walk away from a live stand
            self.sigDisconnect.emit()
        else:
            self.connect_stand()

    def _start_simulator(self) -> None:
        from sim.stand_model import SimConfig, StandModel, wall_clock_ms
        from sim.ws_server import SimServer
        key = self.settings.key()
        if key is None:
            QMessageBox.information(self, "Simulator", "Save a control key first; the simulated stand "
                                                       "uses the same one.")
            return
        if self._sim is None:
            try:
                self._sim = SimServer(lambda: StandModel(SimConfig(countdown_s=10, capture_s=6, postburn_s=8),
                                                         key, wall_clock_ms), port=8765)
            except OSError as exc:
                QMessageBox.warning(self, "Simulator", str(exc))
                return
        self.settings.set("address", "127.0.0.1:8765")
        self.page_settings.address.setText("127.0.0.1:8765")
        self.connect_stand()

    def _route_command(self, name: str, args: object) -> None:
        if name == "open_saved":
            try:
                self._show_capture(self.store.open_folder(Path(args["folder"])))
            except (OSError, ValueError) as exc:
                QMessageBox.warning(self, "Open test", str(exc))
            return
        if name == "request_arm" and self.settings.get("weak_warn") and self.view.status \
                and self.view.status["rssi_neg_dbm"] > 75:
            ok = QMessageBox.question(self, "Weak link", "The link to the stand is weak. If it drops "
                                      "while armed the stand aborts. Arm anyway?")
            if ok != QMessageBox.StandardButton.Yes:
                return
        if name == "file_list":
            self._listing = []
        self.sigCommand.emit(name, args)

    def _hotkey_abort(self) -> None:
        if self.view.link_up and (self.view.state in LIVE or self.view.quiet):
            self.sigCommand.emit("abort", {})
            self.view.log("cmd", "ABORT sent", "Keyboard")

    # -- files -------------------------------------------------------------------

    def _on_file_info(self, d: dict) -> None:
        if d["purpose"] == defs.FilePurpose.READY:
            self._ready.setdefault(d["number"], {})[d["kind"]] = d
            return
        if d["index"] == 0:
            self._listing = []
        self._listing.append(d)
        if d["index"] + 1 >= d["total"]:
            self.page_results.set_listing(self._listing, self.saved)
            if self._want_latest:
                self._want_latest = False
                self._fetch_latest_from(self._listing)
            if self._want_csv is not None:
                session, self._want_csv = self._want_csv, None
                self._fetch_csv_from(self._listing, session)

    def _download_latest(self) -> None:
        # The latest fire only (never every file on the card): shown on the Results page as
        # soon as its .bin and .json are in, or at once if they are already on this laptop.
        self.page_results.show_waiting()
        if self._ready:
            n = max(self._ready)
            self._get_fire(n, list(self._ready[n].values()))
        else:
            self._want_latest = True
            self._route_command("file_list", {})

    def _fetch_latest_from(self, items: list[dict]) -> None:
        bursts = [it for it in items if it["kind"] in (defs.FileKind.BURST_BIN, defs.FileKind.BURST_JSON)]
        if not bursts:
            self.page_results.show_no_capture()
            self.view.log("warn", "No capture on the stand yet", "")
            return
        n = max(it["number"] for it in bursts)
        self._get_fire(n, [it for it in bursts if it["number"] == n])

    def _get_fire(self, number: int, files: list[dict]) -> None:
        bin_info = next((f for f in files if f["kind"] == defs.FileKind.BURST_BIN), None)
        folder = self.store.find(number, bin_info["size"], bin_info["crc32"]) if bin_info else None
        if folder is not None:
            try:
                cap = self.store.open_folder(folder, verified=True if bin_info["crc32"] else None)
            except (OSError, ValueError):
                cap = None                               # unreadable copy: download it again
            if cap is not None:
                self.saved.update({(defs.FileKind.BURST_BIN, number), (defs.FileKind.BURST_JSON, number)})
                self._show_capture(cap)
                self.view.log("ok", f"Capture BURST_{number:04d} is already on this laptop", str(folder))
                self._fetch_session_csv(cap)
                return
        for f in files:
            self.sigFetch.emit(f["kind"], f["number"], f["size"], f["crc32"])

    def _fetch_session_csv(self, cap) -> None:
        # "Also download the session log": only the log of this fire's session, into its folder.
        session = cap.meta.get("session")
        if not self.settings.get("csv_too") or session is None:
            return
        if (cap.folder / file_name(defs.FileKind.SESSION_CSV, session)).exists():
            return
        self.store.expect_session_csv(session, cap.folder)
        if any(it["kind"] == defs.FileKind.SESSION_CSV and it["number"] == session for it in self._listing):
            self._fetch_csv_from(self._listing, session)
        else:
            self._want_csv = session
            self._route_command("file_list", {})

    def _fetch_csv_from(self, items: list[dict], session: int) -> None:
        for it in items:
            if it["kind"] == defs.FileKind.SESSION_CSV and it["number"] == session:
                self.sigFetch.emit(it["kind"], it["number"], it["size"], it["crc32"])
                return
        self.view.log("warn", f"{file_name(defs.FileKind.SESSION_CSV, session)} is not on the stand", "")

    def _on_progress(self, kind: int, number: int, progress: float) -> None:
        self.view.transfer = (kind, number, progress)
        self.page_results.set_transfer(kind, number, progress)

    def _on_transfer_failed(self, kind: int, number: int, why: str) -> None:
        self.view.transfer = None
        self.page_results.transfer_failed(kind, number, why)
        self.view.log("bad", "Download stopped", why)

    def _on_transfer_done(self, d: dict) -> None:
        self.view.transfer = None
        key = (d["kind"], d["number"])
        self.saved.add(key)
        if d["verified"] is False:
            # One more try, then keep it marked unverified: a file that is damaged on the card
            # fails every time, and an endless retry keeps the stand busy (ARM waits for it).
            if self._crc_retries.get(key, 0) < 1:
                self._crc_retries[key] = self._crc_retries.get(key, 0) + 1
                self.view.log("bad", "Capture failed its CRC check", "Downloading it again")
                self.saved.discard(key)
                self.sigFetch.emit(d["kind"], d["number"], len(d["data"]), d["crc32"])
                return
            self.view.log("bad", f"{file_name(*key)} failed its CRC check twice",
                          "Kept, marked unverified: the copy on the card may be damaged")
        self._crc_retries.pop(key, None)
        cap = self.store.add_file(d["kind"], d["number"], d["data"], d["verified"])
        if cap is None:
            return
        self._show_capture(cap)
        lines = [f"{a.time}  {a.title}  {a.detail}" for a in reversed(self.view.activity)]
        save_log(cap.folder, lines)
        self.view.log("ok", f"Capture BURST_{cap.number:04d} saved", str(cap.folder))
        self._fetch_session_csv(cap)
        if self.settings.get("auto_open"):
            self.go("results")

    def _show_capture(self, cap) -> None:
        self.view.last_capture = (cap.number, cap.verified)
        self.view.verified_until = time.time() + 8 if cap.verified else 0
        self.page_results.show_capture(cap)

    def _open_folder(self, folder) -> None:
        target = folder or self.store.root
        Path(target).mkdir(parents=True, exist_ok=True)
        QDesktopServices.openUrl(QUrl.fromLocalFile(str(target)))

    def _setting_changed(self, key: str, value) -> None:
        if key == "auto_download":
            self.sigAutoDownload.emit(bool(value))
        elif key == "units":
            self.page_stand.unit = value
        elif key == "hold_ms":
            self.page_arm.fire_btn.hold_ms = int(value)
        elif key == "folder":
            self.store.root = Path(value)
        elif key == "control_key" and self.view.link_up:
            self.connect_stand()

    # -- refresh -------------------------------------------------------------------

    def refresh(self) -> None:
        v = self.view
        current = [p[0] for p in PAGES][self.stack.currentIndex()]
        self.pages[current].refresh(v) if hasattr(self.pages[current], "refresh") else None
        if current != "arm" and (v.state in LIVE or v.quiet):
            self.page_arm.refresh(v)                     # keep the hold button state current
        self._header(v)
        self._side(v)
        self._apply_tint(v)
        self._countdown_beep(v)

    def _header(self, v: StandView) -> None:
        if v.quiet:
            self.pill_link.set("Radio silent, as expected", "#434A55", theme.SOFT, "#8795A5")
        elif v.link_up:
            rssi = (v.status or {}).get("rssi_neg_dbm", 0)
            rtt = f" · ≤{v.rtt_ms} ms" if v.rtt_ms and v.rtt_ms < 5000 else ""
            bg, fg, dot = TONE["warn" if rssi > 75 else "ok"]
            self.pill_link.set(f"Link {'weak' if rssi > 75 else 'good'} · −{rssi} dBm{rtt}", bg, fg, dot)
        else:
            self.pill_link.set(f"No link · {v.link_reason}", *TONE["off"])
        self.pill_role.setVisible(v.link_up)
        if v.controller:
            self.pill_role.set("You are in control", *TONE["info"][:2])
        else:
            self.pill_role.set("Watching only", *TONE["off"][:2])
        name, _ = v.state_text()
        tone = {"IDLE": "ok", "FAULT": "bad", "WARNING": "bad", "FIRING": "bad", "ARMED": "warn",
                "COUNTDOWN": "warn", "POSTBURN": "info", "STARTING": "info"}.get(name, "off")
        bg, fg, dot = TONE[tone]
        self.pill_state.set(f"{name} · SAFE" if name == "IDLE" else name, bg, fg, dot)

    def _side(self, v: StandView) -> None:
        self.side_status.setText("Connected to" if v.link_up else "Not connected")
        live = v.link_up and (v.state in LIVE or v.quiet)
        self.side_btn.setText("Disconnect" if v.link_up else "Connect")
        self.side_btn.setEnabled(not live)
        self.side_btn.setToolTip("Disconnect is locked while the stand is armed" if live else "")

    def _apply_tint(self, v: StandView) -> None:
        target = QColor(TINT[v.tint_key()] if self.settings.get("tint") else theme.GROUND)
        end = self._tint.endValue()
        if end is not None and QColor(end) == target:
            return
        self._tint.stop()
        self._tint.setStartValue(QColor(self.stage.color))
        self._tint.setEndValue(target)
        self._tint.start()

    def _paint_tint(self, color) -> None:
        self.stage.color = QColor(color)
        self.stage.update()

    def _countdown_beep(self, v: StandView) -> None:
        if not self.settings.get("sounds") or v.state not in (S.COUNTDOWN, S.WARNING):
            self._beeped = -1
            return
        sec = int(v.remaining_s())
        if sec <= 5 and sec != self._beeped:
            self._beeped = sec
            QApplication.beep()

    def closeEvent(self, event) -> None:
        if self.view.link_up and (self.view.state in LIVE or self.view.quiet):
            ok = QMessageBox.question(self, "The stand is live",
                                      "Closing the app drops the link, and an armed stand aborts when the "
                                      "link is lost. Close anyway?")
            if ok != QMessageBox.StandardButton.Yes:
                event.ignore()
                return
        self.sigDisconnect.emit()
        self.thread_.quit()
        self.thread_.wait(2000)
        if self._sim is not None:
            self._sim.close()
        super().closeEvent(event)
