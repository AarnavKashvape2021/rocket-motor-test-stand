# StandClient: the desktop side of one protocol v3 connection, without any I/O.
#
# The owner hands it a send(bytes) callback and a millisecond clock, feeds it every
# received frame with feed(), and calls tick() often (every 50 ms is plenty). It reports
# what happened through listener(kind, data). Kinds:
#   link       {"up": bool, "reason": str}
#   hello      HELLO fields            status     STATUS fields
#   event      EVENT fields            init_step  INIT_STEP fields
#   role       {"controller": bool}    quiet      {"on": bool, "until_ms": int|None}
#   ack        {"command", "seq", "result", "detail"} (result "TIMEOUT" if never ACKed)
#   file_info  FILE_INFO fields        file_chunk FILE_CHUNK fields, data as bytes
#   rx_error   {"reason": str}
#
# Safety rules carried here (remote-link spec 6.2, wireless spec 8-9):
#   - FIRE is never retried. Every other command is retried up to ACK_RETRIES times with
#     the same seq and bytes, so the stand's de-duplication can recognise it.
#   - Heartbeats stop during the quiet window and the silence alarm is suspended until
#     QUIET_MAX_MS plus a grace period after QUIET_START.
#   - CLAIM_REQUEST / ARM_REQUEST are ACKed separately from their NONCE. If the ACK comes but
#     the NONCE does not, the request is re-sent byte for byte (so the stand sees a retry and
#     sends the same nonce again, never a fresh one), up to ACK_RETRIES times. A nonce is used
#     once however many copies arrive.
from __future__ import annotations

from dataclasses import dataclass
from typing import Callable

from ..protocol_v3 import defs
from ..protocol_v3.codec import CodecError, decode_payload, encode_payload
from ..protocol_v3.crypto import compute_mac
from ..protocol_v3.frame import FrameError, decode_frame, encode_frame

# Client-side timing that is not part of the wire contract.
STAND_SILENCE_MS = 3500      # STATUS comes every 1 s; three missed in a row = link down
QUIET_GRACE_MS = 3000        # extra wait past QUIET_MAX_MS before calling the link lost
RECLAIM_MS = 2000            # at most one automatic re-claim attempt this often
NONCE_WAIT_MS = defs.ACK_TIMEOUT_MS   # after an OK ACK, how long to wait for its NONCE
ZERO_NONCE = bytes(defs.NONCE_LEN)

Listener = Callable[[str, dict], None]


def _enum_name(enum, value: int, prefix: str) -> str:
    try:
        return enum(value).name
    except ValueError:
        return f"{prefix}_{value:#04x}"


@dataclass
class _Pending:
    name: str
    frame: bytes
    sent_ms: int
    tries: int


@dataclass
class _NonceWait:
    name: str                 # CLAIM_REQUEST or ARM_REQUEST
    seq: int
    frame: bytes              # re-sent unchanged so the stand answers it as a retry
    acked_ms: int | None = None   # None until the request's OK ACK arrives
    tries: int = 0


