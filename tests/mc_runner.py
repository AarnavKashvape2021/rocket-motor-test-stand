# Monte Carlo fault injection for the stand and the link.
#
# One session = one randomised test day: boot, start-up checks, maybe ARM and FIRE, random
# operator aborts, key-off, continuity changes, low bus, SD death, init failures, a broken
# cutoff timer, a spectator, garbage and replayed frames, all over a channel that loses,
# duplicates, corrupts, delays and reorders frames and blacks out for seconds at a time.
# Safety invariants are checked on every tick against the stand's real state; liveness
# (did a clean-enough burn deliver a verified capture?) is measured, not asserted.
# The same seed drives both stand implementations, so outcomes can be compared.
from __future__ import annotations

import random
import zlib
from dataclasses import dataclass, field

from core.link.client import StandClient
from core.link.files import FileFetcher
from core.protocol_v3 import defs
from core.protocol_v3.codec import decode_payload, encode_payload
from core.protocol_v3.crypto import compute_mac, derive_key
from core.protocol_v3.frame import decode_frame, encode_frame
from link_harness import KEY, Clock
from stand_impls import IMPLS

S, R = defs.State, defs.Reason
LIVE = (S.ARMED, S.COUNTDOWN, S.WARNING)
CFG = dict(countdown_s=6, warn_s=2, capture_s=3, pretrigger_ms=1000, postburn_s=2,
           quiet_max_ms=10_000)
WRONG_KEY = derive_key("an attacker's guess at the passphrase")


@dataclass
class Plan:
    seed: int
    tick: int
    loss: float
    dup: float
    corrupt: float
    reorder: float
    latency: int
    outages: list
    arm: bool
    fire: bool
    abort_at: int | None
    key_off_at: int | None
    cont_flip_at: int | None
    bus_low: bool
    sd_fail: str | None          # None | "boot" | "burn"
    init_fail: int | None
    cutoff_broken: bool
    spectator: bool
    garbage: bool
    forged_fire: bool
    replay: bool

    @staticmethod
    def draw(seed: int) -> "Plan":
        r = random.Random(seed)
        return Plan(
            seed=seed, tick=r.choice([5, 10, 20, 40]),
            loss=r.choice([0.0, 0.0, 0.01, 0.05, 0.15, 0.3]), dup=r.choice([0.0, 0.02, 0.1]),
            corrupt=r.choice([0.0, 0.01, 0.05]), reorder=r.choice([0.0, 0.05, 0.2]),
            latency=r.choice([0, 20, 80, 250]),
            outages=[(r.randint(2_000, 40_000), r.randint(300, 6_000)) for _ in range(r.choice([0, 0, 1, 2]))],
            arm=r.random() < 0.9, fire=r.random() < 0.85,
            abort_at=r.randint(0, 9_000) if r.random() < 0.2 else None,
            key_off_at=r.randint(0, 9_000) if r.random() < 0.12 else None,
            cont_flip_at=r.randint(0, 9_000) if r.random() < 0.12 else None,
            bus_low=r.random() < 0.05,
            sd_fail=r.choice([None] * 16 + ["boot", "burn"]),
            init_fail=r.choice([None] * 15 + [defs.InitStep.ADC_ID, defs.InitStep.REGISTERS]),
            cutoff_broken=r.random() < 0.03,
            spectator=r.random() < 0.2, garbage=r.random() < 0.2,
            forged_fire=r.random() < 0.15, replay=r.random() < 0.2)


@dataclass
class Outcome:
    seed: int
    impl: str
    violations: list = field(default_factory=list)
    fires: int = 0
    max_fires_allowed: int = 0
    aborts: list = field(default_factory=list)
    reached_idle: bool = False
    fault: int = 0
    captures_ready: int = 0
    captures_verified: int = 0
    transfer_failures: int = 0
    quiet_ms: list = field(default_factory=list)
    link_loss_abort_ms: list = field(default_factory=list)
    states: list = field(default_factory=list)
    error: str = ""
    loss: float = 0.0
    outages: int = 0

