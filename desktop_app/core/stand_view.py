# StandView: everything the UI shows about the stand, computed from what the link reports.
# Pure Python (no Qt) so readiness rules, wording and colours are unit-tested. The UI
# reads it after each update and never decodes protocol fields itself.
from __future__ import annotations

import time
from collections import deque
from dataclasses import dataclass, field

from .protocol_v3 import defs
from .protocol_v3.fields import init_bit, unpack_cont_state

S, R, F = defs.State, defs.Reason, defs.StatusFlag

REASON_TEXT = {
    R.NONE: "", R.KEY_OFF: "The arm key is OFF", R.PYRO_LOW: "Pyro bus is below 9.0 V",
    R.LINK_LOST: "The link to the app was lost", R.WINDOW_EXPIRED: "The arm window ran out",
    R.BUTTON: "Stand button pressed", R.CLIENT_ABORT: "Aborted from the app",
    R.ADC_FAULT: "ADC fault", R.NONCE_EXPIRED: "The arm code expired; try again",
    R.TRANSFER_ACTIVE: "A download is running", R.SELFTEST_FAIL: "Stand self-test failed",
    R.SD_FAIL: "The SD card is not ready", R.NO_CONTINUITY: "No igniter has continuity",
    R.CONTINUITY_LOST: "Igniter continuity was lost", R.INIT_FAIL: "A start-up check failed",
    R.CUTOFF_TIMER: "Pulse cutoff timer missing: reboot the stand",
    R.NOT_READY: "Start-up checks have not finished", R.SERIAL_INPUT: "Input on the stand's USB port",
}

INIT_NAMES = {
    defs.InitStep.SD: "SD card mounted", defs.InitStep.ADC_ID: "ADS1262 found",
    defs.InitStep.SYOCAL: "Offset calibration", defs.InitStep.TARE: "Tare",
    defs.InitStep.REGISTERS: "Register check", defs.InitStep.ADC_RATE: "Sample rate",
    defs.InitStep.SENSE: "Arm key and igniters",
}

STATE_TEXT = {
    S.IDLE: ("IDLE", "Both gates held low"), S.ARMED: ("ARMED", "Waiting for FIRE"),
    S.COUNTDOWN: ("COUNTDOWN", "Stand is counting down"), S.WARNING: ("WARNING", "Buzzer on at the stand"),
    S.FIRING: ("FIRING", "Capturing"), S.POSTBURN: ("POSTBURN", "Recording after the burn"),
    S.WAIT_LINK: ("WAITING", "Waiting for control"), S.INIT: ("STARTING", "Running start-up checks"),
    S.FAULT: ("FAULT", "Gates held low. ARM is refused."),
}

# Ground tint per situation (spec section 13). Cards never change colour.
TINT = {"idle": "#1E2227", "start": "#1C2430", "armed": "#2D2716", "countdown": "#33291A",
        "red": "#3A1C1C", "firing": "#3A1518", "post": "#18233A", "ok": "#16291F", "nolink": "#28292C"}

TONE = {"ok": ("#1D3A2B", "#74E3AA", "#34C77B"), "warn": ("#3D3116", "#FFC85C", "#F0A829"),
        "bad": ("#46201F", "#FF8A8A", "#FF6B70"), "info": ("#1F2E4A", "#9CC0FF", "#5B9BFF"),
        "off": ("#434A55", "#C3CBD4", "#8795A5")}


@dataclass
class Row:
    label: str
    value: str
    tone: str = ""


@dataclass
class CardData:
    name: str
    status: str
    tone: str
    big: str
    unit: str
    caption: str
    rows: list[Row] = field(default_factory=list)


@dataclass
class Activity:
    time: str
    tone: str           # ok | warn | bad | cmd | info
    title: str
    detail: str


@dataclass
class Check:
    name: str
    ok: bool
    value: str


def _v(mv: int) -> str:
    return f"{mv / 1000:.1f} V"


def init_value_text(step: int, value: int, value2: int) -> str:
    if step == defs.InitStep.SD:
        return f"{value / 1000:.1f} GB free"
    if step == defs.InitStep.ADC_ID:
        return "ID ok" if value else "no answer"
    if step == defs.InitStep.SYOCAL:
        return f"OFCAL {value:,}"
    if step == defs.InitStep.TARE:
        return f"{value:,} counts · {value2} passes"
    if step == defs.InitStep.REGISTERS:
        return "all match" if value == 0 else f"{value} mismatches"
    if step == defs.InitStep.ADC_RATE:
        return f"{value:,} SPS"
    if step == defs.InitStep.SENSE:
        return f"key ON · bus {_v(value)}" if value else "key OFF"
    return str(value)

