"""Protocol v3: framing, message codecs and authentication shared by the desktop app,
the stand simulator and the tools. defs.py is generated; see protocol/README.md."""
from . import defs
from .frame import Frame, FrameError, FrameParser, ParserStats, crc32, decode_frame, encode_frame
from .codec import CodecError, decode_payload, encode_payload, message_name
from .crypto import compute_mac, derive_key, nonce_matches, sign_payload, verify_mac
