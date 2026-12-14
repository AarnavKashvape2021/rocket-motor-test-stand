# StandView (what the UI shows) and CaptureStore (saving and analysing a burn), driven by
# the simulator so the numbers come from the same code paths the app uses.
import json

import numpy as np

from core.captures import CaptureStore, decode
from core.protocol_v3 import defs
from core.stand_view import StandView
from link_harness import Harness, fast_config

S = defs.State


def view_for(h: Harness) -> StandView:
    v = StandView()
    route = {"link": lambda d: v.on_link(d["up"], d["reason"]), "hello": v.on_hello,
             "status": v.on_status, "event": v.on_event, "init_step": v.on_init_step,
             "ack": v.on_ack, "role": lambda d: v.on_role(d["controller"]),
             "quiet": lambda d: v.on_quiet(d["on"])}
    for kind, data in h.events:
        if kind in route:
            route[kind](data)
    return v


def test_idle_stand_is_ready_to_arm_and_every_card_is_filled():
    h = Harness()
    h.boot()
    h.advance(1100)
    v = view_for(h)
    assert v.ready_to_arm() and v.why_not_ready() == ""
    assert v.tint_key() == "idle" and v.state_text()[0] == "IDLE"
    assert [c.name for c in v.cards()] == ["Load cell ADC", "SD card", "Arm key and pyro bus",
                                           "Igniters", "Wireless link", "Stand system"]
    assert [r[1] for r in v.init_rows()] == ["pass"] * 6 + ["info"]
    mean, lo, hi, n = v.force()
    assert n == 4800 and lo <= mean <= hi and abs(mean) < 5


def test_not_ready_says_why():
    h = Harness(fast_config(key_on=False))
    h.boot()
    h.advance(1100)
    v = view_for(h)
    assert not v.ready_to_arm()
    assert "arm key on" in v.why_not_ready() and "pyro bus" in v.why_not_ready()


def test_refusals_and_aborts_reach_the_activity_feed():
    h = Harness(fast_config(cont=[defs.ContState.OPEN, defs.ContState.OPEN]))
    h.boot()
    h.client.request_arm()
    h.pump()
    v = view_for(h)
    assert any(a.title == "Arm Request refused" and "continuity" in a.detail for a in v.activity)


def test_fault_tints_red_and_shows_the_failed_step():
    h = Harness(fast_config(fail_init_step=defs.InitStep.ADC_ID))
    h.run_until(lambda: h.model.state == S.FAULT)
    h.advance(1100)
    v = view_for(h)
    assert v.tint_key() == "red"
    assert dict((n, k) for n, k, _ in v.init_rows())["ADS1262 found"] == "fail"


def test_capture_store_saves_decodes_and_analyses_a_burn(tmp_path):
    h = Harness()
    h.boot()
    h.arm()
    h.client.fire()
    h.pump()
    h.run_until(lambda: h.model.burst_number == 1)
    store = CaptureStore(tmp_path)
    bin_ = h.model.files[(defs.FileKind.BURST_BIN, 1)]
    side = h.model.files[(defs.FileKind.BURST_JSON, 1)]
    assert store.add_file(defs.FileKind.BURST_BIN, 1, bin_, True) is None
    cap = store.add_file(defs.FileKind.BURST_JSON, 1, side, True)
    assert cap.verified and (cap.folder / "BURST_0001.bin").read_bytes() == bin_
    assert (cap.folder / "decoded.csv").exists()
    assert cap.result["motor_class"] == "J"
    assert 1300 < cap.result["peak_thrust_n"] < 1450
    assert abs(cap.result["peak_thrust_time_s"] - 0.5 - 0.11) < 0.05   # ignition delay 0.5 s
    assert cap.noise_before is not None and cap.noise_quiet is not None
    assert 0.3 < cap.noise_before < 0.8                                # sim noise 0.5 N rms
    again = store.open_folder(cap.folder)
    assert again.result["motor_class"] == "J"


def test_decode_handles_a_truncated_last_frame():
    meta = {"sample_rate_sps": 4800, "fire_start_t_us": 0, "tare_offset_counts": 0,
            "scale_n_per_count": 1.0}
    rec = np.zeros(2, dtype=[("magic", "<u4"), ("seq", "<u4"), ("t_us", "<u4"), ("count", "<u2"),
                             ("flags", "<u2"), ("s", "<i4", (1020,))])
    rec["magic"] = 0x46525241
    rec["count"] = 1020
    rec["s"][1] = 7
    rec["t_us"][1] = 212_500
    t, f = decode(rec.tobytes()[:-100], meta)          # the second frame is cut short
    assert len(t) == 1020 and json.dumps(float(f[0])) == "0.0"


def test_calibration_fit_recovers_the_bench_scale():
    from core.calibration_fit import fit_calibration
    # 24 Nov bench: 460.96 counts/g -> 2.1275e-5 N/count (memory: static fire 2 findings).
    pts = [(0, 3603), (519, 3603 + round(519 * 460.96)), (2045, 3603 + round(2045 * 460.96))]
    fit = fit_calibration(pts)
    assert abs(fit.counts_per_gram - 460.96) < 0.01
    assert abs(fit.scale_n_per_count - 2.1275e-5) < 2e-8
    assert fit.offset_counts == 3603 and fit.worst_g < 0.01


def test_calibration_fit_rejects_bad_input():
    import pytest
    from core.calibration_fit import fit_calibration
    with pytest.raises(ValueError):
        fit_calibration([(100, 5)])
    with pytest.raises(ValueError):
        fit_calibration([(100, 5), (100, 9)])
    with pytest.raises(ValueError):
        fit_calibration([(0, 1000), (500, 10)])
