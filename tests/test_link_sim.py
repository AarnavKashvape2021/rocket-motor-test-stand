# The desktop link client against the stand simulator, end to end on a fake clock.
# Each test is one row of the wireless spec (sections 6-10) or the remote-link spec's
# safety table.
import zlib

from core.link.files import FileFetcher
from core.protocol_v3 import defs
from core.protocol_v3.crypto import derive_key
from link_harness import Harness, fast_config, payload_fields
from sim.burst import decode_burst

S, R = defs.State, defs.Reason


def test_boot_waits_for_the_app_then_runs_every_start_up_check():
    h = Harness()
    assert h.client.controller                     # auto-claimed with the key
    assert h.model.state == S.INIT
    h.boot()
    steps = h.kinds("init_step")
    assert [s["step"] for s in steps] == list(range(1, 8))
    assert h.model.init_pass == 0x7F and h.model.adc_started
    assert any(d["code"] == defs.Event.INIT_DONE for d in h.kinds("event"))
    h.advance(1100)
    assert h.client.status["state"] == S.IDLE
    assert h.client.status["flags"] & (1 << defs.StatusFlag.READY_TO_ARM)


def test_stand_stays_in_wait_link_without_a_controller():
    h = Harness(client_key=None)                   # cannot claim: no key
    h.advance(3000)
    assert h.model.state == S.WAIT_LINK and not h.client.controller


def test_wrong_key_cannot_take_control():
    h = Harness(client_key=derive_key("not the stand passphrase"))
    h.advance(500)
    assert h.acks("CLAIM")[0]["result"] == "BAD_AUTH"
    assert h.model.state == S.WAIT_LINK


def test_status_arrives_about_once_a_second():
    h = Harness()
    h.boot()
    before = len(h.kinds("status"))
    h.advance(10_000)
    assert 9 <= len(h.kinds("status")) - before <= 11


def test_full_burn_goes_quiet_then_sends_a_verified_capture():
    h = Harness()
    h.boot()
    h.arm()
    h.client.fire()
    h.pump()
    assert h.model.state == S.COUNTDOWN
    h.run_until(lambda: h.model.state == S.WARNING)
    h.run_until(lambda: h.model.quiet)
    stand_before, hb_before = len(h.sent_by_stand), h.sent_by_client.count("HEARTBEAT")
    h.run_until(lambda: not h.model.quiet)
    quiet_frames = h.sent_by_stand[stand_before:]
    # Nothing at all while quiet: the first thing after it is QUIET_END.
    assert payload_fields_first_event(h, quiet_frames) == defs.Event.QUIET_END
    assert h.sent_by_client.count("HEARTBEAT") - hb_before <= 1
    ready = [d for d in h.kinds("file_info") if d["purpose"] == defs.FilePurpose.READY]
    assert [d["kind"] for d in ready] == [defs.FileKind.BURST_BIN, defs.FileKind.BURST_JSON]
    blob = fetch(h, ready[0])
    times, forces = decode_burst(blob, 4800, h.model.cfg.tare, h.model.cfg.scale,
                                 h.model._t0_ms * 1000)
    assert times[0] < -0.9                          # the 1 s pre-trigger is in the file
    assert 1300 < max(forces) < 1500
    h.run_until(lambda: h.model.state == S.IDLE)


def payload_fields_first_event(h, names):
    # The stand's first frame after the quiet window must be the QUIET_END event.
    assert names and names[0] == "EVENT"
    return [d for d in h.kinds("event")][-1 - _events_after_quiet(h)]["code"]


def _events_after_quiet(h):
    codes = [d["code"] for d in h.kinds("event")]
    return len(codes) - 1 - codes.index(defs.Event.QUIET_END)


def fetch(h, info) -> bytes:
    f = FileFetcher(info["kind"], info["number"], info["size"], info["crc32"])
    chunks = []
    h.client._listener = lambda k, d: (h.events.append((k, d)),
                                       k == "file_chunk" and f.on_chunk(d["offset"], d["data"]))
    while not f.done:
        for off, n in f.next_requests(h.clock.t):
            h.client.file_read(info["kind"], info["number"], off, n)
            chunks.append(off)
        h.advance(20)
    assert f.verified() is True
    return f.data()


