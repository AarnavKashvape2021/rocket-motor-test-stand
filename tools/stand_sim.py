#!/usr/bin/env python3
# Run a simulated ARROW stand on this computer, so the desktop app can be used and tested
# without the board:
#
#     python tools/stand_sim.py                      # ws://127.0.0.1:8765, passphrase below
#     python tools/stand_sim.py --fast               # short countdown and capture
#     python tools/stand_sim.py --fail-init ADC_ID   # start-up check fails (try Retry init)
#     python tools/stand_sim.py --no-continuity      # ARM is refused: no igniter continuity
#
# In the app: Settings > Stand address = 127.0.0.1:8765, and the same control passphrase.
from __future__ import annotations

import argparse
import signal
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "desktop_app"))

from PyQt6.QtCore import QCoreApplication, QTimer  # noqa: E402

from core.protocol_v3 import defs  # noqa: E402
from core.protocol_v3.crypto import derive_key  # noqa: E402
from sim.stand_model import SimConfig, StandModel, wall_clock_ms  # noqa: E402
from sim.ws_server import SimServer  # noqa: E402

DEFAULT_PASSPHRASE = "arrow simulator passphrase"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Simulated ARROW stand (protocol v3 over WebSocket)")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--passphrase", default=DEFAULT_PASSPHRASE)
    ap.add_argument("--fast", action="store_true", help="10 s countdown, 4 s capture, 5 s post-burn")
    ap.add_argument("--fail-init", choices=[s.name for s in defs.InitStep])
    ap.add_argument("--no-continuity", action="store_true")
    ap.add_argument("--key-off", action="store_true", help="arm key starts OFF")
    args = ap.parse_args(argv)

    key = derive_key(args.passphrase)

    def make_model() -> StandModel:
        cfg = SimConfig()
        if args.fast:
            cfg.countdown_s, cfg.capture_s, cfg.postburn_s = 10, 4, 5
        if args.fail_init:
            cfg.fail_init_step = defs.InitStep[args.fail_init]
        if args.no_continuity:
            cfg.cont = [defs.ContState.OPEN, defs.ContState.OPEN]
        cfg.key_on = not args.key_off
        return StandModel(cfg, key, wall_clock_ms)

    app = QCoreApplication(sys.argv[:1])
    server = SimServer(make_model, port=args.port)
    server.log.connect(lambda line: print(f"[sim] {line}", flush=True))
    print(f"[sim] ARROW stand simulator on ws://127.0.0.1:{server.port}  "
          f"passphrase: {args.passphrase!r}. Ctrl+C to stop.", flush=True)
    signal.signal(signal.SIGINT, lambda *_: app.quit())
    poke = QTimer()
    poke.timeout.connect(lambda: None)   # lets Python see Ctrl+C while Qt waits
    poke.start(200)
    code = app.exec()
    server.close()
    return code


if __name__ == "__main__":
    raise SystemExit(main())
