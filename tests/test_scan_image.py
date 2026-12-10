"""scripts/scan_image.py: the check that a release image holds nothing from secrets.yaml."""
import base64
import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("scan_image", ROOT / "scripts/scan_image.py")
scan_image = importlib.util.module_from_spec(spec)
spec.loader.exec_module(scan_image)

KEY = base64.b64encode(bytes(range(32))).decode()
SECRETS = f'''
wifi_ssid: "Example Net"
wifi_password: 'pa#ss "word" 1'   # a comment
plain: hunter2hunter2
hash_in_value: "abc#def123"
api_key: "{KEY}"
pin: 1234
number: 12345678
'''


def test_values_are_read_as_yaml_reads_them():
    s = scan_image.secrets_in(SECRETS)
    assert s["wifi_password"] == 'pa#ss "word" 1'
    assert s["hash_in_value"] == "abc#def123"
    assert s["number"] == "12345678"


def test_each_kind_of_value_is_found():
    s = scan_image.secrets_in(SECRETS)
    for name in ("wifi_ssid", "wifi_password", "plain", "hash_in_value", "number"):
        found, looked, short = scan_image.scan(b"\x00pad" + s[name].encode() + b"pad", s)
        assert found == [name], name
    # An API key is in an image as its 32 raw bytes, not as base64 text.
    found, _, _ = scan_image.scan(b"xx" + bytes(range(32)) + b"yy", s)
    assert found == ["api_key"]


def test_clean_image_and_short_values():
    s = scan_image.secrets_in(SECRETS)
    found, looked, short = scan_image.scan(b"nothing of interest here" * 10, s)
    assert found == [] and looked == 6 and short == ["pin"]


def test_nothing_to_look_for_is_not_a_pass(tmp_path, capsys):
    image = tmp_path / "fw.bin"
    image.write_bytes(b"x" * 100)
    empty = tmp_path / "secrets.yaml"
    empty.write_text("# nothing\n")
    assert scan_image.main(["scan_image.py", str(image), str(empty)]) == 1
    good = tmp_path / "s2.yaml"
    good.write_text('a: "longenoughvalue"\n')
    assert scan_image.main(["scan_image.py", str(image), str(good)]) == 0
    image.write_bytes(b"..longenoughvalue..")
    assert scan_image.main(["scan_image.py", str(image), str(good)]) == 1
    out = capsys.readouterr().out
    assert "longenoughvalue" not in out


def test_too_big_fails(tmp_path):
    image = tmp_path / "fw.bin"
    image.write_bytes(b"\0" * (scan_image.SLOT - scan_image.MARGIN + 1))
    good = tmp_path / "s.yaml"
    good.write_text('a: "longenoughvalue"\n')
    assert scan_image.main(["scan_image.py", str(image), str(good)]) == 1