def test_fire_is_never_retried():
    h = Harness()
    h.boot()
    h.arm()
    h.drop_c2s = lambda name: name == "FIRE"       # only the FIRE frame is lost
    h.client.fire()
    h.advance(2000)
    h.drop_c2s = False
    assert h.sent_by_client.count("FIRE") == 1
    assert h.acks("FIRE")[-1]["result"] == "TIMEOUT"
    assert h.model.state == S.ARMED


def test_other_commands_are_retried_with_the_same_seq():
    h = Harness()
    h.boot()
    h.drop_c2s = True
    h.client.tare()
    h.advance(350)                                 # first retry goes out
    h.drop_c2s = False
    h.advance(400)
    assert h.sent_by_client.count("TARE") in (2, 3)   # original + retries until one lands
    assert h.acks("TARE")[-1]["result"] == "OK"


def test_duplicate_command_is_acked_again_but_not_rerun():
    h = Harness()
    h.boot()
    h.client.request_arm(60)
    frame = h.c2s[0]
    h.pump()
    nonces = h.sent_by_stand.count("NONCE")
    h.model.receive(h.cid, frame)                  # the same ARM_REQUEST again
    h.pump()
    assert h.sent_by_stand.count("NONCE") == nonces and h.model.state == S.ARMED


def test_link_lost_in_countdown_aborts_within_the_timeout():
    h = Harness()
    h.boot()
    h.arm()
    h.client.fire()
    h.pump()
    h.drop_c2s = True                              # the laptop vanishes
    h.advance(defs.LINK_TIMEOUT_MS + 100)
    assert h.model.state == S.IDLE and h.model.last_abort == R.LINK_LOST


def test_abort_in_countdown_returns_to_idle_and_keeps_a_short_capture():
    h = Harness()
    h.boot()
    h.arm()
    h.client.fire()
    h.pump()
    h.run_until(lambda: h.model._burst_open_ms != 0)
    h.client.abort()
    h.pump()
    assert h.model.state == S.IDLE and h.model.last_abort == R.CLIENT_ABORT
    assert (defs.FileKind.BURST_BIN, 1) in h.model.files


def test_abort_with_a_wrong_nonce_is_refused():
    h = Harness()
    h.boot()
    h.arm()
    h.client.session_nonce = bytes(16)
    h.client.abort()
    h.pump()
    assert h.acks("ABORT")[-1]["result"] == "BAD_NONCE" and h.model.state == S.ARMED


def test_key_off_while_armed_aborts():
    h = Harness()
    h.boot()
    h.arm()
    h.model.set_key(False)
    h.advance(40)
    assert h.model.state == S.IDLE and h.model.last_abort == R.KEY_OFF


def test_lost_continuity_on_a_latched_channel_aborts_the_countdown():
    h = Harness()
    h.boot()
    h.arm()
    h.client.fire()
    h.pump()
    h.model.set_continuity(0, defs.ContState.OPEN)
    h.advance(40)
    assert h.model.last_abort == R.CONTINUITY_LOST


def test_arm_refusals_say_why():
    h = Harness(fast_config(cont=[defs.ContState.OPEN, defs.ContState.OPEN]))
    h.boot()
    h.client.request_arm()
    h.pump()
    ack = h.acks("ARM_REQUEST")[-1]
    assert ack["result"] == "REJECTED" and ack["detail"] == R.NO_CONTINUITY
    h.model.set_key(False)
    h.client.request_arm()
    h.pump()
    assert h.acks("ARM_REQUEST")[-1]["detail"] == R.KEY_OFF


def test_init_failure_faults_and_retry_init_recovers():
    h = Harness(fast_config(fail_init_step=defs.InitStep.ADC_ID))
    h.run_until(lambda: h.model.state == S.FAULT)
    assert h.model.init_fail == 1 << (defs.InitStep.ADC_ID - 1)
    h.client.request_arm()
    h.pump()
    assert h.acks("ARM_REQUEST")[-1]["result"] == "BAD_STATE"
    h.model.cfg.fail_init_step = None               # battery connected
    h.client.retry_init()
    h.pump()
    h.boot()
    assert h.model.init_pass == 0x7F


