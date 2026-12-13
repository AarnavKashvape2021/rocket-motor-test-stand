# StandModel: the ARROW stand's protocol v3 behaviour, as the wireless spec describes it.
#
# Pure: the owner injects a millisecond clock, registers each connection with a send
# callback, passes every received message to receive() and calls tick() every ~10-50 ms.
# The firmware's C++ (esp32_firmware/src/stand/) implements the same rules; when one
# changes, change the other and its tests.
#
# Boot:     WAIT_LINK until a client holds the controller lease, then INIT runs the
#           start-up checks one by one (INIT_STEP each), then IDLE or FAULT.
# Firing:   IDLE -ARM-> ARMED -FIRE-> COUNTDOWN -> WARNING (last warn_s) -> FIRING (T-0)
#           -> POSTBURN (capture_s after T-0) -> IDLE (postburn_s later).
# Quiet:    from T-0 until the burst file is closed (cap quiet_max_ms) the stand sends
#           nothing except the ACK to an ABORT.
from __future__ import annotations

import os
import time
import zlib
from collections import OrderedDict
from dataclasses import dataclass, field
from typing import Callable

from core.protocol_v3 import defs
from core.protocol_v3.codec import CodecError, decode_payload, encode_payload
from core.protocol_v3.crypto import nonce_matches, verify_mac
from core.protocol_v3.fields import init_bit, pack_cont_state
from core.protocol_v3.frame import FrameError, decode_frame, encode_frame

from . import burst as burstmod

S, R, A, E = defs.State, defs.Reason, defs.AckResult, defs.Event
OK = (A.OK, R.NONE)
ACK_CACHE = 8                    # retries recognised per client, as in stand_core.h


@dataclass
class SimConfig:
    countdown_s: int = 30
    warn_s: int = 5
    arm_window_s: int = 60
    pulse_ms: int = 5000                # the stand's DEFAULT_FIRE_PULSE_MS; must end inside capture_s
    capture_s: int = 12
    pretrigger_ms: int = defs.PRETRIGGER_MS
    postburn_s: int = 20
    quiet_max_ms: int = defs.QUIET_MAX_MS
    flush_ms: int = 300                 # SD close + sidecar after the capture window
    init_step_ms: int = 400
    sample_rate: int = 4800
    ignition_delay_s: float = 1.0
    key_on: bool = True
    bus_mv: int = 12400
    battery_mv: int = 12100
    cont: list = field(default_factory=lambda: [defs.ContState.GOOD, defs.ContState.OPEN])
    sd_ok: bool = True
    fail_init_step: int | None = None   # an InitStep that fails, to exercise FAULT
    cutoff_broken: bool = False         # the pulse cutoff timer cannot be armed at T-0
    tare: int = 3603
    scale: float = 2.1275e-5
    noise_n: float = 0.5


@dataclass
class _Client:
    cid: int
    send: Callable[[bytes], None]
    seq_out: int = 0
    last_hb_ms: int = 0
    echo_ms: int = 0
    last_rx_seq: int | None = None
    acks: OrderedDict = field(default_factory=OrderedDict)    # seq -> ACK fields


