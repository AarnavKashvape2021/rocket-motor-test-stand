# Protocol v3 link layer for the desktop app: a transport-agnostic client session
# (client.py), the capture download logic (files.py) and the Qt worker that runs them
# over a WebSocket (worker.py). client.py and files.py have no Qt dependency, so the
# tests drive them directly against the stand simulator.
