#!/usr/bin/env python3
# Bench helpers for checks B1-B13 (docs/superpowers/2026-12-12-bench-procedure.md).
#
#   python tools/bench.py watch [--seconds N] [--csv out.csv]   a second client: every STATUS, gaps, reboots
#   python tools/bench.py transfer --seconds 60                  B3: keep the WiFi busy with downloads
#   python tools/bench.py linkloss [--countdown]                 B8: go silent while live, time the abort
#   python tools/bench.py attacks                                B11: three forged FIREs; never starts a countdown
#   python tools/bench.py stall --seconds 30                     B13: a client that stops reading
#   python tools/bench.py noise ARROW_0012.csv --from 10 --to 70 B2: load-cell noise from the card's files
#
# --host is the stand (192.168.4.1) by default; use 127.0.0.1:8765 for tools/stand_sim.py.
# Commands that take control need the control passphrase (asked for, or --passphrase), and
# the desktop app must be closed or disconnected first: only one client can hold control.
from __future__ import annotations

import argparse
import base64
import csv
import getpass
import json
import os
import socket
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "desktop_app"))

from core.link.client import StandClient  # noqa: E402
from core.link.files import FileFetcher  # noqa: E402
from core.protocol_v3 import defs  # noqa: E402
from core.protocol_v3.codec import encode_payload  # noqa: E402
from core.protocol_v3.crypto import compute_mac, derive_key  # noqa: E402
from core.protocol_v3.frame import encode_frame  # noqa: E402

S, R, E, F = defs.State, defs.Reason, defs.Event, defs.StatusFlag
GAP_MS = 2500                  # a STATUS gap longer than this (outside the quiet window) is flagged
MIN_LOAD_KBPS = 50             # B3 only counts if the downloads kept at least this much moving
WRONG_KEY = derive_key("bench: not the control passphrase")


def now_ms() -> int:
    return int(time.monotonic() * 1000)


def stamp() -> str:
    t = time.time()
    return time.strftime("%H:%M:%S", time.localtime(t)) + f".{int(t * 1000) % 1000:03d}"


def name(enum, value) -> str:
    try:
        return enum(value).name
    except ValueError:
        return str(value)


# -- one connection, pumped by pump() ----------------------------------------------------

class Link:
    """A StandClient over a QWebSocket. key=None makes a spectator that never takes control."""

    def __init__(self, url: str, key: bytes | None = None, log=None) -> None:
        from PyQt6.QtCore import QByteArray, QUrl
        from PyQt6.QtWebSockets import QWebSocket
        self.url, self.log = url, log or (lambda kind, d: None)
        self.heartbeats = True
        self.got: list[tuple[int, str, dict]] = []
        self.client = StandClient(self._send, now_ms, key=key, listener=self._on, auto_claim=key is not None)
        self._bytes = QByteArray
        self.ws = QWebSocket()
        self.ws.connected.connect(self.client.connection_opened)
        self.ws.disconnected.connect(lambda: self.client.connection_closed("closed"))
        self.ws.binaryMessageReceived.connect(lambda b: self.client.feed(bytes(b)))
        self._opened_ms = now_ms()
        self.ws.open(QUrl(url))

    def _send(self, frame: bytes) -> None:
        self.ws.sendBinaryMessage(self._bytes(frame))

    send_raw = _send

    def _on(self, kind: str, d: dict) -> None:
        self.got.append((now_ms(), kind, d))
        self.log(kind, d)

    def tick(self, reconnect: bool) -> None:
        if self.heartbeats:
            self.client.tick()
        if reconnect and not self.client.connected and now_ms() - self._opened_ms > 1500:
            from PyQt6.QtCore import QUrl
            from PyQt6.QtNetwork import QAbstractSocket
            if self.ws.state() == QAbstractSocket.SocketState.UnconnectedState:
                self._opened_ms = now_ms()
                self.ws.open(QUrl(self.url))

    def acks(self, command: str | None = None, seq: int | None = None) -> list[dict]:
        return [d for _, k, d in self.got if k == "ack" and (command is None or d["command"] == command)
                and (seq is None or d["seq"] == seq)]

    def events(self, code: int, since: int = 0) -> list[tuple[int, dict]]:
        return [(t, d) for t, k, d in self.got[since:] if k == "event" and d["code"] == code]

    def close(self) -> None:
        self.ws.close()


