# Stand simulator: the stand's protocol v3 behaviour in Python, so the desktop app can be
# developed and tested without the board. stand_model.py is pure (injected clock, no I/O);
# ws_server.py serves it over a WebSocket like the real stand; tools/stand_sim.py runs it.
# esp32_firmware/src/stand/ is the C++ port the firmware runs; the two are kept in step.
