# Every safety and link scenario, run against BOTH the Python simulator and the firmware's
# C++ StandCore (through tests/stand_driver). A rule that holds in one but not the other
# fails here, so the simulator the app is tested against cannot drift from the firmware.
import shutil

import pytest

from core.link.files import FileFetcher
from core.protocol_v3 import defs
from core.protocol_v3.codec import decode_payload
from core.protocol_v3.crypto import derive_key
from core.protocol_v3.frame import decode_frame
from link_harness import KEY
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


def test_the_client_hears_the_quiet_window_open_and_keeps_the_link(session):
    # Bench, 2026-12-12: the frames sent at T-0 (STATUS FIRING, IGNITION, QUIET_START) were
    # queued before the quiet window opened but sent after, so the firmware's comms task
    # dropped them. The app never knew it was quiet, called the link lost 3.5 s later,
    # reconnected every ~4 s and lost control until the window closed.
    s = session()
    fire_to_quiet(s)
    assert s.client.quiet and s.client.state == S.FIRING
    codes = [d["code"] for d in s.kinds("event")]
    assert defs.Event.IGNITION in codes and defs.Event.QUIET_START in codes
    s.run_until(lambda: not s.stand.quiet)
    assert not [d for d in s.kinds("link") if not d["up"]]
    assert s.stand.controller == s.cid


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


# -- lost and duplicated nonces (Monte Carlo seed 2268) -----------------------------------
# A NONCE can be lost while its ACK arrives (the stand's outbox drops frames when its TX queue
# is full). The client re-sends the request unchanged; the stand answers the retry with the
# SAME nonce, so a late copy of the first one can never burn a fresh one.

def _nonce_tap(s, drop_first):
    seen = []

    def mangle(frame):
        if Session._name(frame) != "NONCE":
            return frame
        seen.append(decode_payload(defs.MsgType.NONCE, decode_frame(frame).payload)[1])
        return None if len(seen) <= drop_first else frame
    s.mangle_s2c = mangle
    return seen


def test_a_lost_claim_nonce_is_resent_unchanged_and_control_follows(session):
    s = session(client_key=None)                  # no automatic claim on HELLO
    s.client.key = KEY
    seen = _nonce_tap(s, drop_first=1)
    s.client.claim()
    s.boot()
    claims = [n for n in seen if n["purpose"] == defs.NoncePurpose.CLAIM]
    assert len(claims) == 2 and claims[0]["nonce"] == claims[1]["nonce"]
    assert s.sent_by_client.count("CLAIM_REQUEST") == 2 and s.sent_by_client.count("CLAIM") == 1
    assert s.client.controller and [a["result"] for a in s.acks("CLAIM")] == ["OK"]


def test_a_lost_arm_nonce_is_resent_unchanged_and_arms(session):
    s = session()
    s.boot()
    seen = _nonce_tap(s, drop_first=1)
    s.client.request_arm(60)
    s.advance(1000)
    arms = [n for n in seen if n["purpose"] == defs.NoncePurpose.ARM]
    assert len(arms) == 2 and arms[0]["nonce"] == arms[1]["nonce"]
    assert arms[1]["expires_ms"] <= arms[0]["expires_ms"]       # the retry never extends it
    assert s.stand.state == S.ARMED and s.client.session_nonce == bytes(arms[0]["nonce"])


def test_a_duplicated_nonce_is_used_once(session):
    s = session(client_key=None)
    s.client.key = KEY
    frames = []
    s.mangle_s2c = lambda f: (frames.append(f) if Session._name(f) == "NONCE" else None) or f
    s.client.claim()
    s.pump()
    s.client.feed(frames[0])                       # the channel delivers it twice
    s.pump()
    assert s.sent_by_client.count("CLAIM") == 1 and [a["result"] for a in s.acks("CLAIM")] == ["OK"]


def test_arm_reports_a_timeout_when_no_nonce_ever_arrives(session):
    s = session()
    s.boot()
    s.drop_s2c = lambda n: n == "NONCE"
    s.client.request_arm(60)
    s.advance(3000)
    assert s.sent_by_client.count("ARM_REQUEST") == 1 + defs.ACK_RETRIES
    assert s.acks("ARM_REQUEST")[-1]["result"] == "TIMEOUT" and s.stand.state == S.IDLE


def test_a_cached_ack_is_not_sent_in_the_quiet_window(session):
    s = session()
    sent = []
    s.mangle_c2s = lambda f: (sent.append(f) if Session._name(f) == "ARM_REQUEST" else None) or f
    fire_to_quiet(s)
    before = len(s.sent_by_stand)
    s.stand.receive(s.cid, sent[0])                # a late copy of an old request
    s.pump()
    assert s.stand.quiet and s.sent_by_stand[before:] == []


# -- earlier Monte Carlo findings, each pinned on its own --------------------------------

def test_files_are_readable_in_fault(session):
    # A capture must not be stranded on a faulted stand: gates are LOW and the files are
    # exactly what you want after a fault.
    s = session(fail_init_step=defs.InitStep.ADC_ID)
    s.run_until(lambda: s.stand.state == S.FAULT)
    s.client.file_list()
    s.pump()
    assert s.acks("FILE_LIST")[-1]["result"] == "OK"


def test_the_client_takes_control_back_after_a_blackout_longer_than_the_lease(session):
    s = session()
    s.boot()
    s.drop_c2s = s.drop_s2c = True
    s.advance(defs.LINK_TIMEOUT_MS + 1000)        # the stand drops its controller
    s.drop_c2s = s.drop_s2c = False
    s.advance(4000)
    assert s.client.controller and s.stand.state == S.IDLE
    s.client.request_arm(60)
    s.pump()
    assert s.stand.state == S.ARMED