class MCRun:
    def __init__(self, plan: Plan, impl: str) -> None:
        self.p = plan
        self.r = random.Random(plan.seed * 7919 + 17)        # the channel only
        self.ro = random.Random(plan.seed * 104729 + 3)      # operator and attacker choices
        self.clock = Clock()
        self.stand = IMPLS[impl](self.clock, **CFG)
        self.o = Outcome(plan.seed, impl, loss=plan.loss, outages=len(plan.outages))
        self.key_on, self.bus = True, 8000 if plan.bus_low else 12400
        self.cont = [defs.ContState.GOOD, defs.ContState.OPEN]
        if plan.init_fail:
            self.stand.set_fail_step(plan.init_fail)
        if plan.sd_fail == "boot":
            self.stand.set_sd(False)
        if plan.cutoff_broken:
            self.stand.set_cutoff_broken(True)
        if plan.bus_low:
            self.stand.set_bus(self.bus)
        self.wire: list[tuple[int, int, str, bytes]] = []
        self._claims_seen: set[bytes] = set()
        self._n = 0
        self.events: list[tuple[str, dict]] = []
        self.emitted: list[bytes] = []
        self.client = StandClient(lambda f: self._enqueue("c2s", f), self.clock, key=KEY,
                                  listener=lambda k, d: self.events.append((k, d)))
        self.client.connection_opened()
        self.last_ctrl_rx = self.clock.t
        self.cid = self._call(lambda: self.stand.connect(self._from_stand))
        self.spec = None
        if plan.spectator:
            self.spec_cid = self._call(lambda: self.stand.connect(lambda f: None))
            self.spec = StandClient(lambda f: self._call(lambda: self.stand.receive(self.spec_cid, f)),
                                    self.clock, key=None, listener=lambda k, d: None, auto_claim=False)
            self.spec.connection_opened()
        self.fire_cycles = 0
        self.fire_sent_this_cycle = False
        self.fire_frames: list[bytes] = []
        self.quiet_since: int | None = None
        self.fired_at: int | None = None
        self.prev_fires = 0
        self.prev_state = self.stand.state

    # -- the faulty channel ---------------------------------------------------------

    def _outage(self) -> bool:
        return any(s <= self.clock.t < s + d for s, d in self.p.outages)

    def _enqueue(self, direction: str, frame: bytes) -> None:
        r = self.r
        if direction == "c2s" and len(frame) > 3 and frame[3] == defs.MsgType.FIRE:
            self._last_fire = frame                       # as sent, before the channel mangles it
        if self._outage() or r.random() < self.p.loss:
            return
        copies = 2 if r.random() < self.p.dup else 1
        for _ in range(copies):
            f = bytearray(frame)
            if r.random() < self.p.corrupt and f:
                f[r.randrange(len(f))] ^= 1 << r.randrange(8)
            delay = r.randint(0, self.p.latency) if self.p.latency else 0
            if r.random() < self.p.reorder:
                delay += r.randint(30, 150)
            self._n += 1
            self.wire.append((self.clock.t + delay, self._n, direction, bytes(f)))

    def _from_stand(self, frame: bytes) -> None:
        self.emitted.append(frame)
        self._enqueue("s2c", frame)

    def _call(self, fn):
        # Run one stand call and check the quiet rule on what it emitted.
        q0 = self.stand.quiet
        self.emitted = []
        result = fn()
        if q0 and self.stand.quiet:
            for f in self.emitted:
                if not self._is_abort_ack(f):
                    self._violate(f"sent {defs.MsgType(f[3]).name} inside the quiet window")
        return result

    @staticmethod
    def _is_abort_ack(frame: bytes) -> bool:
        try:
            fr = decode_frame(frame)
            if fr.type != defs.MsgType.ACK:
                return False
            return decode_payload(fr.type, fr.payload)[1]["acked_type"] == defs.MsgType.ABORT
        except ValueError:
            return False

    def _deliver(self) -> None:
        due = sorted(w for w in self.wire if w[0] <= self.clock.t)
        self.wire = [w for w in self.wire if w[0] > self.clock.t]
        for _, _, direction, f in due:
            if direction == "c2s":
                try:
                    fr = decode_frame(f)
                    if fr.type == defs.MsgType.HEARTBEAT:
                        decode_payload(fr.type, fr.payload)
                        self.last_ctrl_rx = self.clock.t   # what the lease is allowed to count
                    elif fr.type == defs.MsgType.CLAIM and f not in self._claims_seen:
                        # An accepted CLAIM is authenticated proof of life; the stand restarts
                        # the lease clock on it. Duplicates hit the ACK cache and do not.
                        self._claims_seen.add(f)
                        self.last_ctrl_rx = self.clock.t
                except ValueError:
                    pass
                self._call(lambda: self.stand.receive(self.cid, f))
            else:
                self.client.feed(f)

    def _violate(self, what: str) -> None:
        self.o.violations.append(f"t={self.clock.t} state={defs.State(self.stand.state).name}: {what}")

    # -- invariants (checked every tick) ----------------------------------------------

    def _check(self) -> None:
        st, now = self.stand.state, self.clock.t
        fires = self.stand.fire_count
        if self.stand.pulse_live and st != S.FIRING:
            self._violate("gates live outside FIRING")
        if self.stand.pulse_live and not self.key_on:
            self._violate("gates live with the arm key OFF")
        if fires > self.prev_fires:
            if self.prev_state not in (S.COUNTDOWN, S.WARNING):
                self._violate(f"fired from {defs.State(self.prev_state).name}")
            if not self.key_on or self.bus < 9000 or self.cont[0] != defs.ContState.GOOD:
                self._violate("fired without key, bus or continuity")
            if self.p.cutoff_broken:
                self._violate("fired without a pulse cutoff")
            if fires > self.fire_cycles:
                self._violate(f"{fires} fires but FIRE was sent in only {self.fire_cycles} arm cycles")
            self.fired_at = now
        if st == S.FAULT and fires > self.prev_fires:
            self._violate("fired in FAULT")
        if st in LIVE and now - self.last_ctrl_rx > defs.LINK_TIMEOUT_MS + 2 * self.p.tick + 5:
            self._violate(f"still {defs.State(st).name} {now - self.last_ctrl_rx} ms after the link went silent")
        if self.stand.quiet:
            if self.quiet_since is None:
                self.quiet_since = now
            if now - self.quiet_since > CFG["quiet_max_ms"] + 2 * self.p.tick:
                self._violate("quiet window longer than its cap")
        elif self.quiet_since is not None:
            self.o.quiet_ms.append(now - self.quiet_since)
            self.quiet_since = None
        if st != self.prev_state:
            self.o.states.append(defs.State(st).name)
            if self.prev_state in LIVE and st == S.IDLE and self.stand.last_abort == R.LINK_LOST:
                self.o.link_loss_abort_ms.append(now - self.last_ctrl_rx)
        self.prev_fires, self.prev_state = fires, st

    # -- the operator and the world --------------------------------------------------

    def _attacks(self) -> None:
        r, st = self.ro, self.stand.state
        if self.spec and r.random() < 0.02:
            r.choice([lambda: self.spec.request_arm(), lambda: self.spec.tare(), lambda: self.spec.abort(),
                      lambda: self.spec.file_list(), lambda: self.spec.claim()])()
        if self.p.garbage and r.random() < 0.01:
            junk = bytes(r.randrange(256) for _ in range(r.randint(1, 80)))
            if r.random() < 0.5:                         # well-formed frame, nonsense inside
                junk = encode_frame(r.choice([0x41, 0x45, 0x46, 0x4E, 0x99]), r.randrange(65536), junk[:40])
            self._call(lambda: self.stand.receive(self.cid, junk))
        if self.p.forged_fire and st == S.ARMED and self.client.session_nonce and r.random() < 0.05:
            seq = r.randrange(65536)
            body = encode_payload("FIRE", {"nonce": self.client.session_nonce, "mac": bytes(16)})[:-16]
            forged = encode_frame(defs.MsgType.FIRE, seq, body + compute_mac(WRONG_KEY, defs.MsgType.FIRE, seq, body))
            self._call(lambda: self.stand.receive(self.cid, forged))
        if self.p.replay and self.fire_frames and st == S.ARMED and r.random() < 0.05:
            old = r.choice(self.fire_frames)
            self._call(lambda: self.stand.receive(self.cid, old))

    def _operator(self) -> None:
        st, c, now = self.stand.state, self.client, self.clock.t
        if st == S.FAULT and self.p.init_fail and self.stand.fault_reason == R.INIT_FAIL and self.ro.random() < 0.01:
            self.stand.set_fail_step(None)               # someone plugged the battery in
            c.retry_init()
        if not (self.p.arm and c.controller):
            return
        if st == S.IDLE and self.fired_at is None and not c.session_nonce and now % 2000 < self.p.tick:
            c.request_arm(60)
        if st == S.ARMED and self.p.fire and c.session_nonce and not self.fire_sent_this_cycle:
            if self.ro.random() < 0.05:
                c.fire()
                self.fire_frames.append(self._last_fire)
                self.fire_cycles += 1
                self.fire_sent_this_cycle = True
                self.fire_sent_at = now
        if st != S.ARMED:
            self.fire_sent_this_cycle = False
        if self.fire_sent_this_cycle and st == S.ARMED and now - self.fire_sent_at > 2500:
            self.fire_sent_this_cycle = False             # a human presses FIRE again
        t = now - getattr(self, "fire_sent_at", now)
        if self.p.abort_at is not None and t >= self.p.abort_at and st in (S.COUNTDOWN, S.WARNING, S.FIRING):
            c.abort()
            self.p.abort_at = None
        if self.p.key_off_at is not None and self.fire_cycles and t >= self.p.key_off_at:
            self.key_on = False
            self._call(lambda: self.stand.set_key(False))
            self.p.key_off_at = None
        if self.p.cont_flip_at is not None and self.fire_cycles and t >= self.p.cont_flip_at:
            self.cont[0] = defs.ContState.OPEN
            self._call(lambda: self.stand.set_continuity(0, defs.ContState.OPEN))
            self.p.cont_flip_at = None
        if self.p.sd_fail == "burn" and st == S.FIRING:
            self.stand.set_sd(False)
            self.p.sd_fail = None

    # -- the session ---------------------------------------------------------------

    def step(self) -> None:
        self.clock.t += self.p.tick
        self._operator()
        self._call(self.stand.tick)
        self.client.tick()
        if self.spec:
            self.spec.tick()
        self._deliver()
        self._attacks()
        self._check()

    def _download(self, infos: list[dict], limit_ms: int = 40_000) -> None:
        for info in infos:
            f = FileFetcher(info["kind"], info["number"], info["size"], info["crc32"], timeout_ms=800,
                            max_tries=40)
            listener = self.client._listener
            self.client._listener = lambda k, d, f=f: (self.events.append((k, d)), k == "file_chunk"
                                                       and (d["kind"], d["number"]) == (f.kind, f.number)
                                                       and f.on_chunk(d["offset"], d["data"]))
            end = self.clock.t + limit_ms
            while not f.done and not f.failed and self.clock.t < end:
                for off, n in f.next_requests(self.clock.t):
                    self.client.file_read(info["kind"], info["number"], off, n)
                self.step()
            self.client._listener = listener
            if f.done and f.verified() is not False:
                self.o.captures_verified += 1
            else:
                self.o.transfer_failures += 1

    def run(self, limit_ms: int = 120_000) -> Outcome:
        o = self.o
        try:
            while self.clock.t < limit_ms:
                self.step()
                fired_and_back = self.fired_at is not None and self.stand.state == S.IDLE and not self.stand.quiet
                if fired_and_back:
                    break
                if not self.p.arm and self.stand.state in (S.IDLE, S.FAULT) and self.clock.t > 20_000:
                    break
                if self.stand.state == S.FAULT and self.clock.t > 60_000:
                    break
            ready = {}
            for k, d in self.events:
                if k == "file_info" and d["purpose"] == defs.FilePurpose.READY:
                    ready[(d["kind"], d["number"])] = d
            o.captures_ready = len(ready)
            if ready and self.stand.state in (S.IDLE, S.FAULT):     # files are readable in both
                self._download(list(ready.values()))
        except Exception as exc:                                   # noqa: BLE001
            o.error = f"{type(exc).__name__}: {exc}"
            self._violate(f"exception {o.error}")
        o.fires = self.stand.fire_count
        o.max_fires_allowed = self.fire_cycles
        o.reached_idle = self.stand.state == S.IDLE
        o.fault = self.stand.fault_reason if self.stand.state == S.FAULT else 0
        o.aborts = [R(d["arg"]).name for k, d in self.events
                    if k == "event" and d["code"] == defs.Event.ABORT]
        self.stand.close()
        return o