def pump(links, seconds: float, until=None, reconnect: bool = False) -> bool:
    """Run the Qt loop for up to `seconds`; True as soon as until() holds."""
    from PyQt6.QtCore import QCoreApplication, QEventLoop
    end = time.monotonic() + seconds
    while True:
        if until is not None and until():
            return True
        if time.monotonic() >= end:
            return False
        QCoreApplication.processEvents(QEventLoop.ProcessEventsFlag.AllEvents, 20)
        for link in links:
            link.tick(reconnect)
        time.sleep(0.005)


def take_control(url: str, key: bytes) -> Link:
    link = Link(url, key=key)
    if pump([link], 8, until=lambda: link.client.controller):
        pump([link], 1.5, until=lambda: link.client.status is not None)
        return link
    claims = link.acks("CLAIM") + link.acks("CLAIM_REQUEST")
    if not link.client.connected:
        why = f"no connection to {url}: is this laptop on the ARROW-Stand WiFi?"
    elif any(a["result"] == "BAD_AUTH" for a in claims):
        why = "the stand refused the control passphrase (compare the key fingerprints)"
    elif any(a["result"] == "BUSY" for a in claims):
        why = "another client holds control: close or disconnect the desktop app first"
    else:
        why = "no answer to the claim"
    raise SystemExit(f"could not take control: {why}")


def wait_idle(link: Link, seconds: float = 40) -> None:
    if not pump([link], seconds, until=lambda: link.client.state == S.IDLE):
        raise SystemExit(f"the stand is {name(S, link.client.state)}, not IDLE (start-up checks still running, "
                         "or a FAULT: see the app)")


def arm(link: Link, window_s: int = 60) -> bytes:
    n0 = len(link.got)
    link.client.request_arm(window_s)
    if pump([link], 5, until=lambda: link.client.session_nonce is not None):
        return link.client.session_nonce
    refused = [d for _, k, d in link.got[n0:] if k == "ack" and d["result"] != "OK"]
    why = ", ".join(f'{d["command"]} {d["result"]} {name(R, d["detail"])}' for d in refused) or "no answer"
    raise SystemExit(f"ARM refused: {why}. Key ON, dummy load on J9, SD card in, bus over 9 V?")


def disarm(link: Link) -> None:
    if link.client.state in (S.ARMED, S.COUNTDOWN, S.WARNING) or link.client.session_nonce:
        link.client.abort()
        pump([link], 2, until=lambda: link.acks("ABORT") and link.client.session_nonce is None)


def fire_frame(key: bytes, nonce: bytes, seq: int) -> bytes:
    body = encode_payload("FIRE", {"nonce": nonce, "mac": bytes(defs.MAC_LEN)})[:-defs.MAC_LEN]
    return encode_frame(defs.MsgType.FIRE, seq, body + compute_mac(key, defs.MsgType.FIRE, seq, body))


# -- watch: what a second client sees ------------------------------------------------------