class StandClient:
    def __init__(self, send: Callable[[bytes], None], clock_ms: Callable[[], int],
                 key: bytes | None = None, listener: Listener | None = None,
                 auto_claim: bool = True) -> None:
        self._send_raw = send
        self._now = clock_ms
        self.key = key
        self._listener = listener or (lambda kind, data: None)
        self.auto_claim = auto_claim
        self.connected = False
        self._reset()

    # -- connection lifecycle ------------------------------------------------

    def _reset(self) -> None:
        self._seq = 0
        self._pending: dict[int, _Pending] = {}
        self.hello: dict | None = None
        self.status: dict | None = None
        self.state: int | None = None
        self.controller = False
        self.session_nonce: bytes | None = None
        self._pending_arm_nonce: bytes | None = None
        self._nonce_wait: dict[int, _NonceWait] = {}      # NoncePurpose -> outstanding request
        self._used_nonces: dict[int, bytes] = {}          # NoncePurpose -> last nonce acted on
        self._last_claim_ms = -RECLAIM_MS
        self._arm_window_s = 60
        self._last_rx_ms = 0
        self._last_hb_ms = 0
        self._quiet_until_ms: int | None = None
        self._silent_reported = False
        self._last_rx_seq: int | None = None
        self.rx_seq_gaps = 0
        self.rx_errors = 0

    def connection_opened(self) -> None:
        self._reset()
        self.connected = True
        now = self._now()
        self._last_rx_ms = now
        self._last_hb_ms = now - defs.HEARTBEAT_MS
        self._listener("link", {"up": True, "reason": "open"})

    def connection_closed(self, reason: str = "closed") -> None:
        if not self.connected:
            return
        self.connected = False
        self._pending.clear()
        self.controller = False
        self._listener("link", {"up": False, "reason": reason})

    @property
    def quiet(self) -> bool:
        return self._quiet_until_ms is not None

    # -- receive ---------------------------------------------------------------

    def feed(self, data: bytes) -> None:
        # One WebSocket message = one frame.
        try:
            frame = decode_frame(data)
            name, fields = decode_payload(frame.type, frame.payload)
        except (FrameError, CodecError) as exc:
            self.rx_errors += 1
            self._listener("rx_error", {"reason": getattr(exc, "reason", str(exc))})
            return
        self._last_rx_ms = self._now()
        self._silent_reported = False
        if self._last_rx_seq is not None and frame.seq != ((self._last_rx_seq + 1) & 0xFFFF):
            self.rx_seq_gaps += 1
        self._last_rx_seq = frame.seq
        handler = getattr(self, "_on_" + name.lower(), None)
        if handler is not None:
            handler(fields)

    def _on_hello(self, f: dict) -> None:
        self.hello = f
        self.state = f["state"]
        self._set_controller(f["role"] == defs.Role.CONTROLLER)
        self._listener("hello", f)
        if self.auto_claim and not self.controller and self.key is not None:
            self.claim()

    def _on_status(self, f: dict) -> None:
        self.status = f
        self._set_state(f["state"])
        self._set_controller(bool(f["flags"] & (1 << defs.StatusFlag.YOU_ARE_CONTROLLER)))
        self._listener("status", f)
        # Control can be lost without the connection closing (a blackout longer than the
        # 1.5 s lease). Take it back once nobody else holds it; the stand has already
        # aborted anything that was live. Found by the Monte Carlo runs.
        free = not f["flags"] & (1 << defs.StatusFlag.CONTROLLER_PRESENT)
        if (self.auto_claim and self.key is not None and not self.controller and free
                and self._now() - self._last_claim_ms >= RECLAIM_MS
                and not any(p.name in ("CLAIM_REQUEST", "CLAIM") for p in self._pending.values())):
            self.claim()

    def _on_event(self, f: dict) -> None:
        code = f["code"]
        if code == defs.Event.QUIET_START:
            cap = (self.hello or {}).get("quiet_max_ms", defs.QUIET_MAX_MS)
            self._quiet_until_ms = self._now() + cap + QUIET_GRACE_MS
            self._listener("quiet", {"on": True, "until_ms": self._quiet_until_ms})
        elif code == defs.Event.QUIET_END:
            self._end_quiet()
        elif code in (defs.Event.ABORT, defs.Event.DISARMED, defs.Event.POSTBURN_END):
            self.session_nonce = None
        self._listener("event", f)

    def _on_nonce(self, f: dict) -> None:
        purpose, nonce = f["purpose"], bytes(f["nonce"])
        self._nonce_wait.pop(purpose, None)
        if self._used_nonces.get(purpose) == nonce:
            return                       # a copy (channel duplicate, or the answer to a retry)
        self._used_nonces[purpose] = nonce
        if purpose == defs.NoncePurpose.CLAIM and self.controller:
            return
        if f["purpose"] == defs.NoncePurpose.CLAIM:
            self._send("CLAIM", {"nonce": f["nonce"]}, mac=True)
        elif f["purpose"] == defs.NoncePurpose.ARM:
            self._pending_arm_nonce = f["nonce"]
            self._send("ARM", {"nonce": f["nonce"], "arm_window_s": self._arm_window_s}, mac=True)

    def _on_ack(self, f: dict) -> None:
        p = self._pending.pop(f["acked_seq"], None)
        # Never trust the numbers to be known: a NAK for a garbage frame carries its raw type.
        name = p.name if p else _enum_name(defs.MsgType, f["acked_type"], "TYPE")
        ok = f["result"] == defs.AckResult.OK
        for purpose, w in list(self._nonce_wait.items()):
            if w.seq == f["acked_seq"] and w.name == name:
                if ok:
                    if w.acked_ms is None:
                        w.acked_ms = self._now()
                else:
                    del self._nonce_wait[purpose]
        if ok and name == "CLAIM":
            self._set_controller(True)
        if ok and name == "ARM":
            self.session_nonce = getattr(self, "_pending_arm_nonce", None)
        if ok and name == "RELEASE":
            self._set_controller(False)
        self._listener("ack", {"command": name, "seq": f["acked_seq"],
                               "result": _enum_name(defs.AckResult, f["result"], "RESULT"),
                               "detail": f["detail"]})

    def _on_init_step(self, f: dict) -> None:
        self._listener("init_step", f)

    def _on_file_info(self, f: dict) -> None:
        self._listener("file_info", f)

    def _on_file_chunk(self, f: dict) -> None:
        f = dict(f, data=bytes(f["data"]))
        self._listener("file_chunk", f)

    def _set_controller(self, on: bool) -> None:
        if on != self.controller:
            self.controller = on
            self._listener("role", {"controller": on})

    def _set_state(self, state: int) -> None:
        self.state = state
        if state in (defs.State.IDLE, defs.State.POSTBURN, defs.State.FAULT):
            self.session_nonce = None
        if self.quiet and state not in (defs.State.FIRING,):
            self._end_quiet()

    def _end_quiet(self) -> None:
        if self._quiet_until_ms is not None:
            self._quiet_until_ms = None
            self._last_rx_ms = self._now()
            self._listener("quiet", {"on": False, "until_ms": None})

    # -- send ------------------------------------------------------------------

    def _send(self, name: str, fields: dict | None = None, mac: bool = False,
              track: bool = True) -> int | None:
        if not self.connected:
            return None
        fields = dict(fields or {})
        msg_type = defs.MESSAGES[name]["type"]
        seq = self._seq
        self._seq = (self._seq + 1) & 0xFFFF
        if mac:
            if self.key is None:
                raise RuntimeError(f"{name} needs the control key")
            fields["mac"] = bytes(defs.MAC_LEN)
            body = encode_payload(name, fields)[:-defs.MAC_LEN]
            payload = body + compute_mac(self.key, msg_type, seq, body)
        else:
            payload = encode_payload(name, fields)
        frame = encode_frame(msg_type, seq, payload)
        if track:
            self._pending[seq] = _Pending(name, frame, self._now(), 0)
        self._send_raw(frame)
        return seq

    def tick(self) -> None:
        if not self.connected:
            return
        now = self._now()
        if self._quiet_until_ms is not None and now >= self._quiet_until_ms:
            # The stand never came back from its quiet window.
            self._quiet_until_ms = None
            self._listener("quiet", {"on": False, "until_ms": None})
        if not self.quiet and now - self._last_hb_ms >= defs.HEARTBEAT_MS:
            self._last_hb_ms = now
            self._send("HEARTBEAT", {"client_ms": now & 0xFFFFFFFF}, track=False)
        for seq, p in list(self._pending.items()):
            if now - p.sent_ms < defs.ACK_TIMEOUT_MS:
                continue
            if p.name != "FIRE" and p.tries < defs.ACK_RETRIES and not self.quiet:
                p.tries += 1
                p.sent_ms = now
                self._send_raw(p.frame)          # same seq, same bytes
                continue
            if p.name == "ABORT" and self.quiet:
                continue                         # keep it; the stand ACKs when it can
            del self._pending[seq]
            for purpose, w in list(self._nonce_wait.items()):
                if w.seq == seq:
                    del self._nonce_wait[purpose]
            self._listener("ack", {"command": p.name, "seq": seq, "result": "TIMEOUT", "detail": 0})
        self._check_nonce_waits(now)
        if (not self.quiet and not self._silent_reported
                and now - self._last_rx_ms >= STAND_SILENCE_MS):
            self._silent_reported = True
            self._listener("link", {"up": False, "reason": "silent"})

    def _check_nonce_waits(self, now: int) -> None:
        for purpose, w in list(self._nonce_wait.items()):
            if w.acked_ms is None or now - w.acked_ms < NONCE_WAIT_MS:
                continue
            wanted = (not self.controller) if w.name == "CLAIM_REQUEST" else (
                self.state == defs.State.IDLE and self.session_nonce is None)
            if not wanted:
                del self._nonce_wait[purpose]
            elif w.tries < defs.ACK_RETRIES and not self.quiet:
                w.tries += 1
                w.acked_ms = now                 # wait again for the retry's answer
                self._send_raw(w.frame)
            else:
                del self._nonce_wait[purpose]
                self._listener("ack", {"command": w.name, "seq": w.seq, "result": "TIMEOUT", "detail": 0,
                                       "message": "the stand's code never arrived"})

    def _track_nonce(self, name: str, purpose: int, seq: int | None) -> int | None:
        if seq is not None:
            self._nonce_wait[purpose] = _NonceWait(name, seq, self._pending[seq].frame)
        return seq

    # -- commands (each returns the seq it used, or None when not connected) ---

    def claim(self) -> int | None:
        self._last_claim_ms = self._now()
        return self._track_nonce("CLAIM_REQUEST", defs.NoncePurpose.CLAIM, self._send("CLAIM_REQUEST"))

    def release(self) -> int | None:
        return self._send("RELEASE")

    def request_arm(self, window_s: int = 60) -> int | None:
        self._arm_window_s = window_s
        return self._track_nonce("ARM_REQUEST", defs.NoncePurpose.ARM, self._send("ARM_REQUEST"))

    def fire(self) -> int | None:
        if self.session_nonce is None:
            raise RuntimeError("not armed: no session nonce")
        return self._send("FIRE", {"nonce": self.session_nonce}, mac=True)

    def abort(self) -> int | None:
        # Allowed in any state; in IDLE the stand ACKs it as a no-op.
        return self._send("ABORT", {"nonce": self.session_nonce or ZERO_NONCE})

    def tare(self) -> int | None:
        return self._send("TARE")

    def set_calib(self, offset: int, scale: float) -> int | None:
        return self._send("SET_CALIB", {"offset": offset, "scale": scale})

    def retry_init(self) -> int | None:
        return self._send("RETRY_INIT")

    def reboot(self) -> int | None:
        return self._send("REBOOT")

    def get_status(self) -> int | None:
        return self._send("GET_STATUS")

    def set_time(self, unix_s: int, ms: int = 0) -> int | None:
        return self._send("SET_TIME", {"unix_s": unix_s & 0xFFFFFFFF, "ms": ms})

    def file_list(self) -> int | None:
        return self._send("FILE_LIST")

    def file_read(self, kind: int, number: int, offset: int, length: int) -> int | None:
        # Answered by FILE_CHUNK (or a NAK); FileFetcher owns the retries.
        return self._send("FILE_READ", {"kind": kind, "number": number, "offset": offset,
                                        "len": length}, track=False)