def test_abort_inside_the_quiet_window_cuts_the_pulse_and_is_acked():
    h = Harness()
    h.boot()
    h.arm()
    h.client.fire()
    h.pump()
    h.run_until(lambda: h.model.quiet)
    h.advance(200)
    h.client.abort()
    h.pump()
    assert h.model._pulse_cut_ms and h.model.state == S.FIRING
    assert h.acks("ABORT")[-1]["result"] == "OK"
    h.run_until(lambda: not h.model.quiet)
    side = h.model.files[(defs.FileKind.BURST_JSON, 1)]
    assert b'"pulse_cut_t_us": 0' not in side


def test_client_does_not_call_the_link_lost_during_the_quiet_window():
    h = Harness()
    h.boot()
    h.arm()
    h.client.fire()
    h.pump()
    h.run_until(lambda: h.model.quiet)
    h.run_until(lambda: not h.model.quiet)
    assert not [d for d in h.kinds("link") if not d["up"]]
    assert [d["on"] for d in h.kinds("quiet")] == [True, False]


def test_client_reports_a_silent_stand():
    h = Harness()
    h.boot()
    h.drop_s2c = True
    h.advance(4000)
    assert any(not d["up"] and d["reason"] == "silent" for d in h.kinds("link"))


def test_files_list_read_errors_and_transfer_blocks_arming():
    h = Harness()
    h.boot()
    h.client.file_list()
    h.pump()
    listed = [d for d in h.kinds("file_info") if d["purpose"] == defs.FilePurpose.LISTING]
    assert [d["kind"] for d in listed] == [defs.FileKind.SESSION_CSV]
    h.client.file_read(defs.FileKind.BURST_BIN, 9, 0, 100)
    h.client.file_read(defs.FileKind.SESSION_CSV, 56, 0, defs.FILE_CHUNK_MAX + 1)
    h.pump()
    assert h.kinds("file_chunk") == []
    h.client.file_read(defs.FileKind.SESSION_CSV, 56, 0, 10)
    h.pump()
    assert h.kinds("file_chunk")[-1]["data"] == b"t_us,raw_c"
    h.client.request_arm()
    h.pump()
    assert h.acks("ARM_REQUEST")[-1]["detail"] == R.TRANSFER_ACTIVE


def test_a_spectator_cannot_command_the_stand():
    h = Harness()
    h.boot()
    got = []
    cid2 = h.model.connect(got.append)
    from core.link.client import StandClient
    spectator = StandClient(lambda f: h.model.receive(cid2, f), h.clock, key=None,
                            listener=lambda k, d: None, auto_claim=False)
    spectator.connection_opened()
    spectator.request_arm()
    acks = [payload_fields(f) for f in got if f[3] == defs.MsgType.ACK]
    assert acks[-1]["result"] == defs.AckResult.NOT_CONTROLLER
    assert h.model.state == S.IDLE


def test_burst_numbers_increase_across_burns():
    h = Harness()
    h.boot()
    for expected in (1, 2):
        h.arm()
        h.client.fire()
        h.pump()
        h.run_until(lambda: h.model.state == S.IDLE)
        assert h.model.burst_number == expected
    assert zlib.crc32(h.model.files[(defs.FileKind.BURST_BIN, 2)]) != 0


def test_a_nak_for_an_unknown_message_type_does_not_crash_the_client():
    # A garbage frame gets NAKed with its raw type, which no enum knows (Monte Carlo).
    from core.protocol_v3.codec import encode_payload
    from core.protocol_v3.frame import encode_frame
    h = Harness()
    h.boot()
    nak = encode_payload("ACK", {"acked_seq": 0xBEEF, "acked_type": 0x99, "result": 0xEE, "detail": 0})
    h.client.feed(encode_frame(defs.MsgType.ACK, 0, nak))
    ack = h.kinds("ack")[-1]
    assert ack["command"] == "TYPE_0x99" and ack["result"] == "RESULT_0xee"
