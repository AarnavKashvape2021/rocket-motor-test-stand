# Monte Carlo fault injection: 5000 sessions per stand

Seeds 0..4999. Reproduce one with `python tools/monte_carlo.py --seed N --verbose`.

| | py | cpp |
|---|---|---|
| sessions | 5000 | 5000 |
| violations | 0 | 0 |
| sessions_with_violations | 0 | 0 |
| errors | 0 | 0 |
| fired | 2741 | 2741 |
| aborted | 1406 | 1404 |
| abort_reasons | ['CLIENT_ABORT', 'CONTINUITY_LOST', 'KEY_OFF', 'LINK_LOST', 'WINDOW_EXPIRED'] | ['CLIENT_ABORT', 'CONTINUITY_LOST', 'KEY_OFF', 'LINK_LOST', 'WINDOW_EXPIRED'] |
| faulted | 377 | 377 |
| captures_announced | 4781 | 4795 |
| captures_verified | 4781 | 4795 |
| transfer_failures | 0 | 0 |
| sessions_with_capture | 2564 | 2569 |
| verified_by_loss | {'0.00': '1643/1643', '0.01': '862/862', '0.05': '889/889', '0.15': '765/765', '0.30': '622/622'} | {'0.00': '1651/1651', '0.01': '863/863', '0.05': '889/889', '0.15': '773/773', '0.30': '619/619'} |
| link_loss_abort_ms_max | 1520 | 1520 |
| quiet_ms_max | 10000 | 10000 |
| run time (s) | 29 | 139 |

Fault-free sessions compared between the Python simulator and the C++ StandCore: 500, mismatches: 0.

No safety invariant was violated in any session.

## What one session is

A randomised test day against one stand (the Python simulator `py`, or the firmware's
C++ StandCore `cpp` through `tests/stand_driver`), driven by the real desktop `StandClient`:
boot, start-up checks, maybe ARM and FIRE, operator aborts, key OFF, continuity loss, low
pyro bus, SD card death at boot or mid-burn, start-up check failures, a broken cutoff timer,
a spectator, garbage, forged and replayed frames. The channel loses (up to 30%), duplicates,
corrupts, delays (up to 250 ms), reorders and blacks out for up to 6 s at a time.

Checked on every tick: gates live only in FIRING and only with the key ON; a fire only from
COUNTDOWN/WARNING, with key, bus and continuity, a working cutoff, and at most once per FIRE
sent; nothing but an ABORT's ACK inside the quiet window; the quiet window within its cap;
an armed stand never outlives a silent link by more than the 1.5 s lease. Measured: whether
each announced capture was downloaded and CRC-verified.

## Bugs it found (all fixed, each kept as a test)

| Found | Where | What went wrong | Test |
|---|---|---|---|
| seed 35 | C++ core | A garbage frame that passed the CRC refreshed the lease, keeping an armed stand alive past the 1.5 s link timeout. Only a well-formed HEARTBEAT counts now. | `test_regression_seeds[35]` |
| campaign | client | A NAK for an unknown message type crashed the client. | `test_a_nak_for_an_unknown_message_type_does_not_crash_the_client` |
| campaign | both stands | Captures were stranded on a faulted stand: files are now readable in FAULT. | `test_files_are_readable_in_fault` |
| campaign | client | After a blackout longer than the lease the client never took control back. It re-claims now. | `test_the_client_takes_control_back_after_a_blackout_longer_than_the_lease` |
| campaign | simulator | Diverged from the firmware when the SD card died mid-burn (quiet until the cap). | `test_quiet_window_is_capped_when_the_card_never_closes`, Monte Carlo slice |
| seed 2268 | client + both stands | Ten NONCEs lost in a row after a blackout: the client had the ACK but never the code, so it never regained control and the capture was stranded. A lost ARM code had no recovery at all. Now the client re-sends the request unchanged and the stand answers the retry with the **same** nonce (a fresh one could be burnt by a late copy of the first). | `test_a_lost_*_nonce_*`, `test_regression_seeds[2268]` |
| seed 2268 review | simulator | A retried command that hit the ACK cache was answered inside the quiet window (the firmware never did). | `test_a_cached_ack_is_not_sent_in_the_quiet_window` |

Seed 2268 was checked for a harness artefact first: over 503 sessions at 30% loss the channel
dropped NONCE frames 31.1% of the time and all other frames 30.0%, so the losses were genuine
bad luck (about 6 in a million), and real on the board too, whose outbox drops a frame when
its TX queue is full.

## Running it

    python tools/monte_carlo.py --sessions 5000 --clean-compare 500 --report out.md   # ~4 min, all cores
    python tools/monte_carlo.py --seed 2268 --impl cpp                                  # one session
    python -m pytest tests/test_monte_carlo.py                                          # the fixed slice in the suite