class Watch:
    """Prints every STATUS and event, and keeps what the bench checks are judged on."""

    COLUMNS = ["time", "state", "adc_sps", "drdy_miss", "ring_drops", "lc_min", "lc_max", "lc_mean",
               "cal_scale", "pyro_bus_mv", "heap_free", "heap_min", "clients", "rssi_neg_dbm", "gap_ms"]

    def __init__(self, csv_path: Path | None = None, quiet_lines: bool = False) -> None:
        self.t0 = now_ms()
        self.quiet_lines = quiet_lines
        self.prev: dict | None = None
        self.last_ms: int | None = None
        self.n = 0
        self.gaps: list[int] = []            # gaps over GAP_MS outside the quiet window
        self.max_gap = 0
        self.quiet = self.quiet_since_status = False
        self.quiet_end_ms: int | None = None
        self.quiet_lengths: list[int] = []
        self.quiet_resume: list[int] = []
        self.reboots = 0
        self.sps: list[int] = []
        self.drdy = self.drops = 0
        self.heap_min: int | None = None
        self.ctrl_ms: int | None = None
        self.ctrl_to_idle: list[int] = []
        self.aborts: list[str] = []
        self._csv = None
        if csv_path:
            self._file = open(csv_path, "w", newline="", encoding="utf-8")
            self._csv = csv.writer(self._file)
            self._csv.writerow(self.COLUMNS)

    def say(self, text: str) -> None:
        print(f"{stamp()}  {text}", flush=True)

    def on(self, kind: str, d: dict) -> None:
        if kind == "status":
            self._status(now_ms(), d)
        elif kind == "event":
            self._event(now_ms(), d)
        elif kind == "init_step":
            self.say(f"start-up check {name(defs.InitStep, d['step'])}: {name(defs.InitResult, d['result'])}")
        elif kind == "hello":
            self.say(f"HELLO firmware {d['fw_build']}, state {name(S, d['state'])}, client {d['client_id']}")
        elif kind == "link":
            self.say(f"link {'up' if d['up'] else 'DOWN'} ({d['reason']})")

    def _status(self, t: int, d: dict) -> None:
        p = self.prev
        if p and d["uptime_ms"] + 2000 < p["uptime_ms"]:
            self.reboots += 1
            self.say(f"!! STAND REBOOTED: uptime {p['uptime_ms'] / 1000:.0f} s -> {d['uptime_ms'] / 1000:.0f} s")
            p = None
        gap = t - self.last_ms if self.last_ms is not None else 0
        flag = ""
        if self.last_ms is not None and not self.quiet_since_status:
            self.max_gap = max(self.max_gap, gap)
            if gap > GAP_MS:
                self.gaps.append(gap)
                flag = "  << GAP"
        if self.quiet_end_ms is not None:
            self.quiet_resume.append(t - self.quiet_end_ms)
            self.quiet_end_ms = None
        self.quiet_since_status = self.quiet
        dm = d["drdy_miss"] - p["drdy_miss"] if p else 0
        dd = d["ring_drops"] - p["ring_drops"] if p else 0
        self.drdy += max(dm, 0)
        self.drops += max(dd, 0)
        if d["flags"] & (1 << F.ADC_OK) and d["lc_n"]:
            self.sps.append(d["adc_sps"])
        self.heap_min = min(self.heap_min or d["heap_min"], d["heap_min"])
        if self.ctrl_ms is not None and d["state"] == S.IDLE:
            self.ctrl_to_idle.append(t - self.ctrl_ms)
            self.say(f"control taken -> IDLE in {(t - self.ctrl_ms) / 1000:.1f} s")
            self.ctrl_ms = None
        pp = d["lc_max"] - d["lc_min"] if d["lc_n"] else 0
        if not self.quiet_lines:
            self.say(f"up {d['uptime_ms'] / 1000:6.0f} s  {name(S, d['state']):9s} sps {d['adc_sps']:4d}  "
                     f"drdyMiss +{dm}  drops +{dd}  "
                     f"lc p-p {pp} ({pp * d['cal_scale']:.3f} N)  bus {d['pyro_bus_mv'] / 1000:.2f} V  "
                     f"heap {d['heap_free'] // 1024} KB  clients {d['clients']}  rssi -{d['rssi_neg_dbm']}  "
                     f"gap {gap / 1000:.2f} s{flag}")
        elif flag:
            self.say(f"STATUS gap {gap / 1000:.2f} s{flag}")
        if self._csv:
            self._csv.writerow([stamp(), name(S, d["state"])] + [d[c] for c in self.COLUMNS[2:-1]] + [gap])
        self.prev, self.last_ms = d, t
        self.n += 1

    def _event(self, t: int, d: dict) -> None:
        code, arg = d["code"], d["arg"]
        text = name(E, code)
        if code in (E.ABORT, E.FAULT, E.DISARMED):
            text += f" ({name(R, arg)})"
            if code == E.ABORT:
                self.aborts.append(name(R, arg))
        elif code == E.QUIET_START:
            self.quiet = self.quiet_since_status = True
            text += f" (cap {arg} ms)"
        elif code == E.QUIET_END:
            self.quiet = False
            self.quiet_end_ms = t
            self.quiet_lengths.append(arg)
            text += f" (silent for {arg} ms)"
        elif code == E.CONTROLLER_CHANGED:
            text += f" (client {arg})" if arg else " (nobody)"
            if arg and (self.prev is None or self.prev["state"] in (S.WAIT_LINK, S.INIT)):
                self.ctrl_ms = t
        self.say(f"EVENT {text}")

    def summary(self) -> dict:
        secs = (now_ms() - self.t0) / 1000
        lo, hi = (min(self.sps), max(self.sps)) if self.sps else (0, 0)
        nominal = 4800
        rate_ok = bool(self.sps) and lo >= nominal * 0.98 and hi <= nominal * 1.02
        out = {"seconds": round(secs), "statuses": self.n, "max_gap_s": round(self.max_gap / 1000, 2),
               "gaps_over_2_5s": len(self.gaps), "reboots": self.reboots, "sps_min": lo, "sps_max": hi,
               "rate_within_2pct": rate_ok, "drdy_miss": self.drdy, "ring_drops": self.drops,
               "quiet_ms": self.quiet_lengths, "status_after_quiet_s": [round(x / 1000, 2) for x in self.quiet_resume],
               "control_to_idle_s": [round(x / 1000, 1) for x in self.ctrl_to_idle],
               "aborts": self.aborts, "heap_min_kb": (self.heap_min or 0) // 1024}
        print(f"\n-- summary: {out['seconds']} s watched --")
        print(f"STATUS frames       {self.n}; largest gap outside the quiet window {out['max_gap_s']:.2f} s; "
              f"gaps over {GAP_MS / 1000:.1f} s: {len(self.gaps)}")
        print(f"stand reboots       {self.reboots}")
        if self.sps:
            print(f"ADC rate            {lo}-{hi} SPS (4800 within 2%: {'yes' if rate_ok else 'NO'})")
        print(f"DRDY misses         +{self.drdy}    ring drops +{self.drops}")
        if self.quiet_lengths:
            print(f"quiet windows (ms)  {self.quiet_lengths}; STATUS back after QUIET_END (s) "
                  f"{out['status_after_quiet_s']}")
        if self.ctrl_to_idle:
            print(f"control -> IDLE (s) {out['control_to_idle_s']}")
        if self.aborts:
            print(f"aborts              {self.aborts}")
        print(f"lowest free heap    {out['heap_min_kb']} KB")
        if self._csv:
            self._file.close()
        return out


def cmd_watch(args) -> int:
    w = Watch(args.csv)
    link = Link(args.url, key=None, log=w.on)
    try:
        pump([link], args.seconds or 1e9, reconnect=True)
    except KeyboardInterrupt:
        pass
    w.summary()
    return 0


def list_files(link: Link, seconds: float = 4) -> list[dict]:
    n0 = len(link.got)
    link.client.file_list()

    def listing():
        return [d for _, k, d in link.got[n0:] if k == "file_info" and d["purpose"] == defs.FilePurpose.LISTING]
    pump([link], seconds, until=lambda: listing() and len(listing()) >= listing()[0]["total"])
    return listing()


# -- B3: the ADC while the WiFi is busy ---------------------------------------------------

def cmd_transfer(args) -> int:
    link = take_control(args.url, args.key)
    wait_idle(link)
    files = list_files(link)
    if not files:
        raise SystemExit("no files on the card to download")
    big = max(files, key=lambda f: f["size"])
    print(f"downloading {defs.FileKind(big['kind']).name} {big['number']} ({big['size'] // 1024} KB) "
          f"over and over for {args.seconds} s; the stand's ADC figures follow")
    if big["size"] < 64 * 1024:
        print("!! the largest file is small, so the WiFi will not be very busy. Let the stand log for a few "
              "minutes first (the session CSV grows about 3 KB/s) or download after a dummy fire.")
    w = Watch(args.csv)
    run = {"f": None, "bytes": 0, "done": 0, "failed": 0}

    def on(kind, d):
        w.on(kind, d)
        f = run["f"]
        if kind == "file_chunk" and f and (d["kind"], d["number"]) == (f.kind, f.number):
            if f.on_chunk(d["offset"], d["data"]):
                run["bytes"] += len(d["data"])
    link.log = on
    end = time.monotonic() + args.seconds
    try:
        while time.monotonic() < end:
            f = run["f"]
            if f is None or f.done or f.failed:
                if f is not None:
                    run["done" if f.done else "failed"] += 1
                run["f"] = f = FileFetcher(big["kind"], big["number"], big["size"], big["crc32"])
            for off, n in f.next_requests(now_ms()):
                link.client.file_read(f.kind, f.number, off, n)
            pump([link], 0.02)
    except KeyboardInterrupt:
        pass
    out = w.summary()
    rate = run["bytes"] / max(out["seconds"], 1) / 1024
    print(f"transfer            {run['bytes'] // 1024} KB at {rate:.0f} KB/s; files completed {run['done']}, "
          f"failed {run['failed']}")
    busy = rate >= MIN_LOAD_KBPS
    ok = out["rate_within_2pct"] and out["drdy_miss"] == 0 and out["ring_drops"] == 0 and busy
    if not busy:
        print(f"!! only {rate:.0f} KB/s moved: not enough load to judge B3 (needs {MIN_LOAD_KBPS} KB/s or more)")
    print(f"\nB3 {'PASS' if ok else 'FAIL'}: 4800 SPS within 2%, 0 DRDY misses, 0 ring drops, with the WiFi busy")
    link.close()
    return 0 if ok else 1


# -- B8: link lost while armed or counting down -------------------------------------------

def cmd_linkloss(args) -> int:
    link = take_control(args.url, args.key)
    wait_idle(link)
    arm(link)
    phase = "ARMED"
    if args.countdown:
        n0 = len(link.got)
        link.client.fire()
        if not pump([link], 3, until=lambda: link.events(E.COUNTDOWN_START, n0)):
            disarm(link)
            raise SystemExit("FIRE was not accepted, so there is no countdown to test")
        phase = "COUNTDOWN"
    n0 = len(link.got)
    link.heartbeats = False                       # silent from here: no heartbeats, no retries
    silent_at = link.client._last_hb_ms
    print(f"{phase}: heartbeats stopped; waiting for the stand to give up on the link")
    got = pump([link], 4, until=lambda: link.events(E.ABORT, n0))
    link.heartbeats = True
    if not got:
        print("!! no abort within 4 s of silence. B8 FAIL. Sending ABORT now; turn the key OFF if the stand "
              "is still armed or counting down.")
        link.client.abort()
        pump([link], 2)
        return 1
    t, d = link.events(E.ABORT, n0)[0]
    dt = t - silent_at
    pump([link], 2.5, until=lambda: link.client.state == S.IDLE)
    ok = d["arg"] == R.LINK_LOST and 1400 <= dt <= 1800 and link.client.state == S.IDLE
    print(f"stand aborted ({name(R, d['arg'])}) {dt} ms after the last heartbeat left this laptop; "
          f"state now {name(S, link.client.state)}")
    print(f"\nB8 ({phase}) {'PASS' if ok else 'FAIL'}: LINK_LOST abort 1.5 s after the last heartbeat "
          "(1400-1800 ms measured here, which includes the WiFi both ways), then IDLE")
    link.close()
    return 0 if ok else 1


# -- B11: forged FIREs --------------------------------------------------------------------

def wait_ack(link: Link, seq: int, seconds: float = 2) -> dict | None:
    pump([link], seconds, until=lambda: link.acks(seq=seq))
    found = link.acks(seq=seq)
    return found[-1] if found else None


def cmd_attacks(args) -> int:
    # None of these may start a countdown. The real FIRE for session 1 is only built, never
    # sent, so a failure of the stand's checks shows up as a countdown we abort at once.
    a = take_control(args.url, args.key)
    wait_idle(a)
    results = []

    def check(label: str, link: Link, frame: bytes, seq: int, expect: str) -> None:
        n0 = len(a.got)
        link.send_raw(frame)
        ack = wait_ack(link, seq)
        started = bool(a.events(E.COUNTDOWN_START, n0)) or pump([a], 0.5, until=lambda: a.events(E.COUNTDOWN_START, n0))
        if started:
            a.client.abort()
            pump([a], 1)
            print("!! A COUNTDOWN STARTED and was aborted. Turn the key OFF and stop the bench.")
        result = ack["result"] if ack else "no answer"
        ok = not started and result == expect
        results.append((label, expect, result, ok))
        print(f"{'PASS' if ok else 'FAIL'}  {label}: stand answered {result} (expected {expect})"
              f"{', COUNTDOWN STARTED' if started else ''}")

    nonce1 = arm(a)
    replay = fire_frame(args.key, nonce1, seq=0x7200)        # valid for this arm session, kept for later
    b = Link(args.url, key=None)
    pump([a, b], 5, until=lambda: b.client.hello is not None)
    check("FIRE from a second client (right key, right nonce, never took control)",
          b, fire_frame(args.key, nonce1, 0x7000), 0x7000, "NOT_CONTROLLER")
    check("FIRE with a MAC from the wrong key (from the controller, right nonce)",
          a, fire_frame(WRONG_KEY, nonce1, 0x7100), 0x7100, "BAD_AUTH")
    disarm(a)
    pump([a], 1.5, until=lambda: a.client.state == S.IDLE)
    nonce2 = arm(a)
    if nonce2 == nonce1:
        print("FAIL  the stand issued the same arm nonce twice")
        results.append(("fresh nonce per arm", "new", "same", False))
    check("replayed FIRE from the previous arm session", a, replay, 0x7200, "BAD_NONCE")
    disarm(a)
    b.close()
    a.close()
    ok = all(r[3] for r in results)
    print(f"\nB11 {'PASS' if ok else 'FAIL'}: every forged FIRE refused, no countdown")
    return 0 if ok else 1


# -- B13: a client that stops reading ------------------------------------------------------

class RawWS:
    """A bare WebSocket client on a plain socket, so its receive window can be made small and
    it can simply stop reading, as a frozen or vanished laptop does. Qt reads everything."""

    def __init__(self, url: str, rcvbuf: int) -> None:
        hostport = url.split("://", 1)[1].split("/", 1)[0]
        host, _, port = hostport.partition(":")
        self.s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, rcvbuf)   # before connect: sets the window
        self.s.settimeout(5)
        self.s.connect((host, int(port or 80)))
        key = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall((f"GET /ws HTTP/1.1\r\nHost: {hostport}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        head = b""
        while b"\r\n\r\n" not in head:              # byte by byte: never swallow the first frame
            c = self.s.recv(1)
            if not c:
                raise SystemExit("the stand closed the WebSocket handshake")
            head += c
        status_line = head.split(b"\r\n", 1)[0]
        if b" 101 " not in status_line:
            raise SystemExit(f"WebSocket handshake refused: {status_line.decode(errors='replace')}")

    def send(self, payload: bytes) -> None:
        mask = os.urandom(4)
        n = len(payload)
        head = bytes([0x82, 0x80 | n]) if n < 126 else bytes([0x82, 0x80 | 126]) + struct.pack(">H", n)
        self.s.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))

    def _exact(self, n: int) -> bytes:
        out = b""
        while len(out) < n:
            c = self.s.recv(n - len(out))
            if not c:
                raise ConnectionError("closed")
            out += c
        return out

    def recv(self, timeout: float) -> bytes | None:
        self.s.settimeout(timeout)
        try:
            b0, b1 = self._exact(2)
        except (socket.timeout, TimeoutError):
            return None
        self.s.settimeout(5)
        n = b1 & 0x7F
        if n == 126:
            n = struct.unpack(">H", self._exact(2))[0]
        elif n == 127:
            n = struct.unpack(">Q", self._exact(8))[0]
        data = self._exact(n)
        return data if b0 & 0x0F == 0x2 else b""       # binary frames only; control frames ignored

    def close(self) -> None:
        try:
            self.s.close()
        except OSError:
            pass