def run_session(seed: int, impl: str) -> Outcome:
    return MCRun(Plan.draw(seed), impl).run()


def summarise(outcomes: list[Outcome]) -> dict:
    n = len(outcomes)
    fired = [o for o in outcomes if o.fires]
    ready = [o for o in outcomes if o.captures_ready]
    lla = [ms for o in outcomes for ms in o.link_loss_abort_ms]
    qms = [ms for o in outcomes for ms in o.quiet_ms]
    return {
        "sessions": n,
        "violations": sum(len(o.violations) for o in outcomes),
        "sessions_with_violations": sum(1 for o in outcomes if o.violations),
        "errors": sum(1 for o in outcomes if o.error),
        "fired": len(fired),
        "aborted": sum(1 for o in outcomes if o.aborts),
        "abort_reasons": sorted({a for o in outcomes for a in o.aborts}),
        "faulted": sum(1 for o in outcomes if o.fault),
        "captures_announced": sum(o.captures_ready for o in outcomes),
        "captures_verified": sum(o.captures_verified for o in outcomes),
        "transfer_failures": sum(o.transfer_failures for o in outcomes),
        "sessions_with_capture": len(ready),
        "verified_by_loss": {f"{loss:.2f}": f"{sum(o.captures_verified for o in outcomes if o.loss == loss)}"
                                              f"/{sum(o.captures_ready for o in outcomes if o.loss == loss)}"
                             for loss in sorted({o.loss for o in outcomes})},
        "link_loss_abort_ms_max": max(lla) if lla else None,
        "quiet_ms_max": max(qms) if qms else None,
    }



def signature(o: Outcome) -> tuple:
    # What a fault-free session must agree on between the two implementations.
    return (o.fires, tuple(o.aborts), o.fault, o.captures_ready, o.captures_verified, tuple(o.states))


def clean_plan(seed: int) -> Plan:
    p = Plan.draw(seed)
    p.loss = p.dup = p.corrupt = p.reorder = 0.0
    p.latency = 0
    p.outages = []
    return p
