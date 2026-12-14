#!/usr/bin/env python3
# Monte Carlo fault-injection campaign for the stand and the link (tests/mc_runner.py).
#
#     python tools/monte_carlo.py --sessions 1000            # both stands, all CPU cores
#     python tools/monte_carlo.py --sessions 200 --impl cpp --report out.md
#
# Each session draws its own faults from its seed, so any failure is reproducible with
#     python tools/monte_carlo.py --seed <n> --impl <py|cpp> --verbose
from __future__ import annotations

import argparse
import json
import os
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def _paths() -> None:
    for p in (ROOT / "desktop_app", ROOT / "tests", ROOT / "tools"):
        if str(p) not in sys.path:
            sys.path.insert(0, str(p))


def _one(args: tuple[int, str, bool]):
    _paths()
    from mc_runner import MCRun, Plan, clean_plan
    seed, impl, clean = args
    plan = clean_plan(seed) if clean else Plan.draw(seed)
    return MCRun(plan, impl).run()


def main(argv: list[str] | None = None) -> int:
    _paths()
    from mc_runner import Plan, signature, summarise
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--sessions", type=int, default=500)
    ap.add_argument("--first-seed", type=int, default=0)
    ap.add_argument("--impl", choices=["py", "cpp", "both"], default="both")
    ap.add_argument("--clean-compare", type=int, default=100, help="fault-free sessions compared py vs cpp")
    ap.add_argument("--seed", type=int, help="run one seed and print everything")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--report", type=Path)
    ap.add_argument("--workers", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args(argv)
    impls = ["py", "cpp"] if args.impl == "both" else [args.impl]

    if args.seed is not None:
        print(Plan.draw(args.seed))
        for impl in impls:
            o = _one((args.seed, impl, False))
            print(impl, json.dumps(o.__dict__, indent=1, default=str))
        return 0

    from stand_impls import build_driver
    if "cpp" in impls:
        build_driver()
    seeds = range(args.first_seed, args.first_seed + args.sessions)
    results, timing = {}, {}
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        for impl in impls:
            t0 = time.time()
            results[impl] = list(pool.map(_one, [(s, impl, False) for s in seeds], chunksize=4))
            timing[impl] = time.time() - t0
        mismatches = []
        if args.impl == "both" and args.clean_compare:
            cs = range(args.first_seed, args.first_seed + args.clean_compare)
            a = list(pool.map(_one, [(s, "py", True) for s in cs], chunksize=4))
            b = list(pool.map(_one, [(s, "cpp", True) for s in cs], chunksize=4))
            mismatches = [(x.seed, signature(x), signature(y)) for x, y in zip(a, b)
                          if signature(x) != signature(y) or x.violations or y.violations]

    summary = {impl: summarise(outs) for impl, outs in results.items()}
    bad = [(impl, o.seed, v) for impl, outs in results.items() for o in outs for v in o.violations]
    print(json.dumps(summary, indent=1))
    print(f"clean py-vs-cpp mismatches: {len(mismatches)}")
    for impl, seed, v in bad[:40]:
        print(f"  VIOLATION {impl} seed {seed}: {v}")
    if args.report:
        args.report.write_text(render_report(args, summary, timing, bad, mismatches), encoding="utf-8")
        print(f"report: {args.report}")
    return 1 if bad or mismatches else 0


def render_report(args, summary, timing, bad, mismatches) -> str:
    rows = ["| | " + " | ".join(summary) + " |", "|---|" + "---|" * len(summary)]
    for key in next(iter(summary.values())):
        rows.append(f"| {key} | " + " | ".join(str(summary[i][key]) for i in summary) + " |")
    rows.append("| run time (s) | " + " | ".join(f"{timing[i]:.0f}" for i in summary) + " |")
    lines = [f"# Monte Carlo fault injection: {args.sessions} sessions per stand", "",
             f"Seeds {args.first_seed}..{args.first_seed + args.sessions - 1}. "
             "Reproduce one with `python tools/monte_carlo.py --seed N --verbose`.", "", *rows, "",
             f"Fault-free sessions compared between the Python simulator and the C++ StandCore: "
             f"{args.clean_compare}, mismatches: {len(mismatches)}.", ""]
    if bad:
        lines += ["## Violations", ""] + [f"- {i} seed {s}: {v}" for i, s, v in bad[:200]]
    else:
        lines += ["No safety invariant was violated in any session."]
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    raise SystemExit(main())
