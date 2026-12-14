# Settings, stored on this laptop with QSettings. The control passphrase is turned into the
# key once (PBKDF2) and only the key is kept, in the user's app-config store, never the repo.
from __future__ import annotations

import hashlib

from PyQt6.QtCore import QSettings, pyqtSignal
from PyQt6.QtWidgets import (QButtonGroup, QComboBox, QFileDialog, QGridLayout, QHBoxLayout,
                             QLineEdit, QPushButton, QRadioButton, QVBoxLayout, QWidget)

from core.captures import default_root
from core.protocol_v3.crypto import derive_key
from ..widgets import Card, Toggle, label

DEFAULTS = {"address": "192.168.4.1", "auto_connect": True, "auto_download": True, "auto_open": True,
            "csv_too": False, "sounds": True, "weak_warn": True, "tint": True, "raw_log": False,
            "units": "N", "hold_ms": 1500, "folder": str(default_root())}


class Settings:
    def __init__(self) -> None:
        # An .ini in the user's app-config folder (%APPDATA%/ARROW/TestStand.ini on Windows).
        self._q = QSettings(QSettings.Format.IniFormat, QSettings.Scope.UserScope, "ARROW", "TestStand")

    def get(self, key: str):
        val = self._q.value(key, DEFAULTS.get(key))
        if isinstance(DEFAULTS.get(key), bool):
            return val in (True, "true", "1", 1)
        if isinstance(DEFAULTS.get(key), int):
            return int(val)
        return val

    def set(self, key: str, value) -> None:
        self._q.setValue(key, value)

    def key(self) -> bytes | None:
        hexkey = self._q.value("control_key", "")
        return bytes.fromhex(hexkey) if hexkey else None

    def set_key(self, key: bytes | None) -> None:
        self._q.setValue("control_key", key.hex() if key else "")


def fingerprint(key: bytes | None) -> str:
    return hashlib.sha256(key).hexdigest()[:8].upper() if key else "no key"