def cmd_stall(args) -> int:
    w = Watch(args.csv, quiet_lines=True)
    spec = Link(args.url, key=None, log=w.on)
    pump([spec], 3, until=lambda: w.n >= 2, reconnect=True)
    if w.n == 0:
        raise SystemExit(f"no STATUS from {args.url}: is this laptop on the ARROW-Stand WiFi?")
    raw = RawWS(args.url, args.rcvbuf)
    infos: list[dict] = []
    client = StandClient(raw.send, now_ms, key=args.key,
                         listener=lambda k, d: infos.append(d) if k == "file_info" else None)
    client.connection_opened()
    end = time.monotonic() + 8
    while not client.controller and time.monotonic() < end:
        m = raw.recv(0.02)
        if m:
            client.feed(m)
        client.tick()
        pump([spec], 0.005)
    if not client.controller:
        raw.close()
        raise SystemExit("the stalling client could not take control: close the desktop app first")
    client.file_list()
    end = time.monotonic() + 3
    while time.monotonic() < end:
        m = raw.recv(0.02)
        if m:
            client.feed(m)
        client.tick()
        pump([spec], 0.005)                          # keep the watcher's STATUS flowing meanwhile
    files = [d for d in infos if d["purpose"] == defs.FilePurpose.LISTING and d["size"] > 0]
    if not files:
        raw.close()
        raise SystemExit("no files on the card to ask for")
    big = max(files, key=lambda d: d["size"])
    chunks = max(1, big["size"] // defs.FILE_CHUNK_MAX)
    print(f"stalling for {args.seconds} s: a client with a {args.rcvbuf} B receive window keeps asking for "
          f"{defs.FileKind(big['kind']).name} {big['number']} and file lists, and never reads the answers. "
          "The second client's STATUS gaps follow.")
    w.say("stall begins")
    end = time.monotonic() + args.seconds
    i = 0
    try:
        while time.monotonic() < end:
            for _ in range(4):                       # ~8 requests a second, heartbeats keep control
                client.file_read(big["kind"], big["number"], (i % chunks) * defs.FILE_CHUNK_MAX,
                                 defs.FILE_CHUNK_MAX)
                i += 1
            if i % 40 == 0:
                client.file_list()
            client.tick()
            pump([spec], 0.5, reconnect=True)
    except (OSError, ConnectionError) as exc:
        w.say(f"the stand dropped the stalled client ({exc})")
    except KeyboardInterrupt:
        pass
    w.say("stall ends: closing the stalled client")
    raw.close()
    pump([spec], 5, reconnect=True)
    out = w.summary()
    ok = out["reboots"] == 0 and out["gaps_over_2_5s"] == 0 and w.n > 0
    print(f"\nB13 {'PASS' if ok else 'FAIL'}: no reboot, and the second client's STATUS never stopped for "
          f"more than {GAP_MS / 1000:.1f} s")
    spec.close()
    return 0 if ok else 1


# -- B2: load-cell noise from the card's files ---------------------------------------------

def _stats(t, x, scale):
    import numpy as np
    if len(x) < 50:
        return None
    resid = x - np.polyval(np.polyfit(t, x, 1), t)          # drift out, noise left
    rate = (len(t) - 1) / (t[-1] - t[0]) if t[-1] > t[0] else 0
    return {"n": len(x), "rate": rate, "std_n": float(np.std(resid, ddof=1)),
            "std_counts": float(np.std(resid, ddof=1) / scale), "pp_n": float(np.ptp(resid))}


def _csv_noise(path: Path, t_from: float, t_to: float | None):
    import numpy as np
    ts, force, counts = [], [], []
    with open(path, newline="", encoding="utf-8") as fh:
        for row in csv.DictReader(fh):
            if not row.get("raw_counts") or not row.get("force_n"):
                continue                                    # event rows
            ts.append(int(row["t_us"]))
            force.append(float(row["force_n"]))
            counts.append(int(row["raw_counts"]))
    if not ts:
        raise SystemExit(f"{path}: no samples")
    # t_us is the stand's micros(): seconds of uptime, unwrapped past the 71.6-minute rollover.
    steps = (np.diff(np.array(ts, dtype=np.int64)) + 2**31) % 2**32 - 2**31
    t = (ts[0] + np.cumsum(np.r_[0, steps])) / 1e6
    f, c = np.array(force), np.array(counts, dtype=np.float64)
    start = t_from if t_from is not None else t[0]
    end = t_to if t_to is not None else t[-1]
    sel = (t >= start) & (t <= end)
    if not sel.any():
        raise SystemExit(f"{path.name}: nothing between {start:.0f} and {end:.0f} s of uptime; "
                         f"the file covers {t[0]:.0f}-{t[-1]:.0f} s")
    slope = abs(np.polyfit(c, f, 1)[0]) if np.ptp(c) > 0 else 0   # N per count, from the file itself
    return [("session CSV", _stats(t[sel], f[sel], slope or 2.1275e-5),
             f"up {start:.0f}-{end:.0f} s")]


def _burst_noise(path: Path):
    from core.captures import decode
    meta = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
    t, f = decode(path.read_bytes(), meta)
    scale = float(meta.get("scale_n_per_count", 2.1275e-5))
    pulse = meta.get("gate_pulse_ms", 2000) / 1000
    segs = [("before T-0, radio on", (t < -0.05)),
            ("gate pulse, radio silent", (t > 0.05) & (t < pulse)),
            ("after the pulse, radio silent", (t > pulse + 0.5))]
    return [(label, _stats(t[m], f[m], scale), f"{t[m][0]:+.1f} to {t[m][-1]:+.1f} s" if m.any() else "")
            for label, m in segs]


def cmd_noise(args) -> int:
    print(f"{'file':22s} {'segment':30s} {'span':18s} {'samples':>8s} {'rate':>7s} {'std (N)':>9s} "
          f"{'std (counts)':>13s} {'p-p (N)':>9s}")
    for p in args.files:
        path = Path(p)
        rows = _burst_noise(path) if path.suffix.lower() == ".bin" else _csv_noise(path, args.t_from, args.t_to)
        for label, st, span in rows:
            if st is None:
                print(f"{path.name:22s} {label:30s} {span:18s} {'too few samples':>8s}")
                continue
            print(f"{path.name:22s} {label:30s} {span:18s} {st['n']:8d} {st['rate']:6.0f}/s {st['std_n']:9.4f} "
                  f"{st['std_counts']:13.1f} {st['pp_n']:9.3f}")
    print("\nThe session CSV keeps 1 sample in N (no averaging), so its std is comparable with the burst's.")
    return 0


# -- command line ----------------------------------------------------------------------------

def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="ARROW bench checks B1-B13 (see docs/superpowers/"
                                 "2026-12-12-bench-procedure.md)")
    ap.add_argument("--host", default="192.168.4.1", help="stand address (127.0.0.1:8765 for stand_sim.py)")
    ap.add_argument("--passphrase", help="control passphrase (asked for if needed and not given)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("watch", help="second client: every STATUS, gaps, reboots, quiet windows")
    p.add_argument("--seconds", type=float, default=0, help="stop after this long (default: Ctrl+C)")
    p.add_argument("--csv", type=Path, help="also write every STATUS to this CSV")
    p = sub.add_parser("transfer", help="B3: keep the WiFi busy with downloads and report the ADC")
    p.add_argument("--seconds", type=float, default=60)
    p.add_argument("--csv", type=Path)
    p = sub.add_parser("linkloss", help="B8: go silent while armed (or counting down) and time the abort")
    p.add_argument("--countdown", action="store_true", help="FIRE first, so the silence starts in COUNTDOWN")
    sub.add_parser("attacks", help="B11: second-client, wrong-key and replayed FIRE; no countdown")
    p = sub.add_parser("stall", help="B13: a client that stops reading, while a second one watches STATUS")
    p.add_argument("--seconds", type=float, default=30)
    p.add_argument("--rcvbuf", type=int, default=4096, help="the stalled client's receive window (bytes)")
    p.add_argument("--csv", type=Path)
    p = sub.add_parser("noise", help="B2: load-cell noise from session CSVs and burst files")
    p.add_argument("files", nargs="+")
    p.add_argument("--from", dest="t_from", type=float, help="CSV: window start, s of stand uptime "
                   "(the 'up' figure watch prints)")
    p.add_argument("--to", dest="t_to", type=float, help="CSV: window end, s of stand uptime")
    args = ap.parse_args(argv)
    if args.cmd == "noise":
        return cmd_noise(args)
    args.url = args.host if args.host.startswith("ws") else f"ws://{args.host}/ws"
    if args.cmd in ("transfer", "linkloss", "attacks", "stall"):
        phrase = args.passphrase or getpass.getpass("control passphrase: ")
        args.key = derive_key(phrase)
    from PyQt6.QtCore import QCoreApplication
    app = QCoreApplication.instance() or QCoreApplication(sys.argv[:1])  # noqa: F841
    return {"watch": cmd_watch, "transfer": cmd_transfer, "linkloss": cmd_linkloss,
            "attacks": cmd_attacks, "stall": cmd_stall}[args.cmd](args)


if __name__ == "__main__":
    raise SystemExit(main())
