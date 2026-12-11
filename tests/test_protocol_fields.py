# Protocol v3 field helpers (core/protocol_v3/fields.py) against the shared vectors,
# the same cases the C++ host test checks in tests/firmware_host/test_fields.cpp.
import json
from pathlib import Path

import pytest

from core.protocol_v3 import defs
from core.protocol_v3.fields import (file_name, force_n, init_bit, pack_cont_state,
                                     parse_file_name, unpack_cont_state)

VEC = json.loads((Path(__file__).parent / "vectors" / "protocol_v3.json").read_text(encoding="utf-8"))["fields"]


@pytest.mark.parametrize("name,ok,kind,number", VEC["file_names"])
def test_parse_file_name(name, ok, kind, number):
    assert parse_file_name(name) == ((kind, number) if ok else None)
    if ok:
        assert file_name(kind, number) == name


def test_file_name_rejects_out_of_range():
    with pytest.raises(ValueError):
        file_name(defs.FileKind.BURST_BIN, 65536)
    with pytest.raises(ValueError):
        file_name(defs.FileKind.BURST_BIN, -1)
    with pytest.raises(ValueError):
        file_name(7, 1)


def test_parse_file_name_refuses_unicode_digits():
    assert parse_file_name("BURST_١٢٣٤.bin") is None


@pytest.mark.parametrize("j9,j10,packed", VEC["cont_state"])
def test_cont_state_packing(j9, j10, packed):
    assert pack_cont_state(j9, j10) == packed
    assert unpack_cont_state(packed) == (j9, j10)


def test_init_bit_and_force():
    assert init_bit(defs.InitStep.SD) == 0x01
    assert init_bit(defs.InitStep.SENSE) == 0x40
    assert force_n(1_000_100, 1_000_000, 0.125) == 12.5
    assert force_n(3_603, 3_603, 2.1275e-5) == 0.0