class StandModel:
    def __init__(self, cfg: SimConfig, key: bytes, clock_ms: Callable[[], int],
                 rng: Callable[[int], bytes] = os.urandom, session: int = 56) -> None:
        self.cfg, self.key, self._now, self._rng = cfg, key, clock_ms, rng
        self.session = session
        self.state = S.WAIT_LINK
        self.clients: dict[int, _Client] = {}
        self._next_cid = 1
        self.controller: int | None = None
        self.files: dict[tuple[int, int], bytes] = {}
        self.next_burst = 1
        self.burst_number = 0
        self.reboot_requested = False
        self._boot_ms = clock_ms()
        self._reset_run_state()
        self.rx_crc_errs = 0
        self.rx_seq_gaps = 0
        self.unix_s = 0
        self.fire_count = 0             # times the gates actually went live
        self.gate_mask = 0
        self._pulse_until = 0
        self.files[(defs.FileKind.SESSION_CSV, session)] = b"t_us,raw_counts,force_n,event\n"

    def _reset_run_state(self) -> None:
        now = self._now()
        self.fault_reason = R.NONE
        self.last_abort = R.NONE
        self.init_pass = 0
        self.init_fail = 0
        self.adc_started = False
        self._init_step = 0
        self._init_due = 0
        self._claim_nonces: dict[int, bytes] = {}
        self._arm_nonce: bytes | None = None
        self._arm_nonce_expiry = 0
        self.session_nonce: bytes | None = None
        self.fire_mask = 0
        self._t0_ms = 0               # planned ignition instant
        self._window_ms = 0           # arm window deadline
        self._burst_open_ms = 0       # pre-trigger start
        self._postburn_end_ms = 0
        self._pulse_cut_ms = 0
        self.quiet = False
        self._quiet_start_ms = 0
        self._quiet_grace_until = 0
        self._close_burst_ms = 0
        self._transfer_until = 0
        self._next_status_ms = now
        self._state_since = now

    # -- connections -----------------------------------------------------------

    def connect(self, send: Callable[[bytes], None]) -> int:
        if len(self.clients) >= defs.MAX_CLIENTS:
            raise ConnectionRefusedError("stand already has MAX_CLIENTS clients")
        cid = self._next_cid
        self._next_cid += 1
        c = _Client(cid, send, last_hb_ms=self._now())
        self.clients[cid] = c
        self._send(c, "HELLO", self._hello(c))
        return cid

    def disconnect(self, cid: int) -> None:
        self.clients.pop(cid, None)
        self._claim_nonces.pop(cid, None)
        if self.controller == cid:
            self._lease_lost()

    def _lease_lost(self) -> None:
        self.controller = None
        if self.state in (S.ARMED, S.COUNTDOWN, S.WARNING):
            self._abort(R.LINK_LOST)
        self._broadcast_event(E.CONTROLLER_CHANGED, 0)

    # -- sending ---------------------------------------------------------------

    def _frame(self, c: _Client, name: str, fields: dict) -> bytes:
        seq = c.seq_out
        c.seq_out = (c.seq_out + 1) & 0xFFFF
        return encode_frame(defs.MESSAGES[name]["type"], seq, encode_payload(name, fields))

    def _send(self, c: _Client, name: str, fields: dict, force: bool = False) -> bytes | None:
        if self.quiet and not force:
            return None
        frame = self._frame(c, name, fields)
        c.send(frame)
        return frame

    def _broadcast(self, name: str, fields: dict) -> None:
        for c in list(self.clients.values()):
            self._send(c, name, fields)

    def _broadcast_event(self, code: int, arg: int) -> None:
        self._broadcast("EVENT", {"t_us": (self._now() * 1000) & 0xFFFFFFFF, "code": code,
                                  "arg": arg})

    # -- receiving -------------------------------------------------------------

    _NO_LEASE = {"HEARTBEAT", "CLAIM_REQUEST", "CLAIM", "GET_STATUS"}

    def receive(self, cid: int, data: bytes) -> None:
        c = self.clients.get(cid)
        if c is None:
            return
        try:
            frame = decode_frame(data)
            name, fields = decode_payload(frame.type, frame.payload)
        except FrameError:
            self.rx_crc_errs += 1
            return
        except CodecError:
            self._ack(c, data[3] if len(data) > 3 else 0, _seq_of(data), A.BAD_LENGTH, R.NONE)
            return
        if defs.MESSAGES[name]["dir"] != "client":
            return
        if c.last_rx_seq is not None and frame.seq != ((c.last_rx_seq + 1) & 0xFFFF):
            self.rx_seq_gaps += 1
        c.last_rx_seq = frame.seq
        if name == "HEARTBEAT":
            # Only a well-formed HEARTBEAT proves the link is alive (see stand_core.cpp).
            c.last_hb_ms = self._now()
            c.echo_ms = fields["client_ms"]
            return
        if frame.seq in c.acks:                       # a retry of something already done
            cached = c.acks[frame.seq]
            self._resend_nonce(c, frame.type, cached)
            if not self.quiet or cached["acked_type"] == defs.MsgType.ABORT:
                c.send(self._frame(c, "ACK", cached))
            return
        if name not in self._NO_LEASE and self.controller != cid:
            self._ack(c, frame.type, frame.seq, A.NOT_CONTROLLER, R.NONE)
            return
        handler = getattr(self, "_cmd_" + name.lower())
        result = handler(c, frame.seq, fields, frame.payload)
        if result is not None:
            self._ack(c, frame.type, frame.seq, *result)

    def _ack(self, c: _Client, msg_type: int, seq: int, result: int, detail: int) -> None:
        # Inside the quiet window only the ACK to an ABORT is sent: an operator's abort is
        # worth one short transmission. Other ACKs are dropped (the client is told to wait).
        fields = {"acked_seq": seq, "acked_type": msg_type, "result": result, "detail": detail}
        if not self.quiet or msg_type == defs.MsgType.ABORT:
            c.send(self._frame(c, "ACK", fields))
        c.acks[seq] = fields
        while len(c.acks) > ACK_CACHE:
            c.acks.popitem(last=False)

    def _resend_nonce(self, c: _Client, msg_type: int, cached: dict) -> None:
        # A retried CLAIM_REQUEST / ARM_REQUEST gets the SAME nonce again (see resendNonce in
        # stand_core.cpp for why never a fresh one). Monte Carlo seed 2268.
        if cached["acked_type"] != msg_type or cached["result"] != A.OK:
            return
        if msg_type == defs.MsgType.CLAIM_REQUEST and c.cid in self._claim_nonces and self.controller is None:
            self._send(c, "NONCE", {"purpose": defs.NoncePurpose.CLAIM, "nonce": self._claim_nonces[c.cid],
                                    "expires_ms": defs.ARM_NONCE_TTL_MS})
        elif (msg_type == defs.MsgType.ARM_REQUEST and self._arm_nonce is not None
              and self._now() < self._arm_nonce_expiry and self.state == S.IDLE and self.controller == c.cid):
            self._send(c, "NONCE", {"purpose": defs.NoncePurpose.ARM, "nonce": self._arm_nonce,
                                    "expires_ms": self._arm_nonce_expiry - self._now()})

    # -- commands: each returns (result, detail) for the ACK, or None for no ACK ------

    def _cmd_claim_request(self, c, seq, f, payload):
        if self.controller not in (None, c.cid):
            return A.BUSY, R.NONE
        nonce = self._rng(defs.NONCE_LEN)
        self._claim_nonces[c.cid] = nonce
        self._send(c, "NONCE", {"purpose": defs.NoncePurpose.CLAIM, "nonce": nonce,
                                "expires_ms": defs.ARM_NONCE_TTL_MS})
        return OK

    def _cmd_claim(self, c, seq, f, payload):
        if self.controller not in (None, c.cid):
            return A.BUSY, R.NONE
        if not verify_mac(self.key, defs.MsgType.CLAIM, seq, payload):
            return A.BAD_AUTH, R.NONE
        if not nonce_matches(self._claim_nonces.pop(c.cid, None), f["nonce"]):
            return A.BAD_NONCE, R.NONE
        self.controller = c.cid
        c.last_hb_ms = self._now()
        self._broadcast_event(E.CONTROLLER_CHANGED, c.cid)
        if self.state == S.WAIT_LINK:
            self._start_init()
        return OK

    def _cmd_release(self, c, seq, f, payload):
        if self.state not in (S.IDLE, S.FAULT):
            return A.BAD_STATE, R.NONE
        self.controller = None
        self._broadcast_event(E.CONTROLLER_CHANGED, 0)
        return OK

    def _cmd_arm_request(self, c, seq, f, payload):
        if self.state != S.IDLE:
            return A.BAD_STATE, R.NONE
        block = self._arm_block()
        if block != R.NONE:
            return A.REJECTED, block
        self._arm_nonce = self._rng(defs.NONCE_LEN)
        self._arm_nonce_expiry = self._now() + defs.ARM_NONCE_TTL_MS
        self._send(c, "NONCE", {"purpose": defs.NoncePurpose.ARM, "nonce": self._arm_nonce,
                                "expires_ms": defs.ARM_NONCE_TTL_MS})
        return OK

    def _cmd_arm(self, c, seq, f, payload):
        if self.state != S.IDLE:
            return A.BAD_STATE, R.NONE
        if not verify_mac(self.key, defs.MsgType.ARM, seq, payload):
            return A.BAD_AUTH, R.NONE
        if self._arm_nonce is None or not nonce_matches(self._arm_nonce, f["nonce"]):
            return A.BAD_NONCE, R.NONE
        if self._now() >= self._arm_nonce_expiry:
            self._arm_nonce = None
            return A.BAD_NONCE, R.NONCE_EXPIRED
        block = self._arm_block()
        if block != R.NONE:
            return A.REJECTED, block
        self.session_nonce, self._arm_nonce = self._arm_nonce, None
        window_s = f["arm_window_s"] or self.cfg.arm_window_s
        self._window_ms = self._now() + min(window_s, 300) * 1000
        self._set_state(S.ARMED)
        self._broadcast_event(E.ARMED, window_s)
        return OK

    def _cmd_fire(self, c, seq, f, payload):
        if self.state != S.ARMED:
            return A.BAD_STATE, R.NONE
        if not verify_mac(self.key, defs.MsgType.FIRE, seq, payload):
            return A.BAD_AUTH, R.NONE
        if not nonce_matches(self.session_nonce, f["nonce"]):
            return A.BAD_NONCE, R.NONE
        block = self._fire_block()
        if block != R.NONE:
            return A.REJECTED, block
        self.fire_mask = self._good_mask()
        self._t0_ms = self._now() + self.cfg.countdown_s * 1000
        self._set_state(S.COUNTDOWN)
        self._broadcast_event(E.COUNTDOWN_START, self.cfg.countdown_s * 1000)
        return OK

    def _cmd_abort(self, c, seq, f, payload):
        live = (S.ARMED, S.COUNTDOWN, S.WARNING, S.FIRING)
        if self.state not in live:
            return OK                                   # nothing to abort: a harmless no-op
        if not nonce_matches(self.session_nonce, f["nonce"]):
            return A.BAD_NONCE, R.NONE
        if self.state == S.FIRING:
            self._cut_pulse()
        else:
            self._abort(R.CLIENT_ABORT)
        return OK

    def _cmd_tare(self, c, seq, f, payload):
        if self.state != S.IDLE or not self.adc_started:
            return A.BAD_STATE, R.NONE
        self.cfg.tare = self._raw_now()
        return OK

    def _cmd_set_calib(self, c, seq, f, payload):
        if self.state != S.IDLE:
            return A.BAD_STATE, R.NONE
        if not f["scale"] > 0:
            return A.REJECTED, R.NONE
        self.cfg.tare, self.cfg.scale = f["offset"], f["scale"]
        return OK

    def _cmd_get_status(self, c, seq, f, payload):
        self._send(c, "STATUS", self._status(c))
        return OK

    def _cmd_retry_init(self, c, seq, f, payload):
        if self.state != S.FAULT or self.fault_reason != R.INIT_FAIL or self.adc_started:
            return A.BAD_STATE, R.NONE
        self._start_init()
        return OK

    def _cmd_reboot(self, c, seq, f, payload):
        if self.state not in (S.IDLE, S.FAULT):
            return A.BAD_STATE, R.NONE
        self.reboot_requested = True
        return OK

    def _cmd_set_time(self, c, seq, f, payload):
        self.unix_s = f["unix_s"]
        return OK

    FILE_STATES = (S.IDLE, S.POSTBURN, S.FAULT)   # nothing live: files may be read

    def _cmd_file_list(self, c, seq, f, payload):
        if self.state not in self.FILE_STATES:
            return A.BAD_STATE, R.NONE
        items = sorted(self.files.items())
        for i, ((kind, number), blob) in enumerate(items):
            self._send(c, "FILE_INFO", {"kind": kind, "number": number, "size": len(blob),
                                        "crc32": self._known_crc(kind, number),
                                        "purpose": defs.FilePurpose.LISTING,
                                        "index": i, "total": len(items)})
        return OK

    def _cmd_file_read(self, c, seq, f, payload):
        if self.state not in self.FILE_STATES:
            return A.BAD_STATE, R.NONE
        blob = self.files.get((f["kind"], f["number"]))
        if blob is None:
            return A.REJECTED, R.NONE
        off, n = f["offset"], f["len"]
        if n == 0 or n > defs.FILE_CHUNK_MAX or off > len(blob):
            return A.BAD_LENGTH, R.NONE
        data = blob[off:off + n]
        self._transfer_until = self._now() + 2000
        self._send(c, "FILE_CHUNK", {"kind": f["kind"], "number": f["number"], "offset": off,
                                     "n": len(data), "data": list(data)})
        return None

    def _known_crc(self, kind: int, number: int) -> int:
        # Listing does not read files; the burst .bin's CRC is known from its sidecar.
        if kind == defs.FileKind.BURST_BIN and (kind, number) in self.files:
            return zlib.crc32(self.files[(kind, number)]) & 0xFFFFFFFF
        return 0

    # -- guards ----------------------------------------------------------------

    def _good_mask(self) -> int:
        if not self.cfg.key_on:
            return 0
        return sum(1 << i for i, s in enumerate(self.cfg.cont) if s == defs.ContState.GOOD)

    def _arm_block(self) -> int:
        if not self.adc_started or self.state == S.FAULT:
            return R.NOT_READY
        if not self.cfg.sd_ok:
            return R.SD_FAIL
        if self._now() < self._transfer_until:
            return R.TRANSFER_ACTIVE
        return self._fire_block()

    def _fire_block(self) -> int:
        if not self.cfg.key_on:
            return R.KEY_OFF
        if self.cfg.bus_mv < 9000:
            return R.PYRO_LOW
        if self._good_mask() == 0:
            return R.NO_CONTINUITY
        return R.NONE

    # -- state machine -----------------------------------------------------------

    def _set_state(self, s: int) -> None:
        if s == self.state:
            return
        self.state = s
        self._state_since = self._now()
        for c in list(self.clients.values()):            # tell everyone at once
            self._send(c, "STATUS", self._status(c))

    def _start_init(self) -> None:
        self.init_pass = self.init_fail = 0
        self.fault_reason = R.NONE
        self._init_step = defs.InitStep.SD
        self._init_due = self._now() + self.cfg.init_step_ms
        self._set_state(S.INIT)

    def _init_values(self, step: int) -> tuple[int, int]:
        return {defs.InitStep.SD: (29600, 0), defs.InitStep.ADC_ID: (1, 0),
                defs.InitStep.SYOCAL: (-1312440, 0), defs.InitStep.TARE: (self.cfg.tare, 2),
                defs.InitStep.REGISTERS: (0, 0), defs.InitStep.ADC_RATE: (4810, 0),
                defs.InitStep.SENSE: (self.cfg.bus_mv if self.cfg.key_on else 0,
                                      pack_cont_state(*self._cont_now()))}[step]

    def _run_init_step(self) -> None:
        step = self._init_step
        failed = step == self.cfg.fail_init_step or (step == defs.InitStep.SD and not self.cfg.sd_ok)
        value, value2 = self._init_values(step)
        result = defs.InitResult.FAIL if failed else (
            defs.InitResult.INFO if step == defs.InitStep.SENSE else defs.InitResult.PASS)
        self._broadcast("INIT_STEP", {"step": step, "result": result, "value": value, "value2": value2})
        if failed:
            self.init_fail |= init_bit(step)
            self.fault_reason = R.INIT_FAIL
            self._set_state(S.FAULT)
            self._broadcast_event(E.FAULT, step)
            return
        self.init_pass |= init_bit(step)
        if step == defs.InitStep.ADC_RATE:
            self.adc_started = True
        if step == defs.InitStep.SENSE:
            self._set_state(S.IDLE)
            self._broadcast_event(E.INIT_DONE, self.init_pass)
            return
        self._init_step = step + 1
        self._init_due = self._now() + self.cfg.init_step_ms

    def _abort(self, reason: int) -> None:
        # forceSafe(): gates low, window revoked, back to IDLE.
        self._pulse_until = 0
        self.last_abort = reason
        self.session_nonce = self._arm_nonce = None
        if self._burst_open_ms:
            self._finish_burst()                          # keep what the stand saw
        self._set_state(S.IDLE)
        self._broadcast_event(E.ABORT, reason)

    def _cut_pulse(self) -> None:
        if self.pulse_live():
            self._pulse_cut_ms = self._now()
            self._pulse_until = self._now()

    def pulse_live(self) -> bool:
        return self._now() < self._pulse_until

    def _raise_fault(self, reason: int) -> None:
        self._pulse_until = 0
        if self._burst_open_ms:
            self._finish_burst()
        self.session_nonce = self._arm_nonce = None
        self.fault_reason = reason
        self._set_state(S.FAULT)
        self._broadcast_event(E.FAULT, reason)

    def _begin_quiet(self) -> None:
        self._broadcast_event(E.QUIET_START, self.cfg.quiet_max_ms)
        self.quiet = True
        self._quiet_start_ms = self._now()

    def _end_quiet(self) -> None:
        self.quiet = False
        now = self._now()
        self._quiet_grace_until = now + defs.QUIET_RESUME_GRACE_MS
        self._broadcast_event(E.QUIET_END, now - self._quiet_start_ms)
        if self._burst_open_ms and self.cfg.sd_ok:
            self._finish_burst()
        self._burst_open_ms = 0
        self._next_status_ms = now
        for c in list(self.clients.values()):
            self._send(c, "STATUS", self._status(c))

    def _finish_burst(self) -> None:
        cfg, now = self.cfg, self._now()
        number = self.next_burst
        self.next_burst += 1
        self.burst_number = number
        open_ms, self._burst_open_ms = self._burst_open_ms, 0
        blob = burstmod.make_burst(cfg.sample_rate, (now - open_ms) / 1000.0, open_ms * 1000,
                                   self._t0_ms * 1000, cfg.ignition_delay_s, cfg.tare, cfg.scale,
                                   cfg.noise_n, seed=number)
        cut_us = self._pulse_cut_ms * 1000 if self._pulse_cut_ms else 0
        side = burstmod.make_sidecar(self.session, number, cfg.sample_rate, blob, open_ms * 1000,
                                     self._t0_ms * 1000, cfg.pulse_ms, self.fire_mask, cfg.tare,
                                     cfg.scale, cut_us, self.unix_s)
        self.files[(defs.FileKind.BURST_BIN, number)] = blob
        self.files[(defs.FileKind.BURST_JSON, number)] = side
        self._broadcast_event(E.BURST_CLOSED, number)
        for kind, data in ((defs.FileKind.BURST_BIN, blob), (defs.FileKind.BURST_JSON, side)):
            self._broadcast("FILE_INFO", {"kind": kind, "number": number, "size": len(data),
                                          "crc32": zlib.crc32(data) & 0xFFFFFFFF,
                                          "purpose": defs.FilePurpose.READY, "index": 0, "total": 2})

    def tick(self) -> None:
        now, cfg = self._now(), self.cfg
        st = self.state
        if st == S.INIT and now >= self._init_due:
            self._run_init_step()
        elif st == S.ARMED:
            if not cfg.key_on:
                self._abort(R.KEY_OFF)
            elif now >= self._window_ms:
                self._abort(R.WINDOW_EXPIRED)
        elif st in (S.COUNTDOWN, S.WARNING):
            remaining = self._t0_ms - now
            if not cfg.key_on:
                self._abort(R.KEY_OFF)
            elif self.fire_mask & ~self._good_mask():
                self._abort(R.CONTINUITY_LOST)
            else:
                if st == S.COUNTDOWN and remaining <= cfg.warn_s * 1000:
                    self._set_state(S.WARNING)
                    self._broadcast_event(E.WARNING, remaining)
                if remaining <= cfg.pretrigger_ms and not self._burst_open_ms:
                    self._burst_open_ms = now           # pre-trigger: capture starts at T-2 s
                if remaining <= 0:
                    if cfg.cutoff_broken:                # no hardware cutoff: never energise
                        self._raise_fault(R.CUTOFF_TIMER)
                        return
                    self._pulse_cut_ms = 0
                    self.fire_count += 1
                    self.gate_mask = self.fire_mask
                    self._pulse_until = now + cfg.pulse_ms
                    self._set_state(S.FIRING)
                    self._broadcast_event(E.IGNITION, self.fire_mask)
                    self._begin_quiet()
        elif st == S.FIRING:
            if not cfg.key_on:
                self._cut_pulse()
            if now >= self._t0_ms + cfg.capture_s * 1000:
                self._postburn_end_ms = now + cfg.postburn_s * 1000
                self._close_burst_ms = now + cfg.flush_ms
                self._set_state(S.POSTBURN)
        elif st == S.POSTBURN and not self.quiet and now >= self._postburn_end_ms:
            self._set_state(S.IDLE)
            self._broadcast_event(E.POSTBURN_END, 0)
        # The burst closes (and quiet ends) only if the card is still working; a dead card
        # leaves the stand quiet until the cap, as on the board.
        closed = self._close_burst_ms and now >= self._close_burst_ms and cfg.sd_ok
        if self.quiet and (closed or now - self._quiet_start_ms >= cfg.quiet_max_ms):
            self._close_burst_ms = 0
            self._end_quiet()
        self._check_lease(now)
        if not self.quiet and now >= self._next_status_ms:
            self._next_status_ms = now + 1000 // defs.STATUS_HZ
            for c in list(self.clients.values()):
                self._send(c, "STATUS", self._status(c))

    def _check_lease(self, now: int) -> None:
        if self.controller is None or self.quiet:
            return
        c = self.clients.get(self.controller)
        deadline = max(c.last_hb_ms + defs.LINK_TIMEOUT_MS, self._quiet_grace_until) if c else 0
        if now >= deadline:
            self._lease_lost()

    # -- what the stand reports -------------------------------------------------

    def _cont_now(self) -> tuple[int, int]:
        if not self.cfg.key_on:
            return defs.ContState.UNKNOWN, defs.ContState.UNKNOWN
        return self.cfg.cont[0], self.cfg.cont[1]

    def _raw_now(self) -> int:
        wobble = ((self._now() // 1000) % 7 - 3) * 12
        return self.cfg.tare + wobble

    def _hello(self, c: _Client) -> dict:
        cfg = self.cfg
        return {"proto": defs.VERSION, "fw_build": 20261211, "mac": bytes.fromhex("246f28a1b2c3"),
                "client_id": c.cid, "role": int(self.controller == c.cid), "state": self.state,
                "sample_rate": cfg.sample_rate, "countdown_s": cfg.countdown_s, "warn_s": cfg.warn_s,
                "arm_window_s": cfg.arm_window_s, "pulse_ms": cfg.pulse_ms, "capture_s": cfg.capture_s,
                "pretrigger_ms": cfg.pretrigger_ms, "postburn_s": cfg.postburn_s,
                "quiet_max_ms": cfg.quiet_max_ms, "cal_offset": cfg.tare, "cal_scale": cfg.scale,
                "max_clients": defs.MAX_CLIENTS}

    def _remaining_ms(self) -> int:
        now, st = self._now(), self.state
        if st == S.ARMED:
            return max(0, self._window_ms - now)
        if st in (S.COUNTDOWN, S.WARNING):
            return max(0, self._t0_ms - now)
        if st == S.FIRING:
            return max(0, self._t0_ms + self.cfg.capture_s * 1000 - now)
        if st == S.POSTBURN:
            return max(0, self._postburn_end_ms - now)
        return 0

    def _status(self, c: _Client) -> dict:
        cfg, F = self.cfg, defs.StatusFlag
        bits = {F.KEY_ON: cfg.key_on, F.SD_OK: cfg.sd_ok, F.ADC_OK: self.adc_started,
                F.BURST_WRITING: bool(self._burst_open_ms), F.YOU_ARE_CONTROLLER: self.controller == c.cid,
                F.CONTROLLER_PRESENT: self.controller is not None,
                F.TRANSFER_ACTIVE: self._now() < self._transfer_until, F.FAULT: self.state == S.FAULT,
                F.PYRO_LOW_WARN: cfg.key_on and cfg.bus_mv < 10500, F.QUIET: self.quiet,
                F.BATTERY_LOW: cfg.battery_mv < 10500,
                F.READY_TO_ARM: self.state == S.IDLE and self._arm_block() == R.NONE}
        j9, j10 = self._cont_now()
        cont_mv = [cfg.bus_mv - 500 if s == defs.ContState.GOOD else 400 for s in (j9, j10)]
        raw = self._raw_now()
        spread = int(3 * cfg.noise_n / cfg.scale)
        running = self.adc_started
        return {"uptime_ms": (self._now() - self._boot_ms) & 0xFFFFFFFF, "state": self.state,
                "flags": sum(1 << b for b, on in bits.items() if on),
                "state_remaining_ms": self._remaining_ms(), "fault_reason": self.fault_reason,
                "last_abort_reason": self.last_abort, "init_pass_mask": self.init_pass,
                "init_fail_mask": self.init_fail, "lc_n": cfg.sample_rate if running else 0,
                "lc_mean": raw if running else 0, "lc_min": raw - spread if running else 0,
                "lc_max": raw + spread if running else 0, "tare_offset": cfg.tare,
                "cal_scale": cfg.scale, "adc_sps": 4810 if running else 0, "drdy_miss": 0,
                "pga_alm": 0, "ref_alm": 0, "adc_resets": 0, "sd_free_mb": 29600 if cfg.sd_ok else 0,
                "sd_write_errs": 0, "ring_drops": 0, "ring_depth": 2 if running else 0,
                "sd_max_stall_ms": 38, "burst_number": self.burst_number,
                "pyro_bus_mv": cfg.bus_mv if cfg.key_on else 0, "battery_mv": cfg.battery_mv,
                "cont_state": pack_cont_state(j9, j10), "cont1_mv": cont_mv[0] if cfg.key_on else 0,
                "cont2_mv": cont_mv[1] if cfg.key_on else 0, "rssi_neg_dbm": 58,
                "clients": len(self.clients), "rx_crc_errs": self.rx_crc_errs & 0xFFFF,
                "rx_seq_gaps": self.rx_seq_gaps & 0xFFFF, "echo_client_ms": c.echo_ms,
                "heap_free": 61000, "heap_min": 54000}

    # -- simulator controls (the stand's physical inputs) ------------------------

    def set_key(self, on: bool) -> None:
        if on != self.cfg.key_on:
            self.cfg.key_on = on
            self._broadcast_event(E.KEY_ON if on else E.KEY_OFF, self.cfg.bus_mv if on else 0)

    def set_continuity(self, channel: int, state: int) -> None:
        if self.cfg.cont[channel] != state:
            self.cfg.cont[channel] = state
            self._broadcast_event(E.CONTINUITY_CHANGED, pack_cont_state(*self._cont_now()))


def _seq_of(data: bytes) -> int:
    return int.from_bytes(data[4:6], "little") if len(data) >= 6 else 0


def wall_clock_ms() -> int:
    return int(time.monotonic() * 1000)