class StandView:
    def __init__(self, clock=time.time) -> None:
        self._clock = clock
        self.link_up = False
        self.link_reason = "not connected"
        self.controller = False
        self.quiet = False
        self.hello: dict | None = None
        self.status: dict | None = None
        self.init: dict[int, tuple[int, str]] = {}          # step -> (result, value text)
        self.activity: deque[Activity] = deque(maxlen=300)
        self.trend: deque[tuple[float, float, float, float]] = deque(maxlen=300)  # t, mean, min, max
        self.transfer: tuple[int, int, float] | None = None  # kind, number, progress
        self.rtt_ms: int | None = None
        self.can_fire = False                                # ARM ACKed: the client holds the code
        self.last_capture: tuple[int, bool | None] | None = None
        self.just_fired = False
        self._quiet_since = 0.0
        self.verified_until = 0.0

    # -- inputs ------------------------------------------------------------------

    def log(self, tone: str, title: str, detail: str = "") -> None:
        self.activity.appendleft(Activity(time.strftime("%H:%M:%S", time.localtime(self._clock())),
                                          tone, title, detail))

    def on_link(self, up: bool, reason: str) -> None:
        if up != self.link_up:
            self.log("info" if up else "warn", "Connected to the stand" if up else "Link down",
                     "" if up else {"silent": "No word from the stand", "closed": "Connection closed"}
                     .get(reason, reason))
        self.link_up, self.link_reason = up, reason
        if not up:
            self.controller = False

    def on_hello(self, d: dict) -> None:
        self.hello = d

    def on_role(self, controller: bool) -> None:
        if controller != self.controller:
            self.log("cmd", "You took control" if controller else "Control released")
        self.controller = controller

    def on_quiet(self, on: bool) -> None:
        if on and not self.quiet:
            self._quiet_since = self._clock()
            self.just_fired = True
        self.quiet = on

    def quiet_elapsed_s(self) -> float:
        return self._clock() - self._quiet_since if self.quiet else 0.0

    def on_status(self, d: dict) -> None:
        self.status = d
        if d["state"] != S.ARMED:
            self.can_fire = False
        echo = d["echo_client_ms"]
        # Upper bound on the round trip: includes up to one heartbeat period of waiting.
        self.rtt_ms = (((int(time.monotonic() * 1000) & 0xFFFFFFFF) - echo) & 0xFFFFFFFF) if echo else None
        if d["lc_n"]:
            self.trend.append((self._clock(), *self.force()[:3]))

    def on_init_step(self, d: dict) -> None:
        text = init_value_text(d["step"], d["value"], d["value2"])
        self.init[d["step"]] = (d["result"], text)
        if d["result"] == defs.InitResult.FAIL:
            self.log("bad", f"{INIT_NAMES.get(d['step'], 'Start-up check')} failed", text)

    def on_event(self, d: dict) -> None:
        E, code, arg = defs.Event, d["code"], d["arg"]
        entry = {
            E.ARMED: ("warn", "Armed", f"Arm window {arg} s"),
            E.COUNTDOWN_START: ("warn", "Countdown started", f"{arg // 1000} s to ignition"),
            E.WARNING: ("bad", "Final warning", "Buzzer on at the stand"),
            E.IGNITION: ("bad", "Ignition", "Gates on"),
            E.QUIET_START: ("info", "Radio silent", "The stand is capturing"),
            E.QUIET_END: ("info", "Stand reporting again", f"Silent for {arg / 1000:.1f} s"),
            E.BURST_CLOSED: ("ok", "Capture saved on the stand", f"BURST_{arg:04d}"),
            E.POSTBURN_END: ("ok", "Post-burn finished", "The stand is IDLE"),
            E.ABORT: ("warn", "Aborted", REASON_TEXT.get(arg, "")),
            E.FAULT: ("bad", "Stand fault", INIT_NAMES.get(arg, "")),
            E.KEY_ON: ("warn", "Arm key ON", f"Pyro bus {_v(arg)}"),
            E.KEY_OFF: ("info", "Arm key OFF", ""),
            E.INIT_DONE: ("ok", "Start-up checks passed", "The stand is IDLE"),
            E.CONTINUITY_CHANGED: ("warn", "Igniter continuity changed", self._cont_text(arg)),
        }.get(code)
        if entry:
            self.log(*entry)

    def on_ack(self, d: dict) -> None:
        name, result = d["command"], d["result"]
        if name == "ARM" and result == "OK":
            self.can_fire = True
        if name == "FIRE":
            self.can_fire = False
        if name in ("HEARTBEAT", "FILE_READ", "GET_STATUS", "SET_TIME", "CLAIM_REQUEST", "CLAIM"):
            if result in ("OK", "TIMEOUT") or name in ("GET_STATUS", "SET_TIME"):
                return
        if result == "OK":
            if name in ("TARE", "SET_CALIB", "RETRY_INIT", "REBOOT", "FIRE", "ABORT", "RELEASE"):
                self.log("cmd", f"{name.replace('_', ' ').title()} accepted")
            return
        why = d.get("message") or REASON_TEXT.get(d.get("detail", 0), "") or result.replace("_", " ").lower()
        self.log("bad" if name in ("FIRE", "ABORT") else "warn",
                 f"{name.replace('_', ' ').title()} refused", why)

    # -- derived -----------------------------------------------------------------

    def flag(self, bit: int) -> bool:
        return bool(self.status and self.status["flags"] & (1 << bit))

    @property
    def state(self) -> int | None:
        if self.status:
            return self.status["state"]
        return self.hello["state"] if self.hello else None

    def state_text(self) -> tuple[str, str]:
        if not self.link_up:
            return "NO LINK", "Not connected to the stand"
        if self.quiet:
            return "FIRING", "Radio silent while capturing"
        return STATE_TEXT.get(self.state, ("…", ""))

    def tint_key(self) -> str:
        st = self.state
        if self.quiet or st == S.FIRING:
            return "firing"
        if not self.link_up:
            return "nolink"
        if st in (S.FAULT, S.WARNING):
            return "red"
        if st == S.ARMED:
            return "armed"
        if st == S.COUNTDOWN:
            return "countdown"
        if st == S.POSTBURN or self.transfer is not None:
            return "post"
        if self._clock() < self.verified_until:
            return "ok"
        if st in (S.INIT, S.WAIT_LINK):
            return "start"
        return "idle"

    def remaining_s(self) -> float:
        return (self.status or {}).get("state_remaining_ms", 0) / 1000.0

    def force(self) -> tuple[float, float, float, int]:
        s = self.status
        if not s or not s["lc_n"] or not s["cal_scale"]:
            return 0.0, 0.0, 0.0, 0
        k, z = s["cal_scale"], s["tare_offset"]
        return (s["lc_mean"] - z) * k, (s["lc_min"] - z) * k, (s["lc_max"] - z) * k, s["lc_n"]

    def continuity(self) -> tuple[int, int]:
        return unpack_cont_state(self.status["cont_state"]) if self.status else (0, 0)

    @staticmethod
    def _cont_text(packed: int) -> str:
        j9, j10 = unpack_cont_state(packed)
        name = {0: "unknown", 1: "good", 2: "open", 3: "short"}
        return f"J9 {name[j9]}, J10 {name[j10]}"

    def checks(self) -> list[Check]:
        # The stand's ARM guards, as the app can see them (spec section 8).
        s = self.status or {}
        j9, j10 = self.continuity()
        good = [n for n, c in (("J9", j9), ("J10", j10)) if c == defs.ContState.GOOD]
        bus = s.get("pyro_bus_mv", 0)
        return [
            Check("You are in control", self.controller and self.link_up,
                  "yes" if self.controller else "no"),
            Check("Start-up checks passed", self.flag(F.ADC_OK) and self.state != S.FAULT,
                  "done" if self.flag(F.ADC_OK) else "not yet"),
            Check("SD card ready", self.flag(F.SD_OK), f"{s.get('sd_free_mb', 0) / 1000:.1f} GB free"),
            Check("Arm key ON", self.flag(F.KEY_ON), "ON" if self.flag(F.KEY_ON) else "OFF"),
            Check("Pyro bus at least 9.0 V", bus >= 9000, _v(bus)),
            Check("Igniter continuity", bool(good), " + ".join(good) if good else "none"),
            Check("No download running", not self.flag(F.TRANSFER_ACTIVE),
                  "busy" if self.flag(F.TRANSFER_ACTIVE) else "clear"),
        ]

    def ready_to_arm(self) -> bool:
        return self.link_up and self.state == S.IDLE and all(c.ok for c in self.checks())

    def why_not_ready(self) -> str:
        if not self.link_up:
            return "Not connected to the stand"
        if self.state != S.IDLE:
            return f"The stand is {self.state_text()[0]}, not IDLE"
        bad = [c.name for c in self.checks() if not c.ok]
        return ("Needs: " + ", ".join(bad).lower()) if bad else ""

    def init_rows(self) -> list[tuple[str, str, str]]:
        # (name, pass|fail|info|pending, value) for every start-up check.
        out = []
        for step, name in INIT_NAMES.items():
            if step in self.init:
                result, text = self.init[step]
                key = {defs.InitResult.PASS: "pass", defs.InitResult.FAIL: "fail",
                       defs.InitResult.INFO: "info"}.get(result, "pending")
            elif self.status and self.status["init_pass_mask"] & init_bit(step):
                key, text = "pass", "done"
            else:
                key, text = "pending", "waiting"
            out.append((name, key, text))
        return out

    def cards(self) -> list[CardData]:
        s = self.status
        if not s:
            return []
        adc_ok = self.flag(F.ADC_OK)
        adc_bad = s["pga_alm"] or s["ref_alm"]
        cards = [CardData(
            "Load cell ADC", "Fault" if adc_bad else ("Healthy" if adc_ok else "Not started"),
            "bad" if adc_bad else ("ok" if adc_ok else "off"), f"{s['adc_sps']:,}", "SPS",
            "ADS1262, gain 32, sinc4 filter",
            [Row("DRDY misses", f"{s['drdy_miss']:,}", "warn" if s["drdy_miss"] else ""),
             Row("PGA alarms", f"{s['pga_alm']:,}", "bad" if s["pga_alm"] else ""),
             Row("Reference alarms", f"{s['ref_alm']:,}", "bad" if s["ref_alm"] else ""),
             Row("ADC resets", f"{s['adc_resets']:,}", "warn" if s["adc_resets"] else "")])]
        sd_ok = self.flag(F.SD_OK)
        cards.append(CardData(
            "SD card", "Ready" if sd_ok else "Not ready", "ok" if sd_ok else "bad",
            f"{s['sd_free_mb'] / 1000:.1f}", "GB free",
            "Capturing" if self.flag(F.BURST_WRITING) else "Logging the session at 100 SPS",
            [Row("Last capture", f"BURST_{s['burst_number']:04d}" if s["burst_number"] else "none yet"),
             Row("Ring buffer", f"{s['ring_depth']} frames"),
             Row("Worst write stall", f"{s['sd_max_stall_ms']} ms",
                 "warn" if s["sd_max_stall_ms"] > 500 else ""),
             Row("Dropped frames", f"{s['ring_drops']:,}", "bad" if s["ring_drops"] else ""),
             Row("Write errors", f"{s['sd_write_errs']:,}", "bad" if s["sd_write_errs"] else "")]))
        key_on = self.flag(F.KEY_ON)
        low = self.flag(F.PYRO_LOW_WARN)
        cards.append(CardData(
            "Arm key and pyro bus", ("Low" if low else "Live") if key_on else "Safe",
            ("bad" if low else "warn") if key_on else "ok",
            f"{s['pyro_bus_mv'] / 1000:.1f}", "V",
            "Arm key is ON: the igniter supply is live" if key_on else "Arm key is OFF: no igniter power",
            [Row("Arm key", "ON" if key_on else "OFF", "warn" if key_on else ""),
             Row("Minimum to arm", "9.0 V"), Row("Low warning below", "10.5 V")]))
        j9, j10 = self.continuity()
        good = sum(c == defs.ContState.GOOD for c in (j9, j10))
        names = {0: "Unknown", 1: "Good", 2: "Open", 3: "Short"}
        tones = {0: "", 1: "ok", 2: "warn", 3: "bad"}
        cards.append(CardData(
            "Igniters", f"{good} of 2 ready" if key_on else "Key OFF",
            ("ok" if good == 2 else "warn" if good else "bad") if key_on else "off",
            "+".join(n for n, c in (("J9", j9), ("J10", j10)) if c == 1) or "None",
            "will fire" if good else "", "Channels with continuity at FIRE are the ones fired",
            [Row("J9", f"{names[j9]} · {_v(s['cont1_mv'])}", tones[j9]),
             Row("J10", f"{names[j10]} · {_v(s['cont2_mv'])}", tones[j10])]))
        rssi = s["rssi_neg_dbm"]
        rtt = self.rtt_ms or 0
        weak = rssi > 75
        cards.append(CardData(
            "Wireless link", "Weak" if weak else "Good", "warn" if weak else "ok",
            f"−{rssi}" if rssi else "—", "dBm", "ARROW-Stand network",
            [Row("Round trip", f"≤ {rtt} ms" if 0 < rtt < 10_000 else "—"),
             Row("Clients", f"{s['clients']} of {defs.MAX_CLIENTS}"),
             Row("Frames with bad CRC", f"{s['rx_crc_errs']:,}", "warn" if s["rx_crc_errs"] else ""),
             Row("Missing frames", f"{s['rx_seq_gaps']:,}", "warn" if s["rx_seq_gaps"] else "")]))
        up = s["uptime_ms"] // 1000
        bat_low = self.flag(F.BATTERY_LOW)
        cards.append(CardData(
            "Stand system", "Battery low" if bat_low else "Healthy", "warn" if bat_low else "ok",
            f"{up // 3600:02d}:{up % 3600 // 60:02d}:{up % 60:02d}", "uptime",
            f"Firmware {self.hello['fw_build']}" if self.hello else "",
            [Row("Main battery", _v(s["battery_mv"]), "warn" if bat_low else ""),
             Row("Free memory", f"{s['heap_free'] // 1000} KB"),
             Row("Lowest free memory", f"{s['heap_min'] // 1000} KB",
                 "warn" if s["heap_min"] < 20_000 else "")]))
        return cards
