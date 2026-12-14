# A fixed slice of the Monte Carlo campaign (tools/monte_carlo.py), so the suite keeps the
# safety invariants and the bugs the campaign found. The full campaign is run by hand:
#     python tools/monte_carlo.py --sessions 5000 --clean-compare 500
import shutil

import pytest

from mc_runner import MCRun, Plan, clean_plan, run_session, signature

needs_gpp = pytest.mark.skipif(shutil.which("g++") is None, reason="g++ not installed")
IMPLS = ["py", pytest.param("cpp", marks=needs_gpp)]
SESSIONS = {"py": 120, "cpp": 24}

# Seeds that found bugs, kept as regressions:
#   35    a CRC-valid garbage frame refreshed the C++ lease
#   2268  ten NONCEs lost in a row after a blackout: control never came back, capture stranded
REGRESSIONS = [35, 2268]


@pytest.mark.parametrize("impl", IMPLS)
def test_faulty_sessions_never_break_a_safety_invariant(impl):
    bad = []
    for seed in range(SESSIONS[impl]):
        o = run_session(seed, impl)
        bad += [f"seed {seed}: {v}" for v in o.violations]
        assert not o.error, f"seed {seed}: {o.error}"
    assert not bad, "\n".join(bad[:20])


@pytest.mark.parametrize("impl", IMPLS)
@pytest.mark.parametrize("seed", REGRESSIONS)
def test_regression_seeds(impl, seed):
    o = run_session(seed, impl)
    assert not o.violations and not o.error
    assert o.transfer_failures == 0 and o.captures_verified == o.captures_ready


@needs_gpp
def test_fault_free_sessions_match_between_the_simulator_and_the_firmware_core():
    diffs = []
    for seed in range(40):
        a, b = MCRun(clean_plan(seed), "py").run(), MCRun(clean_plan(seed), "cpp").run()
        if signature(a) != signature(b) or a.violations or b.violations:
            diffs.append(f"seed {seed} ({Plan.draw(seed).tick} ms tick): py {signature(a)} cpp {signature(b)}")
    assert not diffs, "\n".join(diffs)
