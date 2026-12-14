"""tools/make_secrets.py: validation, header rendering, file safety."""
import subprocess
from pathlib import Path

import pytest

import make_secrets
from core.protocol_v3.crypto import derive_key
from protocol_samples import ARROW_KDF_KAT

ROOT = Path(__file__).resolve().parent.parent


def test_validate_rules():
    assert make_secrets.validate("wifi-pass-123", "control-pass-123") == []
    assert make_secrets.validate("short", "control-pass-123")              # WPA2 needs 8..63
    assert make_secrets.validate("x" * 64, "control-pass-123")
    assert make_secrets.validate("wifi-pass-123", "too-short")              # control >= 12
    assert make_secrets.validate("same-pass-1234", "same-pass-1234")         # must differ
    assert make_secrets.validate("wifi-päss-123", "control-pass-123")   # WPA2 printable ASCII


def test_header_contains_derived_key_and_escaped_wifi():
    key = derive_key(ARROW_KDF_KAT[0])
    text = make_secrets.render_header('we"ird\\pass', key)
    assert 'ARROW_WIFI_PASSPHRASE[] = "we\\"ird\\\\pass";' in text
    assert ", ".join(f"0x{b:02X}" for b in key) in text
    assert "ARROW_SECRETS_PRESENT" in text
    assert "ARROW_SECRETS_EXAMPLE" not in text
    assert ARROW_KDF_KAT[0] not in text                                      # passphrase never written


def test_main_from_env_writes_and_refuses_overwrite(tmp_path, monkeypatch, capsys):
    out = tmp_path / "secrets.h"
    monkeypatch.setenv("ARROW_WIFI_PASSPHRASE", "wifi-pass-123")
    monkeypatch.setenv("ARROW_CONTROL_PASSPHRASE", ARROW_KDF_KAT[0])
    assert make_secrets.main(["--from-env", "--out", str(out)]) == 0
    assert out.exists()
    assert make_secrets.key_fingerprint(bytes.fromhex(ARROW_KDF_KAT[1])) in capsys.readouterr().out
    assert make_secrets.main(["--from-env", "--out", str(out)]) == 1         # exists, no --force
    assert make_secrets.main(["--from-env", "--out", str(out), "--force"]) == 0


def test_main_rejects_invalid(tmp_path, monkeypatch):
    monkeypatch.setenv("ARROW_WIFI_PASSPHRASE", "short")
    monkeypatch.setenv("ARROW_CONTROL_PASSPHRASE", "control-pass-123")
    assert make_secrets.main(["--from-env", "--out", str(tmp_path / "s.h")]) == 2


def test_real_secrets_file_is_gitignored():
    r = subprocess.run(["git", "check-ignore", "-q", "esp32_firmware/secrets.h"], cwd=ROOT)
    assert r.returncode == 0, "esp32_firmware/secrets.h must be in .gitignore"


def test_example_header_is_marked():
    text = (ROOT / "esp32_firmware" / "secrets.example.h").read_text(encoding="utf-8")
    assert "#define ARROW_SECRETS_EXAMPLE 1" in text
