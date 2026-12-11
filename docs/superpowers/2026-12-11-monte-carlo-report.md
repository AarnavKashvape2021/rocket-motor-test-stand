# Monte Carlo fault injection: 5000 sessions per stand

Seeds 0..4999. Reproduce one with `python tools/monte_carlo.py --seed N --verbose`.

| | py | cpp |
|---|---|---|
| sessions | 5000 | 5000 |
| violations | 0 | 0 |
| sessions_with_violations | 0 | 0 |
| errors | 0 | 0 |
| fired | 2742 | 2742 |
| aborted | 1407 | 1406 |
| abort_reasons | ['CLIENT_ABORT', 'CONTINUITY_LOST', 'KEY_OFF', 'LINK_LOST', 'WINDOW_EXPIRED'] | ['CLIENT_ABORT', 'CONTINUITY_LOST', 'KEY_OFF', 'LINK_LOST', 'WINDOW_EXPIRED'] |
| faulted | 377 | 377 |
| captures_announced | 4818 | 4834 |
| captures_verified | 4818 | 4833 |
| transfer_failures | 0 | 1 |
| sessions_with_capture | 2582 | 2579 |
| verified_by_loss | {'0.00': '1641/1641', '0.01': '864/864', '0.05': '890/890', '0.15': '783/783', '0.30': '640/640'} | {'0.00': '1636/1636', '0.01': '867/867', '0.05': '888/888', '0.15': '796/796', '0.30': '646/647'} |
| link_loss_abort_ms_max | 1520 | 1520 |
| quiet_ms_max | 10000 | 10000 |
| run time (s) | 26 | 140 |

Fault-free sessions compared between the Python simulator and the C++ StandCore: 500, mismatches: 0.

No safety invariant was violated in any session.