class SettingsPage(QWidget):
    command = pyqtSignal(str, object)
    changed = pyqtSignal(str, object)        # setting key, new value
    connect_requested = pyqtSignal()
    disconnect_requested = pyqtSignal()
    simulator_requested = pyqtSignal()

    def __init__(self, settings: Settings) -> None:
        super().__init__()
        self.s = settings
        grid = QGridLayout(self)
        grid.setContentsMargins(0, 0, 0, 0)
        grid.setSpacing(20)
        cards = [self._connection(), self._key_card(), self._files(), self._firing(),
                 self._display(), self._stand()]
        for i, c in enumerate(cards):
            grid.addWidget(c, i // 2, i % 2)
        grid.setRowStretch(3, 1)

    def _toggle_row(self, card: Card, key: str, title: str, hint: str, locked: bool = False) -> Toggle:
        row = QHBoxLayout()
        col = QVBoxLayout()
        col.addWidget(label(title, ""))
        col.addWidget(label(hint, "caption", wrap=True))
        row.addLayout(col, 1)
        t = Toggle(True if locked else self.s.get(key), locked)
        t.setAccessibleName(title)
        if not locked:
            t.toggled.connect(lambda on, k=key: (self.s.set(k, on), self.changed.emit(k, on)))
        row.addWidget(t)
        card.body.addLayout(row)
        return t

    def _connection(self) -> Card:
        c = Card("Connection")
        row = QHBoxLayout()
        self.address = QLineEdit(self.s.get("address"))
        self.address.setAccessibleName("Stand address")
        self.address.editingFinished.connect(lambda: self.s.set("address", self.address.text().strip()))
        connect = QPushButton("Connect")
        connect.setObjectName("primary")
        connect.clicked.connect(lambda: (self.s.set("address", self.address.text().strip()),
                                         self.connect_requested.emit()))
        disconnect = QPushButton("Disconnect")
        disconnect.clicked.connect(self.disconnect_requested.emit)
        row.addWidget(self.address, 1)
        row.addWidget(connect)
        row.addWidget(disconnect)
        c.body.addWidget(label("Stand address (the stand's own WiFi network is 192.168.4.1)", "caption"))
        c.body.addLayout(row)
        kinds = QHBoxLayout()
        wifi, bt = QRadioButton("WiFi"), QRadioButton("Bluetooth (later)")
        wifi.setChecked(True)
        bt.setEnabled(False)
        group = QButtonGroup(c)
        group.addButton(wifi)
        group.addButton(bt)
        kinds.addWidget(wifi)
        kinds.addWidget(bt)
        kinds.addStretch(1)
        c.body.addLayout(kinds)
        self._toggle_row(c, "auto_connect", "Connect when the app opens", "Uses the address above")
        sim = QPushButton("Start a simulated stand on this laptop")
        sim.clicked.connect(self.simulator_requested.emit)
        c.body.addWidget(sim)
        c.body.addWidget(label("For practice and testing: a stand that behaves like the real one, "
                               "on 127.0.0.1:8765, using your control key.", "caption", wrap=True))
        return c

    def _key_card(self) -> Card:
        c = Card("Control key", chip=True)
        c.body.addWidget(label("ARM and FIRE are signed with a key made from your control passphrase. The "
                               "stand refuses them from anyone without it. The passphrase itself is never "
                               "saved.", "soft", wrap=True))
        self.pass_edit = QLineEdit()
        self.pass_edit.setEchoMode(QLineEdit.EchoMode.Password)
        self.pass_edit.setPlaceholderText("Control passphrase (the one given to tools/make_secrets.py)")
        self.pass_edit.setAccessibleName("Control passphrase")
        c.body.addWidget(self.pass_edit)
        self.fp = label("", "soft")
        c.body.addWidget(self.fp)
        row = QHBoxLayout()
        save = QPushButton("Save key")
        save.setObjectName("primary")
        save.clicked.connect(self._save_key)
        forget = QPushButton("Forget the key")
        forget.setObjectName("dangerOutline")
        forget.clicked.connect(lambda: self._store_key(None))
        row.addWidget(save)
        row.addWidget(forget)
        row.addStretch(1)
        c.body.addLayout(row)
        self.key_card = c
        self._show_key()
        return c

    def _save_key(self) -> None:
        text = self.pass_edit.text()
        if len(text) < 12:
            self.fp.setText("The control passphrase is at least 12 characters.")
            return
        self._store_key(derive_key(text))
        self.pass_edit.clear()

    def _store_key(self, key: bytes | None) -> None:
        self.s.set_key(key)
        self._show_key()
        self.changed.emit("control_key", key)

    def _show_key(self) -> None:
        key = self.s.key()
        self.key_card.chip.set("Key stored" if key else "No key", "ok" if key else "warn")
        self.fp.setText(f"Key fingerprint {fingerprint(key)}  (make_secrets.py prints the same)"
                        if key else "Without a key the app can watch but not control the stand.")

    def _files(self) -> Card:
        c = Card("Captures and files")
        row = QHBoxLayout()
        self.folder = label(self.s.get("folder"), "soft", wrap=True)
        change = QPushButton("Change…")
        change.clicked.connect(self._pick_folder)
        row.addWidget(self.folder, 1)
        row.addWidget(change)
        c.body.addWidget(label("Test folder", "caption"))
        c.body.addLayout(row)
        self._toggle_row(c, "auto_download", "Download each capture after a burn",
                         "Pulled and CRC-checked as soon as the stand is done")
        self._toggle_row(c, "auto_open", "Open Results when a capture arrives",
                         "Jumps to the thrust curve and numbers")
        self._toggle_row(c, "csv_too", "Also download the session log",
                         "The 100 SPS CSV for the whole session; can be several MB")
        return c

    def _pick_folder(self) -> None:
        folder = QFileDialog.getExistingDirectory(self, "Test folder", self.s.get("folder"))
        if folder:
            self.s.set("folder", folder)
            self.folder.setText(folder)
            self.changed.emit("folder", folder)

    def _firing(self) -> Card:
        c = Card("Firing and alerts")
        self._toggle_row(c, "esc", "Esc and Space abort", "Always on while the stand is armed or "
                         "counting down", locked=True)
        self._toggle_row(c, "sounds", "Countdown sounds on this laptop", "A beep each second in the last 5 s")
        self._toggle_row(c, "weak_warn", "Warn before arming on a weak link", "Below −75 dBm")
        row = QHBoxLayout()
        row.addWidget(label("Hold to fire for", ""), 1)
        hold = QComboBox()
        options = [1000, 1500, 2000, 3000]
        hold.addItems([f"{ms / 1000:.1f} s" for ms in options])
        hold.setCurrentIndex(options.index(self.s.get("hold_ms")) if self.s.get("hold_ms") in options else 1)
        hold.currentIndexChanged.connect(lambda i: (self.s.set("hold_ms", options[i]),
                                                    self.changed.emit("hold_ms", options[i])))
        row.addWidget(hold)
        c.body.addLayout(row)
        return c

    def _display(self) -> Card:
        c = Card("Display")
        self._toggle_row(c, "tint", "Background follows the stand state",
                         "Grey when idle, amber when armed, red when firing or faulted")
        row = QHBoxLayout()
        row.addWidget(label("Show force in", ""), 1)
        group = QButtonGroup(c)
        for unit in ("N", "kgf", "lbf"):
            b = QRadioButton(unit)
            b.setChecked(self.s.get("units") == unit)
            b.toggled.connect(lambda on, u=unit: on and (self.s.set("units", u), self.changed.emit("units", u)))
            group.addButton(b)
            row.addWidget(b)
        c.body.addLayout(row)
        c.body.addWidget(label("Files and exports always use newtons.", "caption"))
        return c

    def _stand(self) -> Card:
        c = Card("Stand and debugging")
        self.fw = label("Firmware —", "soft")
        c.body.addWidget(self.fw)
        row = QHBoxLayout()
        retry = QPushButton("Retry start-up checks")
        retry.clicked.connect(lambda: self.command.emit("retry_init", {}))
        reboot = QPushButton("Reboot the stand")
        reboot.setObjectName("dangerOutline")
        reboot.clicked.connect(lambda: self.command.emit("reboot", {}))
        row.addWidget(retry)
        row.addWidget(reboot)
        row.addStretch(1)
        c.body.addLayout(row)
        c.body.addWidget(label("Both only while the stand is idle or in a fault.", "caption"))
        return c

    def refresh(self, v) -> None:
        if v.hello:
            self.fw.setText(f"Firmware {v.hello['fw_build']} · protocol v{v.hello['proto']}")
