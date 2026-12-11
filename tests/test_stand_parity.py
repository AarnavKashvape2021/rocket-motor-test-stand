# Every safety and link scenario, run against BOTH the Python simulator and the firmware's
# C++ StandCore (through tests/stand_driver). A rule that holds in one but not the other
# fails here, so the simulator the app is tested against cannot drift from the firmware.
import shutil

import pytest

from core.link.files import FileFetcher
from core.protocol_v3 import defs
from core.protocol_v3.crypto import derive_key
from stand_impls import Session

S, R, A = defs.State, defs.Reason, defs.AckResult
IMPLS = ["py", pytest.param("cpp", marks=pytest.mark.skipif(shutil.which("g++") is None,
                                                             reason="g++ not installed"))]


@pytest.fixture(params=IMPLS)
def impl(request):
    return request.param


@pytest.fixture
def session(impl):
    made = []

    def make(**kw):
        s = Session(impl, **kw)
        made.append(s)
        return s
    yield make
    for s in made:
        s.close()


def fire_to_quiet(s):
    s.boot()
    s.arm()
    s.client.fire()
    s.pump()
    s.run_until(lambda: s.stand.quiet)


def test_boot_waits_for_control_then_passes_init(session):
    s = session(client_key=None)
    s.advance(2000)
    assert s.stand.state == S.WAIT_LINK
    s = session()
    s.boot()
    assert s.stand.init_pass == 0x7F and len(s.kinds("init_step")) == 7


def test_wrong_key_cannot_claim(session):
    s = session(client_key=derive_key("not the stand passphrase"))
    s.advance(500)
    assert s.acks("CLAIM")[0]["result"] == "BAD_AUTH" and s.stand.state == S.WAIT_LINK


def test_full_burn_fires_once_goes_quiet_and_delivers_verified_files(session):
    s = session()
    fire_to_quiet(s)
    assert s.stand.fire_count == 1
    mark = len(s.sent_by_stand)
    s.run_until(lambda: not s.stand.quiet)
    assert s.sent_by_stand[mark] == "EVENT"                     # QUIET_END is the first word
    ready = [d for d in s.kinds("file_info") if d["purpose"] == defs.FilePurpose.READY]
    assert len(ready) == 2
    for info in ready:
        f = FileFetcher(info["kind"], info["number"], info["size"], info["crc32"])
        s.client._listener = (lambda k, d, f=f: (s.events.append((k, d)),
                                                  k == "file_chunk" and f.on_chunk(d["offset"], d["data"])))
        while not f.done:
            for off, n in f.next_requests(s.clock.t):
                s.client.file_read(info["kind"], info["number"], off, n)
            s.advance(20)
        assert f.verified() is True
    s.run_until(lambda: s.stand.state == S.IDLE)
    assert s.stand.fire_count == 1


def test_fire_is_never_retried_and_a_lost_fire_never_fires(session):
    s = session()
    s.boot()
    s.arm()
    s.drop_c2s = lambda n: n == "FIRE"
    s.client.fire()
    s.advance(2000)
    assert s.sent_by_client.count("FIRE") == 1 and s.stand.fire_count == 0
    assert s.stand.state == S.ARMED


def test_link_lost_in_countdown_aborts(session):
    s = session()
    s.boot()
    s.arm()
    s.client.fire()
    s.pump()
    s.drop_c2s = True
    s.advance(defs.LINK_TIMEOUT_MS + 100)
    assert s.stand.state == S.IDLE and s.stand.last_abort == R.LINK_LOST and s.stand.fire_count == 0


def test_abort_in_countdown(session):
    s = session()
    s.boot()
    s.arm()
    s.client.fire()
    s.pump()
    s.advance(500)
    s.client.abort()
    s.pump()
    assert s.stand.state == S.IDLE and s.stand.last_abort == R.CLIENT_ABORT and s.stand.fire_count == 0


def test_abort_with_a_wrong_nonce_is_refused(session):
    s = session()
    s.boot()
    s.arm()
    s.client.session_nonce = bytes(16)
    s.client.abort()
    s.pump()
    assert s.acks("ABORT")[-1]["result"] == "BAD_NONCE" and s.stand.state == S.ARMED


def test_key_off_while_armed_and_in_countdown(session):
    s = session()
    s.boot()
    s.arm()
    s.stand.set_key(False)
    s.advance(40)
    assert s.stand.last_abort == R.KEY_OFF
    s.stand.set_key(True)
    s.advance(40)
    s.arm()
    s.client.fire()
    s.pump()
    s.stand.set_key(False)
    s.advance(40)
    assert s.stand.state == S.IDLE and s.stand.last_abort == R.KEY_OFF and s.stand.fire_count == 0


