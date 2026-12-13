# Two implementations of the stand behind one interface, so scenario tests and the Monte
# Carlo runs exercise both the Python simulator and the firmware's C++ StandCore:
#   PyStand   desktop_app/sim/stand_model.py
#   CppStand  esp32_firmware/src/stand/stand_core.cpp via tests/stand_driver (g++ build)
from __future__ import annotations

import itertools
import shutil
import subprocess
import tempfile
from pathlib import Path

from core.protocol_v3 import defs
from link_harness import KEY, fast_config
from sim.stand_model import StandModel

ROOT = Path(__file__).resolve().parent.parent
GXX = shutil.which("g++")
_BUILD: Path | None = None


def build_driver() -> Path:
    global _BUILD
    if _BUILD is not None:
        return _BUILD
    src = ROOT / "esp32_firmware" / "src"
    out = Path(tempfile.mkdtemp(prefix="stand_driver_")) / "stand_driver.exe"
    cmd = [GXX, "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(src / "protocol"),
           "-I", str(src), str(ROOT / "tests" / "stand_driver" / "driver.cpp"),
           str(src / "stand" / "stand_core.cpp"), *map(str, sorted((src / "protocol").glob("*.cpp"))),
           "-o", str(out)]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(res.stderr)
    _BUILD = out
    return out


class PyStand:
    name = "py"

    def __init__(self, clock, **cfg) -> None:
        counter = itertools.count(1)
        rng = lambda n: bytes((next(counter) * 31 + i) & 0xFF for i in range(n))  # noqa: E731
        self.m = StandModel(fast_config(**cfg), KEY, clock, rng=rng)
        self._clock = clock

    def connect(self, send) -> int:
        return self.m.connect(send)

    def disconnect(self, cid: int) -> None:
        self.m.disconnect(cid)

    def receive(self, cid: int, frame: bytes) -> None:
        self.m.receive(cid, frame)

    def tick(self) -> None:
        self.m.tick()

    state = property(lambda self: self.m.state)
    quiet = property(lambda self: self.m.quiet)
    controller = property(lambda self: self.m.controller or 0)
    last_abort = property(lambda self: self.m.last_abort)
    fault_reason = property(lambda self: self.m.fault_reason)
    init_pass = property(lambda self: self.m.init_pass)
    burst_number = property(lambda self: self.m.burst_number)
    fire_count = property(lambda self: self.m.fire_count)
    pulse_live = property(lambda self: self.m.pulse_live())
    pulse_cut = property(lambda self: self.m._pulse_cut_ms)
    capture_open = property(lambda self: bool(self.m._burst_open_ms))

    def set_key(self, on: bool) -> None:
        self.m.set_key(on)

    def set_continuity(self, ch: int, st: int) -> None:
        self.m.set_continuity(ch, st)

    def set_bus(self, mv: int) -> None:
        self.m.cfg.bus_mv = mv

    def set_sd(self, ok: bool) -> None:
        self.m.cfg.sd_ok = ok

    def set_fail_step(self, step: int | None) -> None:
        self.m.cfg.fail_init_step = step

    def set_cutoff_broken(self, broken: bool) -> None:
        self.m.cfg.cutoff_broken = broken

    def close(self) -> None:
        pass


class CppStand:
    name = "cpp"

    def __init__(self, clock, countdown_s=6, warn_s=2, capture_s=3, pretrigger_ms=1000, postburn_s=2,
                 quiet_max_ms=10_000, init_step_ms=50, flush_ms=100, pulse_ms=2000, **cfg) -> None:
        self._clock = clock
        args = [countdown_s, warn_s, capture_s, pretrigger_ms, postburn_s, quiet_max_ms, init_step_ms, flush_ms,
                pulse_ms]
        self.p = subprocess.Popen([str(build_driver()), *map(str, args)], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, bufsize=1)
        self._sends: dict[int, object] = {}
        self._st = [defs.State.WAIT_LINK] + [0] * 13
        self._free = [1, 2, 3]
        for key, val in cfg.items():
            if key == "key_on":
                self._cmd(f"key {int(val)}")
            elif key == "cont":
                for ch, st in enumerate(val):
                    self._cmd(f"cont {ch} {int(st)}")
            elif key == "fail_init_step":
                self.set_fail_step(val)
            elif key == "sd_ok":
                self.set_sd(val)
            elif key == "bus_mv":
                self.set_bus(val)
            elif key == "cutoff_broken":
                self.set_cutoff_broken(val)

    def _cmd(self, line: str) -> None:
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()
        out = []
        while True:
            row = self.p.stdout.readline()
            if not row:
                raise RuntimeError("stand_driver exited")
            row = row.strip()
            if row == ".":
                break
            out.append(row)
        for row in out:
            if row.startswith("f "):
                _, cid, hexframe = row.split(" ", 2)
                send = self._sends.get(int(cid))
                if send:
                    send(bytes.fromhex(hexframe))
            elif row.startswith("st "):
                self._st = [int(x) for x in row.split()[1:]]

    def connect(self, send) -> int:
        cid = self._free.pop(0)
        self._sends[cid] = send
        self._cmd(f"c {cid}")
        return cid

    def disconnect(self, cid: int) -> None:
        self._cmd(f"d {cid}")
        self._sends.pop(cid, None)
        self._free.append(cid)

    def receive(self, cid: int, frame: bytes) -> None:
        self._cmd(f"r {cid} {frame.hex()}")

    def tick(self) -> None:
        self._cmd(f"k {self._clock()}")

    state = property(lambda self: self._st[0])
    quiet = property(lambda self: bool(self._st[1]))
    controller = property(lambda self: self._st[2])
    last_abort = property(lambda self: self._st[3])
    fault_reason = property(lambda self: self._st[4])
    init_pass = property(lambda self: self._st[5])
    capture_open = property(lambda self: bool(self._st[7]))
    burst_number = property(lambda self: self._st[8])
    fire_count = property(lambda self: self._st[9])
    pulse_live = property(lambda self: bool(self._st[10]))
    pulse_cut = property(lambda self: self._st[13])

    def set_key(self, on: bool) -> None:
        self._cmd(f"key {int(on)}")

    def set_continuity(self, ch: int, st: int) -> None:
        self._cmd(f"cont {ch} {int(st)}")

    def set_bus(self, mv: int) -> None:
        self._cmd(f"bus {mv}")

    def set_sd(self, ok: bool) -> None:
        self._cmd(f"sd {int(ok)}")

    def set_fail_step(self, step: int | None) -> None:
        self._cmd(f"fail {int(step or 0)}")

    def set_cutoff_broken(self, broken: bool) -> None:
        self._cmd(f"cutoff {int(broken)}")

    def close(self) -> None:
        if self.p.poll() is None:
            self.p.stdin.write("q\n")
            self.p.stdin.flush()
            self.p.wait(timeout=5)


