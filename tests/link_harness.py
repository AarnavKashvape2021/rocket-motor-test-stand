# In-process harness: a StandClient talking to the StandModel through queues, on a fake
# clock. Used by the link/simulator tests; no sockets, no Qt, fully deterministic.
from __future__ import annotations

import itertools

from core.link.client import StandClient
from core.protocol_v3 import defs
from core.protocol_v3.codec import decode_payload
from core.protocol_v3.crypto import derive_key
from core.protocol_v3.frame import decode_frame
from sim.stand_model import SimConfig, StandModel

KEY = derive_key("correct horse battery staple")


def fast_config(**over) -> SimConfig:
    # pulse_ms stays 2000 here (the stand's is 5000): the pulse must end inside these short
    # capture windows, and the C++ test stand gets the same value (stand_impls.CppStand).
    base = dict(countdown_s=6, warn_s=2, capture_s=3, pretrigger_ms=1000, postburn_s=2, pulse_ms=2000,
                flush_ms=100, init_step_ms=50, quiet_max_ms=10_000, ignition_delay_s=0.5)
    base.update(over)
    return SimConfig(**base)


def frame_name(frame: bytes) -> str:
    return defs.MsgType(decode_frame(frame).type).name


class Clock:
    def __init__(self) -> None:
        self.t = 1_000

    def __call__(self) -> int:
        return self.t


class Harness:
    def __init__(self, cfg: SimConfig | None = None, client_key: bytes | None = KEY,
                 stand_key: bytes = KEY) -> None:
        self.clock = Clock()
        counter = itertools.count(1)
        rng = lambda n: bytes((next(counter) * 31 + i) & 0xFF for i in range(n))  # noqa: E731
        self.model = StandModel(cfg or fast_config(), stand_key, self.clock, rng=rng)
        self.events: list[tuple[str, dict]] = []
        self.s2c: list[bytes] = []
        self.c2s: list[bytes] = []
        self.sent_by_client: list[str] = []
        self.sent_by_stand: list[str] = []
        self.drop_c2s = False
        self.drop_s2c = False
        self.client = StandClient(self.c2s.append, self.clock, key=client_key,
                                  listener=lambda k, d: self.events.append((k, d)))
        self.client.connection_opened()
        self.cid = self.model.connect(self.s2c.append)
        self.pump()

    def pump(self) -> None:
        while self.s2c or self.c2s:
            while self.c2s:
                frame = self.c2s.pop(0)
                name = frame_name(frame)
                self.sent_by_client.append(name)
                drop = self.drop_c2s(name) if callable(self.drop_c2s) else self.drop_c2s
                if not drop:
                    self.model.receive(self.cid, frame)
            while self.s2c:
                frame = self.s2c.pop(0)
                self.sent_by_stand.append(frame_name(frame))
                if not self.drop_s2c:
                    self.client.feed(frame)

    def advance(self, ms: int, step: int = 20) -> None:
        end = self.clock.t + ms
        while self.clock.t < end:
            self.clock.t = min(end, self.clock.t + step)
            self.model.tick()
            self.client.tick()
            self.pump()

    def run_until(self, cond, limit_ms: int = 60_000, step: int = 20) -> None:
        waited = 0
        while not cond():
            if waited >= limit_ms:
                raise AssertionError(f"timed out; stand state {defs.State(self.model.state).name}")
            self.advance(step, step)
            waited += step

    def boot(self) -> None:
        self.run_until(lambda: self.model.state == defs.State.IDLE)

    def acks(self, command: str) -> list[dict]:
        return [d for k, d in self.events if k == "ack" and d["command"] == command]

    def kinds(self, kind: str) -> list[dict]:
        return [d for k, d in self.events if k == kind]

    def arm(self) -> None:
        self.client.request_arm(60)
        self.pump()
        assert self.model.state == defs.State.ARMED, self.acks("ARM") or self.acks("ARM_REQUEST")


def payload_fields(frame: bytes) -> dict:
    f = decode_frame(frame)
    return decode_payload(f.type, f.payload)[1]