def test_continuity_lost_on_a_latched_channel_aborts(session):
    s = session()
    s.boot()
    s.arm()
    s.client.fire()
    s.pump()
    s.stand.set_continuity(0, defs.ContState.OPEN)
    s.advance(40)
    assert s.stand.last_abort == R.CONTINUITY_LOST and s.stand.fire_count == 0


@pytest.mark.parametrize("setup,reason", [
    (dict(cont=[defs.ContState.OPEN, defs.ContState.OPEN]), R.NO_CONTINUITY),
    (dict(key_on=False), R.KEY_OFF),
    (dict(bus_mv=8000), R.PYRO_LOW),
])
def test_arm_refusals_say_why(session, setup, reason):
    s = session(**setup)
    s.boot()
    s.client.request_arm()
    s.pump()
    ack = s.acks("ARM_REQUEST")[-1]
    assert ack["result"] == "REJECTED" and ack["detail"] == reason


def test_init_failure_faults_and_retry_recovers(session):
    s = session(fail_init_step=defs.InitStep.ADC_ID)
    s.run_until(lambda: s.stand.state == S.FAULT)
    assert s.stand.fault_reason == R.INIT_FAIL
    s.client.request_arm()
    s.pump()
    assert s.acks("ARM_REQUEST")[-1]["result"] == "BAD_STATE"
    s.stand.set_fail_step(None)
    s.client.retry_init()
    s.pump()
    s.boot()
    assert s.stand.init_pass == 0x7F


def test_abort_in_the_quiet_window_cuts_the_pulse_and_is_acked(session):
    s = session()
    fire_to_quiet(s)
    s.advance(200)
    assert s.stand.pulse_live
    s.client.abort()
    s.pump()
    assert not s.stand.pulse_live and s.stand.pulse_cut
    assert s.acks("ABORT")[-1]["result"] == "OK" and s.stand.state == S.FIRING


def test_missing_cutoff_timer_faults_without_ever_firing(session):
    s = session(cutoff_broken=True)
    s.boot()
    s.arm()
    s.client.fire()
    s.pump()
    s.run_until(lambda: s.stand.state == S.FAULT)
    assert s.stand.fault_reason == R.CUTOFF_TIMER and s.stand.fire_count == 0


def test_quiet_window_is_capped_when_the_card_never_closes(session):
    s = session()
    fire_to_quiet(s)
    s.stand.set_sd(False)                     # the card dies mid-burn
    start = s.clock.t
    s.run_until(lambda: not s.stand.quiet, limit_ms=15_000)
    assert s.clock.t - start <= 10_000 + 100


def test_spectator_cannot_command(session, impl):
    s = session()
    s.boot()
    got = []
    cid2 = s.stand.connect(got.append)
    from core.link.client import StandClient
    spec = StandClient(lambda f: s.stand.receive(cid2, f), s.clock, key=None,
                       listener=lambda k, d: None, auto_claim=False)
    spec.connection_opened()
    spec.request_arm()
    from link_harness import payload_fields
    acks = [payload_fields(f) for f in got if f[3] == defs.MsgType.ACK]
    assert acks and acks[-1]["result"] == A.NOT_CONTROLLER and s.stand.state == S.IDLE


def test_duplicate_arm_request_is_acked_not_rerun(session):
    s = session()
    s.boot()
    s.client.request_arm(60)
    frame = s.c2s[0]
    s.pump()
    nonces = s.sent_by_stand.count("NONCE")
    s.stand.receive(s.cid, frame)
    s.pump()
    assert s.sent_by_stand.count("NONCE") == nonces and s.stand.state == S.ARMED


def test_replayed_fire_after_a_new_arm_is_refused(session):
    s = session()
    s.boot()
    s.arm()
    s.client.fire()
    old_fire = s.c2s[0]
    s.pump()
    s.client.abort()
    s.pump()
    s.arm()                                   # new session nonce
    before = s.stand.fire_count
    s.stand.receive(s.cid, old_fire)          # same seq is in the ACK cache: never re-run
    s.pump()
    assert s.stand.state == S.ARMED and s.stand.fire_count == before


def test_burst_numbers_increase(session):
    s = session()
    s.boot()
    for n in (1, 2):
        s.arm()
        s.client.fire()
        s.pump()
        s.run_until(lambda: s.stand.state == S.IDLE and not s.stand.quiet and s.stand.burst_number == n)
    assert s.stand.fire_count == 2