IMPLS = {"py": PyStand, "cpp": CppStand}


class Session:
    # One StandClient talking to one stand implementation through queues, on a fake clock.
    # drop_c2s / drop_s2c: bool, or a predicate on the message name.
    def __init__(self, impl: str, client_key: bytes | None = KEY, **cfg) -> None:
        from core.link.client import StandClient
        from link_harness import Clock
        self.clock = Clock()
        self.stand = IMPLS[impl](self.clock, **cfg)
        self.events: list[tuple[str, dict]] = []
        self.s2c: list[bytes] = []
        self.c2s: list[bytes] = []
        self.sent_by_client: list[str] = []
        self.sent_by_stand: list[str] = []
        self.drop_c2s = False
        self.drop_s2c = False
        self.mangle_c2s = None          # optional callable(frame) -> frame | None
        self.mangle_s2c = None
        self.client = StandClient(self.c2s.append, self.clock, key=client_key,
                                  listener=lambda k, d: self.events.append((k, d)))
        self.client.connection_opened()
        self.cid = self.stand.connect(self.s2c.append)
        self.pump()

    @staticmethod
    def _name(frame: bytes) -> str:
        try:
            return defs.MsgType(frame[3]).name
        except (ValueError, IndexError):
            return "?"

    def _drop(self, rule, name: str) -> bool:
        return rule(name) if callable(rule) else bool(rule)

    def pump(self) -> None:
        for _ in range(10_000):
            if not (self.s2c or self.c2s):
                return
            while self.c2s:
                frame = self.c2s.pop(0)
                name = self._name(frame)
                self.sent_by_client.append(name)
                if self._drop(self.drop_c2s, name):
                    continue
                for f in ([self.mangle_c2s(frame)] if self.mangle_c2s else [frame]):
                    if f is not None:
                        self.stand.receive(self.cid, f)
            while self.s2c:
                frame = self.s2c.pop(0)
                name = self._name(frame)
                self.sent_by_stand.append(name)
                if self._drop(self.drop_s2c, name):
                    continue
                f = self.mangle_s2c(frame) if self.mangle_s2c else frame
                if f is not None:
                    self.client.feed(f)
        raise AssertionError("message storm: the queues never drained")

    def advance(self, ms: int, step: int = 20) -> None:
        end = self.clock.t + ms
        while self.clock.t < end:
            self.clock.t = min(end, self.clock.t + step)
            self.stand.tick()
            self.client.tick()
            self.pump()

    def run_until(self, cond, limit_ms: int = 60_000, step: int = 20) -> None:
        waited = 0
        while not cond():
            if waited >= limit_ms:
                raise AssertionError(f"timed out in state {defs.State(self.stand.state).name}")
            self.advance(step, step)
            waited += step

    def boot(self) -> None:
        self.run_until(lambda: self.stand.state == defs.State.IDLE)

    def arm(self) -> None:
        self.client.request_arm(60)
        self.pump()
        assert self.stand.state == defs.State.ARMED and self.client.session_nonce is not None

    def acks(self, command: str) -> list[dict]:
        return [d for k, d in self.events if k == "ack" and d["command"] == command]

    def kinds(self, kind: str) -> list[dict]:
        return [d for k, d in self.events if k == kind]

    def close(self) -> None:
        self.stand.close()
