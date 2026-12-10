"""Signed updates: the manifest's statement and signature (esphome/components/hatch_update, scripts/sign_manifest.py).

The keys here are made for the test and thrown away with it."""
import base64
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import pytest

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "esphome/components/hatch_update"
HOST = ROOT / "tests/host/hatch_update"
SCRIPT = ROOT / "scripts/sign_manifest.py"

spec = importlib.util.spec_from_file_location("sign_manifest", SCRIPT)
sign_manifest = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sign_manifest)

from cryptography.hazmat.primitives import serialization  # noqa: E402
from cryptography.hazmat.primitives import hashes  # noqa: E402
from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature as decode_dss  # noqa: E402


def new_key(folder, name="key"):
    """A throw-away key pair as two PEM files; (private key, private path, public path)."""
    key = ec.generate_private_key(ec.SECP256R1())
    private, public = folder / f"{name}.pem", folder / f"{name}.pub.pem"
    private.write_bytes(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                          serialization.NoEncryption()))
    public.write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,
                                                     serialization.PublicFormat.SubjectPublicKeyInfo))
    return key, private, public


def image_for(key, size=70000, version="2026.12.14", also=b""):
    """A pretend firmware image that holds the key's public half, as a build with update_public_key does, and the
    name it calls itself, as every build does."""
    body = hashlib.sha256(b"image").digest() * (size // 32)
    return (body[:1000] + sign_manifest.public_point(key.public_key()) + body[1000:2000] + b"\x00Project hatch.rest-esphome version " + version.encode()
            + b"\x00ESP32\x00" + also + body[2000:])


def host_test(tmp_path, name):
    exe = tmp_path / name
    subprocess.run([shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-I", str(ROOT), "-I", str(COMPONENT), str(HOST / f"{name}.cpp"), "-o", str(exe)], check=True)
    return subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout


def test_the_decisions_around_a_signed_manifest(tmp_path):
    out = host_test(tmp_path, "manifest_test")
    assert "signed manifest ok" in out and "two keys: ok" in out and "channel: ok" in out and "manifest file: ok" in out


def test_whether_an_install_may_begin_and_when_the_address_may_change(tmp_path):
    """Never over a firmware on trial, never to an older version unless a person chose it, whoever asks; and a look
    that was reading the address before a change is not what is shown."""
    assert "rules ok" in host_test(tmp_path, "rules_test")
    # Home Assistant's entity and the night ask with false; "although it is older" comes only from the page's request.
    release = (ROOT / "esphome/hatch-release.yaml").read_text()
    assert "perform(true)" not in release and "force_update" not in release
    web = (ROOT / "esphome/components/hatch_web/hatch_web_device.cpp").read_text()
    assert web.count("->perform(") == 1 and "this->updater_->perform(allow_older);" in web
    # The channel each built-in address is read for; an address set by hand takes either.
    assert 'set_source_url(custom, "")' in release and 'set_source_url("${update_source_early}", "early")' in release
    assert 'set_source_url("${update_source}", "stable")' in release


def test_reading_the_manifest_and_the_image_from_a_server(tmp_path):
    """A reply in pieces, one that stops, one too long, an image that is not the signed one: the slot is made the one
    to start only when all of the signed image is in it."""
    out = host_test(tmp_path, "transfer_test")
    assert "manifest fetch: ok" in out and "image: ok" in out and "transfer ok" in out


def test_the_whole_updater_from_the_servers_bytes_to_what_is_shown_and_installed(tmp_path):
    """One updater: it reads the manifest itself (announced length or in pieces, never past its limit), believes
    nothing in it before the signature, never shows a manifest it refuses as an update, says "couldn't check" when
    there was no usable answer, and installs only what passes every rule (channel, older, the same, on trial)."""
    out = host_test(tmp_path, "updater_test")
    assert "look: ok" in out and "install: ok" in out and "updater ok" in out


def test_fetching_the_image_over_a_link_that_drops(tmp_path):
    """Tries again after pauses that grow, goes on from where the slot ends with a range when the server sends one
    (its Content-Range checked), reads past what is in the slot when it sends all of it again, never writes past the
    signed size, gives up after five tries that brought nothing, and says why: the status, no answer, where it
    stopped and how long it was quiet."""
    out = host_test(tmp_path, "fetch_test")
    assert "content range: ok" in out and "reply decision: ok" in out and "reasons: ok" in out and "fetch: ok" in out


def test_the_hatch_has_one_updater():
    """ESPHome's own update platform is not in the image: nothing looks for updates, or installs one, but the entity
    that checks."""
    release = (ROOT / "esphome/hatch-release.yaml").read_text()
    body = "\n".join(line for line in release.splitlines() if not line.lstrip().startswith("#"))
    updates = body[body.index("\nupdate:\n"):body.index("\nswitch:\n")]
    assert updates.count("- platform:") == 1 and "- platform: hatch_update" in updates
    assert "id: firmware_update" in updates and "name: Firmware" in updates and "update_interval: 12h" in updates
    assert "firmware_source" not in body and "component.update" not in body
    for source in COMPONENT.iterdir():
        if source.suffix in (".cpp", ".h", ".py"):
            code = "\n".join(line for line in source.read_text().splitlines() if "//" not in line and not line.lstrip().startswith("#"))
            assert "http_request_update" not in code and "HttpRequestUpdate" not in code, source
    # The task that fetches does the deciding through updater.h alone, and never switches the slot itself.
    code = (COMPONENT / "hatch_update.cpp").read_text()
    assert code.count("backend->end()") == 1 and "backend->end()" in code[code.index("bool HatchUpdate::commit_"):code.index("void HatchUpdate::finish_")]
    assert "parse_json" not in code and "check_statement(" not in code and "receive_image(" not in code


# ---- the script ----
def test_sign_and_verify_round_trip(tmp_path):
    key, private, public = new_key(tmp_path)
    image = tmp_path / "firmware.ota.bin"
    image.write_bytes(image_for(key))
    out = tmp_path / "out"
    done = subprocess.run([sys.executable, str(SCRIPT), "--image", str(image), "--version", "2026.12.14", "--channel", "early",
                           "--summary", "What is new", "--key", str(private), "--out", str(out)], capture_output=True, text=True)
    assert done.returncode == 0, done.stderr
    manifest = json.loads((out / "manifest-early.json").read_bytes())
    # The image under a name that holds its version: the manifest can only point at the bytes it was signed for.
    assert (out / "hatch-rest-2026.12.14.ota.bin").read_bytes() == image.read_bytes()
    assert sorted(p.name for p in out.iterdir()) == ["hatch-rest-2026.12.14.ota.bin", "manifest-early.json"]
    # What a Hatch from before the check reads is all there, as ESPHome's update platform wants it.
    ota = manifest["builds"][0]["ota"]
    assert manifest["version"] == "2026.12.14" and manifest["name"] and manifest["builds"][0]["chipFamily"] == "ESP32"
    assert ota == {"md5": hashlib.md5(image.read_bytes()).hexdigest(), "path": "hatch-rest-2026.12.14.ota.bin", "summary": "What is new"}
    # The statement carries the image's SHA-256 and size; the signature is 64 bytes.
    statement = base64.b64decode(manifest["signed"]).decode()
    assert statement == ("hatch-update 1\nversion=2026.12.14\npath=hatch-rest-2026.12.14.ota.bin\n"
                         f"md5={ota['md5']}\nsha256={hashlib.sha256(image.read_bytes()).hexdigest()}\n"
                         f"size={len(image.read_bytes())}\nchannel=early\n")
    assert len(base64.b64decode(manifest["signature"])) == 64
    check = subprocess.run([sys.executable, str(SCRIPT), "--verify", str(out / "manifest-early.json"), "--public-key", str(public),
                            "--image", str(out / "hatch-rest-2026.12.14.ota.bin")], capture_output=True, text=True)
    assert check.returncode == 0 and "signed for the early channel: 2026.12.14," in check.stdout and "image checked" in check.stdout
    # Stable: its own files and its own statement.
    done = subprocess.run([sys.executable, str(SCRIPT), "--image", str(image), "--version", "2026.12.14", "--channel", "stable",
                           "--key", str(private), "--out", str(out)], capture_output=True, text=True)
    assert done.returncode == 0 and (out / "manifest.json").exists(), done.stderr
    # Stable names the same versioned file; its fixed-name copy (what the install guide downloads) is written too,
    # and no manifest names that one.
    stable = json.loads((out / "manifest.json").read_bytes())
    assert stable["builds"][0]["ota"]["path"] == "hatch-rest-2026.12.14.ota.bin"
    assert "path=hatch-rest-2026.12.14.ota.bin\n" in base64.b64decode(stable["signed"]).decode()
    assert (out / "hatch-rest.ota.bin").read_bytes() == image.read_bytes() and not (out / "hatch-rest-early.ota.bin").exists()
    assert "no manifest names" not in done.stdout
    # No key material in anything it printed or wrote.
    secret = private.read_text().splitlines()[1]
    for text in (done.stdout, done.stderr, check.stdout, check.stderr, (out / "manifest.json").read_text()):
        assert secret not in text and "PRIVATE" not in text


def test_an_image_is_published_under_its_version_and_old_ones_are_listed(tmp_path):
    """Two files with fixed names on a server that keeps each for a while can be out of step after a release (the
    new manifest with the image before it): the image's name holds the version, so the signed statement names
    exactly one set of bytes. Older images stay until someone removes them; the tool says which no manifest names."""
    key, private, _ = new_key(tmp_path)
    out = tmp_path / "out"

    def publish(version, channel, *more):
        image = tmp_path / f"build-{version}.ota.bin"
        if not image.exists():
            image.write_bytes(image_for(key, version=version))
        return subprocess.run([sys.executable, str(SCRIPT), "--image", str(image), "--version", version, "--channel", channel,
                               "--key", str(private), "--out", str(out), *more], capture_output=True, text=True)

    def path_in(manifest):
        return json.loads((out / manifest).read_bytes())["builds"][0]["ota"]["path"]
    assert publish("2026.12.19", "early").returncode == 0 and publish("2026.12.19", "stable").returncode == 0
    done = publish("2026.12.20", "early")
    assert done.returncode == 0, done.stderr
    assert path_in("manifest-early.json") == "hatch-rest-2026.12.20.ota.bin" and path_in("manifest.json") == "hatch-rest-2026.12.19.ota.bin"
    # Both images are there, each under its own name: whichever manifest a Hatch is given, its image is the right one.
    assert (out / "hatch-rest-2026.12.19.ota.bin").exists() and (out / "hatch-rest-2026.12.20.ota.bin").exists()
    assert "no manifest names" not in done.stdout                    # stable still names 2026.12.19
    done = publish("2026.12.20", "stable")
    assert done.returncode == 0 and f"no manifest names {out / 'hatch-rest-2026.12.19.ota.bin'} any more (not deleted)" in done.stdout
    assert (out / "hatch-rest-2026.12.19.ota.bin").exists()          # listed, not deleted
    assert (out / "hatch-rest.ota.bin").read_bytes() == (out / "hatch-rest-2026.12.20.ota.bin").read_bytes()
    assert "hatch-rest.ota.bin any more" not in done.stdout          # the fixed-name copy is not an old image
    # The early channel's fixed-name copy only when asked for.
    assert not (out / "hatch-rest-early.ota.bin").exists()
    assert publish("2026.12.21", "early", "--also-fixed-name").returncode == 0
    assert (out / "hatch-rest-early.ota.bin").read_bytes() == (out / "hatch-rest-2026.12.21.ota.bin").read_bytes()
    # A version is published once: the same name is never given other bytes.
    (tmp_path / "build-2026.12.21.ota.bin").write_bytes(image_for(key, version="2026.12.21", also=b"another build"))
    again = publish("2026.12.21", "early")
    assert again.returncode == 1 and "published once" in again.stderr
    assert path_in("manifest-early.json") == "hatch-rest-2026.12.21.ota.bin"
    # A version that cannot be a file name is refused before anything is written.
    assert sign_manifest.image_name("2026.12.08-rc1+abc") == "hatch-rest-2026.12.08-rc1+abc.ota.bin"
    for bad in ("", "a/b", "../x", "early", "2026 12", "http-1"):
        with pytest.raises(sign_manifest.Refused):
            sign_manifest.image_name(bad)


def test_verify_refuses_what_is_not_the_publishers(tmp_path):
    key, _, _ = new_key(tmp_path)
    other, _, other_public = new_key(tmp_path, "other")
    image = image_for(key)
    good = sign_manifest.sign(key, image, "2026.12.14", "stable", "hatch-rest.ota.bin")
    assert sign_manifest.verify(good, key.public_key(), image)["size"] == len(image)
    refused = sign_manifest.Refused
    with pytest.raises(refused, match="not this key's"):
        sign_manifest.verify(good, other.public_key())
    doc = json.loads(good)

    def with_(**changes):
        return json.dumps({**doc, **changes}).encode()
    # One bit of the statement; one bit of the signature; a signature cut short; the statement with other spacing.
    text, raw = bytearray(base64.b64decode(doc["signed"])), bytearray(base64.b64decode(doc["signature"]))
    flipped = bytes([text[0] ^ 1]) + bytes(text[1:])
    with pytest.raises(refused, match="not this key's"):
        sign_manifest.verify(with_(signed=base64.b64encode(flipped).decode()), key.public_key())
    with pytest.raises(refused, match="not this key's"):
        sign_manifest.verify(with_(signature=base64.b64encode(bytes([raw[0] ^ 1]) + bytes(raw[1:])).decode()), key.public_key())
    with pytest.raises(refused, match="64 bytes"):
        sign_manifest.verify(with_(signature=base64.b64encode(bytes(raw[:63])).decode()), key.public_key())
    with pytest.raises(refused, match="not this key's"):
        sign_manifest.verify(with_(signed=base64.b64encode(bytes(text) + b" ").decode()), key.public_key())
    # The fields a Hatch would install from, changed beside an honest statement.
    with pytest.raises(refused, match="another version"):
        sign_manifest.verify(with_(version="2026.12.15"), key.public_key())
    moved = json.loads(good)
    moved["builds"][0]["ota"]["path"] = "https://elsewhere.example/a.bin"
    with pytest.raises(refused, match="another version"):
        sign_manifest.verify(json.dumps(moved).encode(), key.public_key())
    # Nothing, no statement, too much.
    for bad in (b"", b"{}", b"[]", b"not json", json.dumps({k: v for k, v in doc.items() if k != "signature"}).encode()):
        with pytest.raises(refused):
            sign_manifest.verify(bad, key.public_key())
    # A KEY TWICE (a Hatch refuses the file; one JSON reader would take the first, another the last): an honest
    # statement and signature with a second "signed", "version" or "path" beside them.
    text_of = good.decode()
    for twice in (text_of.replace('"signed"', '"signed": "QUJD",\n "signed"', 1),
                  text_of.replace('"version"', '"version": "2026.12.15",\n "version"', 1),
                  text_of.replace('"path"', '"path": "other.bin", "path"', 1)):
        assert json.loads(twice)                    # (still JSON to a lenient reader)
        with pytest.raises(refused, match="no key twice"):
            sign_manifest.verify(twice.encode(), key.public_key())
    for not_json in (b"\xef\xbb\xbf" + good, good.replace(b'"ESP32"', b"NaN"), good + b"{}",
                     json.dumps({**doc, "deep": [[[[[[[[1]]]]]]]]}).encode()):
        with pytest.raises(refused):
            sign_manifest.verify(not_json, key.public_key())
    # BASE64 NOT AS AN ENCODER WRITES IT: the bits a padded group leaves over set to something. A lenient decoder
    # gives the same bytes (so the signature would hold); a Hatch refuses the text, and so does this.
    sloppy = doc["signature"][:-3] + chr(ord(doc["signature"][-3]) + 1) + "=="
    assert doc["signature"].endswith("==") and base64.b64decode(sloppy) == base64.b64decode(doc["signature"])
    with pytest.raises(refused, match="as an encoder writes it"):
        sign_manifest.verify(with_(signature=sloppy), key.public_key())
    assert sign_manifest.decode_base64("aGF0Y2g=") == b"hatch"
    for not_canonical in ("aGF0Y2h=", "aGF0Yx==", "aGF0Y2g", "aGF0\nY2g=", "aGF0-2g="):
        with pytest.raises(ValueError):
            sign_manifest.decode_base64(not_canonical)
    with pytest.raises(refused, match="larger than a Hatch reads"):
        sign_manifest.verify(good + b" " * 8192, key.public_key())
    # Another image than the one signed for.
    with pytest.raises(refused, match="not the one"):
        sign_manifest.verify(good, key.public_key(), image[:-1] + b"\x00")
    # What cannot be signed.
    for version in ("", "2026 12", "2026\n12"):
        with pytest.raises(refused):
            sign_manifest.sign(key, image, version, "stable", "a.bin")
    with pytest.raises(refused):
        sign_manifest.sign(key, b"", "v", "stable", "a.bin")
    with pytest.raises(refused):
        sign_manifest.sign(key, b"x" * (3 * 1024 * 1024 + 1), "v", "stable", "a.bin")
    with pytest.raises(refused, match="shorten the summary"):
        sign_manifest.sign(key, image, "v", "stable", "a.bin", summary="s" * 8192)


def test_the_script_signs_only_for_an_image_that_holds_its_key(tmp_path):
    key, private, public = new_key(tmp_path)
    other, other_private, _ = new_key(tmp_path, "other")
    image = tmp_path / "firmware.ota.bin"
    image.write_bytes(image_for(key))
    args = [sys.executable, str(SCRIPT), "--image", str(image), "--version", "2026.12.14", "--channel", "stable", "--out", str(tmp_path / "out")]
    wrong = subprocess.run(args + ["--key", str(other_private)], capture_output=True, text=True)
    assert wrong.returncode == 1 and "does not hold this key's public half" in wrong.stderr and not (tmp_path / "out").exists()
    assert subprocess.run(args + ["--key", str(other_private), "--any-image"], capture_output=True, text=True).returncode == 0
    # An image built with two keys (the one in use and a spare) is signed for by either of them, and by no third.
    spare, spare_private, spare_public = new_key(tmp_path, "spare")
    both = tmp_path / "both.ota.bin"
    both.write_bytes(image_for(key, also=sign_manifest.public_point(spare.public_key())))
    for signer in (private, spare_private):
        done = subprocess.run([sys.executable, str(SCRIPT), "--image", str(both), "--version", "2026.12.14", "--channel", "stable",
                               "--out", str(tmp_path / "both"), "--key", str(signer)], capture_output=True, text=True)
        assert done.returncode == 0, done.stderr
    assert subprocess.run([sys.executable, str(SCRIPT), "--image", str(both), "--version", "2026.12.14", "--channel", "stable",
                           "--out", str(tmp_path / "both"), "--key", str(other_private)], capture_output=True, text=True).returncode == 1
    # The value of update_public_key for such a build: both, with a comma. Not the same key twice, not three.
    shown = subprocess.run([sys.executable, str(SCRIPT), "--public-hex", str(public), str(spare_public)], capture_output=True, text=True)
    assert shown.returncode == 0 and shown.stdout.strip() == (sign_manifest.public_point(key.public_key()).hex() + ","
                                                              + sign_manifest.public_point(spare.public_key()).hex())
    for too_many in ([str(public), str(public)], [str(public), str(spare_public), str(tmp_path / "other.pub.pem")]):
        assert subprocess.run([sys.executable, str(SCRIPT), "--public-hex", *too_many], capture_output=True, text=True).returncode == 1
    # The public key for a build: 130 hex digits, and never from a private key file.
    shown = subprocess.run([sys.executable, str(SCRIPT), "--public-hex", str(public)], capture_output=True, text=True)
    assert shown.returncode == 0 and shown.stdout.strip() == sign_manifest.public_point(key.public_key()).hex()
    no = subprocess.run([sys.executable, str(SCRIPT), "--public-hex", str(private)], capture_output=True, text=True)
    assert no.returncode == 1 and "private key file" in no.stderr and no.stdout == ""
    # A key file that is not one says so without quoting it.
    junk = tmp_path / "junk.pem"
    junk.write_text("-----BEGIN PRIVATE KEY-----\nc2VjcmV0c2VjcmV0\n-----END PRIVATE KEY-----\n")
    bad = subprocess.run(args + ["--key", str(junk)], capture_output=True, text=True)
    assert bad.returncode == 1 and "c2VjcmV0" not in bad.stderr + bad.stdout


def test_the_script_signs_only_under_the_name_the_image_calls_itself(tmp_path):
    """A manifest whose version is not the image's own name would be installed every night for ever: after it, the
    Hatch still calls itself something older than the manifest."""
    key, private, _ = new_key(tmp_path)
    image = tmp_path / "firmware.ota.bin"
    image.write_bytes(image_for(key, version="2026.12.14"))

    def sign_as(version, *more):
        return subprocess.run([sys.executable, str(SCRIPT), "--image", str(image), "--version", version, "--channel", "stable",
                               "--key", str(private), "--out", str(tmp_path / "out"), *more], capture_output=True, text=True)
    assert sign_as("2026.12.14").returncode == 0
    for typo in ("2026.12.15", "2026.12.1", "026.12.14", "12.14", "2026.12.14-rc1", "ESP32", "version"):
        done = sign_as(typo)
        assert done.returncode == 1 and "does not call itself" in done.stderr, typo
        assert sign_as(typo, "--any-image").returncode == 1            # nothing overrides it
    names = sign_manifest.image_names_version
    assert names(b"\x00Project hatch.rest-esphome version 2026.12.14\x00", "2026.12.14")
    assert not names(b"\x00Project hatch.rest-esphome version 2026.12.14-rc2\x00", "2026.12.14")
    assert not names(b"\x002026.12.14\x00ESPHome version 2026.12.14 compiled on\x00", "2026.12.14")   # ESPHome's own version is not the build's
    assert not names(b"", "") and not names(b"Project a version \x00", "") and not names(b"Project a version b c\x00", "b c")


def test_a_test_build_is_not_signed_with_the_key_hatches_trust(tmp_path, capsys):
    """A build made to fall over, or never to prove itself, says so in its image. Signed with the release key and a
    higher version it would install itself on every Hatch with automatic updates."""
    release, release_private, release_public = new_key(tmp_path, "release")
    scratch, scratch_private, _ = new_key(tmp_path, "scratch")
    mark = b"\x00[W][test] hatch-test-build: falling over on purpose\x00"
    both = sign_manifest.public_point(scratch.public_key())
    test_image, real_image = tmp_path / "test.ota.bin", tmp_path / "real.ota.bin"
    test_image.write_bytes(image_for(release, also=both + mark))
    real_image.write_bytes(image_for(release, also=both))

    def sign_with(image, private, *more):
        return sign_manifest.main(["--image", str(image), "--version", "2026.12.14", "--channel", "early", "--key", str(private),
                                   "--out", str(tmp_path / "out"), *more], release_keys=[release_public])
    assert sign_with(test_image, release_private) == 1 and "test build" in capsys.readouterr().err
    assert sign_with(test_image, release_private, "--any-image") == 1          # --any-image does not override it
    assert not (tmp_path / "out").exists()
    assert sign_with(test_image, scratch_private) == 0                         # a key made for the test signs anything
    # (The test build was published as this version to that folder; a version's file is never given other bytes.)
    assert sign_with(real_image, release_private) == 1 and "published once" in capsys.readouterr().err
    shutil.rmtree(tmp_path / "out")
    assert sign_with(real_image, release_private) == 0
    # A release key file that cannot be read is no way round.
    assert sign_manifest.is_release_key(scratch.public_key(), [tmp_path / "missing.pub.pem"])
    assert not sign_manifest.is_release_key(scratch.public_key(), [release_public]) and sign_manifest.is_release_key(release.public_key(), [release_public])
    # The project's own key is the one looked for when nothing else is said, and the marks are in the firmware's
    # sources where the two kinds of test build are made.
    assert ROOT / "esphome/update-key.pub.pem" in sign_manifest.RELEASE_PUBLIC_KEYS
    release_yaml = (ROOT / "esphome/hatch-release.yaml").read_text()
    crash = next(line for line in release_yaml.splitlines() if "if (${crash_at_start})" in line)
    assert "hatch-test-build" in crash
    fallback = (ROOT / "esphome/components/hatch_fallback/hatch_fallback.cpp").read_text()
    marked = fallback[fallback.index("#ifdef HATCH_FALLBACK_NEVER_GOOD"):]
    assert "hatch-test-build" in marked[:marked.index("#endif")] and fallback.count("hatch-test-build") == 1
    init = (ROOT / "esphome/components/hatch_fallback/__init__.py").read_text()
    assert 'if config["never_good"]:' in init and 'cg.add_define("HATCH_FALLBACK_NEVER_GOOD")' in init
    # No build that is not a test build carries the mark: it is nowhere else in what goes into an image.
    for source in sorted((ROOT / "esphome/components").rglob("*")):
        if source.suffix in (".cpp", ".h", ".py", ".yaml") and source.name != "hatch_fallback.cpp":
            assert "hatch-test-build" not in "\n".join(line for line in source.read_text().splitlines() if "//" not in line and "#" not in line), source


# ---- the check the Hatch makes, with the library it makes it with ----
def mbedtls_source():
    """mbedTLS as ESP-IDF ships it (a firmware build leaves the framework in ESPHome's cache)."""
    roots = [Path(p) for p in os.environ.get("HATCH_MBEDTLS", "").split(os.pathsep) if p]
    roots += sorted(Path.home().glob(".cache/esphome/idf/frameworks/*/components/mbedtls/mbedtls"), reverse=True)
    for root in roots:
        if (root / "library/ecdsa.c").exists():
            return root
    pytest.skip("build the firmware once: mbedTLS comes with ESP-IDF")


@pytest.fixture(scope="module")
def verify_exe(tmp_path_factory):
    root, build = mbedtls_source(), tmp_path_factory.mktemp("mbedtls")
    sources = ["bignum.c", "bignum_core.c", "constant_time.c", "ecp.c", "ecp_curves.c", "ecdsa.c", "asn1parse.c", "asn1write.c",
               "sha256.c", "platform.c", "platform_util.c"]
    flags = ["-O1", "-I", str(root / "include"), "-I", str(root / "library"), "-I", str(HOST),
             '-DMBEDTLS_CONFIG_FILE="mbedtls_host_config.h"']
    objects = []
    for name in sources:
        obj = build / (name + ".o")
        subprocess.run([shutil.which("cc"), "-c", *flags, str(root / "library" / name), "-o", str(obj)], check=True)
        objects.append(str(obj))
    exe = build / "verify_main"
    subprocess.run([shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(COMPONENT), *flags[1:],
                    str(HOST / "verify_main.cpp"), str(COMPONENT / "ecdsa_p256.cpp"), *objects, "-o", str(exe)], check=True)
    return exe


def test_the_hatchs_own_check_on_real_signatures(tmp_path, verify_exe):
    key, _, _ = new_key(tmp_path)
    other, _, _ = new_key(tmp_path, "other")
    image = image_for(key)
    doc = json.loads(sign_manifest.sign(key, image, "2026.12.14", "stable", "hatch-rest.ota.bin"))
    point, signed, signature = sign_manifest.public_point(key.public_key()).hex(), doc["signed"], doc["signature"]

    def check(point, signed, signature):
        return subprocess.run([str(verify_exe), point, signed, signature], check=True, capture_output=True, text=True).stdout.strip()
    b64 = lambda raw: base64.b64encode(bytes(raw)).decode()  # noqa: E731
    assert check(point, signed, signature) == (f"SIGNED 2026.12.14 hatch-rest.ota.bin {hashlib.md5(image).hexdigest()} "
                                               f"{hashlib.sha256(image).hexdigest()} {len(image)} stable")
    # Another key.
    assert check(sign_manifest.public_point(other.public_key()).hex(), signed, signature) == "NOT_OURS"
    # A build with two keys (the one in use and a spare) takes what either signed, in either order, and no third's.
    third = ec.generate_private_key(ec.SECP256R1())
    other_point, third_point = sign_manifest.public_point(other.public_key()).hex(), sign_manifest.public_point(third.public_key()).hex()
    assert check(f"{point},{other_point}", signed, signature).startswith("SIGNED 2026.12.14 ")
    assert check(f"{other_point},{point}", signed, signature).startswith("SIGNED 2026.12.14 ")
    assert check(f"{other_point},{third_point}", signed, signature) == "NOT_OURS"
    # Not a point of the curve at all.
    assert check("04" + "11" * 64, signed, signature) == "NOT_OURS"
    text, raw = base64.b64decode(signed), base64.b64decode(signature)
    # Every single bit of the signature, and a bit in every byte of the statement.
    for i in range(64):
        for bit in range(8):
            assert check(point, signed, b64(raw[:i] + bytes([raw[i] ^ 1 << bit]) + raw[i + 1:])) == "NOT_OURS"
    for i in range(len(text)):
        assert check(point, b64(text[:i] + bytes([text[i] ^ 1 << (i % 8)]) + text[i + 1:]), signature) == "NOT_OURS"
    # Other spacing is other bytes.
    assert check(point, b64(text + b" "), signature) == "NOT_OURS"
    assert check(point, b64(text.replace(b"\n", b"\r\n")), signature) == "NOT_OURS"
    assert check(point, b64(text[:-1]), signature) == "NOT_OURS"
    # Cut short, too long, nothing, far too much.
    assert check(point, signed, b64(raw[:63])) == "MALFORMED"
    assert check(point, signed, b64(raw + b"\x00")) == "MALFORMED"
    assert check(point, signed, b64(bytes(64))) == "NOT_OURS"          # r = s = 0
    assert check(point, signed, b64(b"\xff" * 64)) == "NOT_OURS"       # r, s past the curve's order
    assert check(point, "", signature) == "MISSING" and check(point, signed, "") == "MISSING"
    assert check(point, b64(b"x" * 1025), signature) == "MALFORMED"
    assert check(point, "A" * 100000, signature) == "MALFORMED"
    # Signed by the publisher, and not a statement.
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature
    r, s = decode_dss_signature(key.sign(b"hello", ec.ECDSA(hashes.SHA256())))
    assert check(point, b64(b"hello"), b64(r.to_bytes(32, "big") + s.to_bytes(32, "big"))) == "MALFORMED"
    # The script and the Hatch agree on what a statement is.
    assert sign_manifest.parse_statement(text)["version"] == "2026.12.14"


def test_verify_names_the_channel_and_warns_when_the_file_is_the_other_channels(tmp_path, capsys):
    key, private, public = new_key(tmp_path)
    image = image_for(key)
    (tmp_path / "image.bin").write_bytes(image)
    out = tmp_path / "out"
    for channel in ("stable", "early"):
        assert sign_manifest.main(["--image", str(tmp_path / "image.bin"), "--version", "2026.12.14", "--channel", channel,
                                   "--key", str(private), "--out", str(out)]) == 0
    capsys.readouterr()
    for name, channel in (("manifest.json", "stable"), ("manifest-early.json", "early")):
        assert sign_manifest.main(["--verify", str(out / name), "--public-key", str(public)]) == 0
        said = capsys.readouterr()
        assert f"signed for the {channel} channel" in said.out and "warning" not in said.err
    # One channel's manifest copied to the other's file name: said, loudly (the Hatches refuse it).
    swapped = tmp_path / "swapped"
    swapped.mkdir()
    shutil.copyfile(out / "manifest-early.json", swapped / "manifest.json")
    shutil.copyfile(out / "manifest.json", swapped / "manifest-early.json")
    for name, read_for, signed_for in (("manifest.json", "stable", "early"), ("manifest-early.json", "early", "stable")):
        assert sign_manifest.main(["--verify", str(swapped / name), "--public-key", str(public)]) == 0
        said = capsys.readouterr()
        assert f"signed for the {signed_for} channel" in said.out
        assert "warning" in said.err and f"the {read_for} channel's file" in said.err and "never copy" in said.err
    # A file name of one's own says nothing about a channel.
    shutil.copyfile(out / "manifest-early.json", tmp_path / "mine.json")
    assert sign_manifest.main(["--verify", str(tmp_path / "mine.json"), "--public-key", str(public)]) == 0
    assert "warning" not in capsys.readouterr().err
    # A statement without a channel is not a statement (as on the Hatch).
    doc = json.loads((out / "manifest.json").read_text())
    text = base64.b64decode(doc["signed"]).decode()
    bare = "".join(line for line in text.splitlines(keepends=True) if not line.startswith("channel=")).encode()
    r, s_ = decode_dss(key.sign(bare, ec.ECDSA(hashes.SHA256())))
    doc["signed"], doc["signature"] = base64.b64encode(bare).decode(), base64.b64encode(r.to_bytes(32, "big") + s_.to_bytes(32, "big")).decode()
    with pytest.raises(sign_manifest.Refused):
        sign_manifest.verify(json.dumps(doc).encode(), key.public_key())
    # --newer-than: what a Hatch on that version takes by itself.
    assert sign_manifest.main(["--verify", str(out / "manifest.json"), "--public-key", str(public), "--newer-than", "2026.12.13"]) == 0
    assert sign_manifest.main(["--verify", str(out / "manifest.json"), "--public-key", str(public), "--newer-than", "2026.12.14-rc2"]) == 0
    for not_older in ("2026.12.14", "2026.12.014", "2026.12.15", "2026.12.15-rc1"):
        assert sign_manifest.main(["--verify", str(out / "manifest.json"), "--public-key", str(public), "--newer-than", not_older]) == 1


VERSION_TABLE = (
    # a, b, how a stands to b
    ("2026.12.08", "2026.12.07", 1), ("2026.12.07", "2026.12.07", 0), ("2026.12.7", "2026.12.07", 0),
    ("2026.012.07", "2026.12.7", 0), ("2026.12.10", "2026.12.9", 1), ("2027.1.1", "2026.12.31", 1),
    ("2026.12.07.1", "2026.12.07", 1), ("2026.12.08-rc1", "2026.12.08", -1), ("2026.12.8-rc1", "2026.12.08", -1),
    ("2026.12.08-rc1", "2026.12.07", 1), ("2026.12.09", "2026.12.08-rc1", 1), ("2026.12.08-rc10", "2026.12.08-rc9", 1),
    ("2026.12.08-rc2", "2026.12.08-rc1", 1), ("2026.12.08-rc1", "2026.12.08-beta3", 1), ("2026.12.08-rc01", "2026.12.8-rc1", 0),
    ("2026.12.08-rc1.1", "2026.12.08-rc1", 1), ("dev", "2026.12.07", 1), ("", "2026.12.07", -1), ("", "", 0),
    ("0.0.0-ci", "0.0.0", -1),
)


def test_version_names_compare_the_same_on_the_hatch_and_in_the_script(tmp_path):
    """One rule in two places (trial.h: compare_versions; sign_manifest.py): the table is run through both."""
    for a, b, order in VERSION_TABLE:
        assert sign_manifest.compare_versions(a, b) == order, (a, b)
        assert sign_manifest.compare_versions(b, a) == -order, (b, a)
    rows = "".join(f'  {{"{a}", "{b}", {order}}},\n' for a, b, order in VERSION_TABLE)
    source = tmp_path / "versions.cpp"
    source.write_text('#include "esphome/components/hatch_fallback/trial.h"\n#include <cstdio>\n'
                      "struct Row { const char *a, *b; int order; };\nstatic const Row ROWS[] = {\n" + rows + "};\n"
                      "int main() {\n  using esphome::hatch_fallback::compare_versions;\n  for (const Row &row : ROWS) {\n"
                      "    const int got = compare_versions(row.a, row.b), back = compare_versions(row.b, row.a);\n"
                      "    if ((got > 0) - (got < 0) != row.order || (back > 0) - (back < 0) != -row.order) {\n"
                      '      std::printf("differs: %s %s\\n", row.a, row.b);\n      return 1;\n    }\n  }\n'
                      '  std::printf("versions ok\\n");\n  return 0;\n}\n')
    exe = tmp_path / "versions"
    subprocess.run([shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT), str(source), "-o", str(exe)], check=True)
    assert "versions ok" in subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout


# ---- the build ----
def test_the_key_a_build_is_given():
    import esphome.components
    import esphome.config_validation as cv
    if str(ROOT / "esphome/components") not in esphome.components.__path__:
        esphome.components.__path__.append(str(ROOT / "esphome/components"))
    from esphome.components.hatch_update.update import CONFIG_SCHEMA, public_key, public_keys
    key = ec.generate_private_key(ec.SECP256R1())
    point = sign_manifest.public_point(key.public_key())
    assert public_key("") == b"" and public_key(point.hex()) == point and public_key(point.hex().upper()) == point
    for bad in (point.hex()[:-2], "02" + point.hex()[2:], point.hex()[:-2] + ("00" if point[-1] else "01"), "zz" * 65, "04" + "00" * 64):
        with pytest.raises(cv.Invalid):
            public_key(bad)
    config = CONFIG_SCHEMA({"id": "firmware_update", "name": "Firmware", "unsigned": True})
    assert config["public_key"] == ()           # a build of one's own: no check, and the page says so
    # One key as before (the substitution's single value); two as a list, or as one text with a comma.
    spare = sign_manifest.public_point(ec.generate_private_key(ec.SECP256R1()).public_key())
    assert public_keys(point.hex()) == (point,) and public_keys("") == () and public_keys(" ") == ()
    assert public_keys(f"{point.hex()},{spare.hex()}") == (point, spare) == public_keys([point.hex(), spare.hex()])
    assert public_keys(f"{point.hex()}, {spare.hex().upper()}") == (point, spare) and public_keys(f"{point.hex()},{point.hex()}") == (point,)
    third = sign_manifest.public_point(ec.generate_private_key(ec.SECP256R1()).public_key())
    for bad in (f"{point.hex()},{spare.hex()},{third.hex()}", f"{point.hex()},zz", [point.hex(), "04" + "00" * 64]):
        with pytest.raises(cv.Invalid):
            public_keys(bad)
    config = CONFIG_SCHEMA({"id": "firmware_update_two", "name": "Firmware Two", "public_key": f"{point.hex()},{spare.hex()}"})
    assert config["public_key"] == (point, spare)
    code = (COMPONENT / "update.py").read_text()
    assert "cg.add(var.add_public_key(data))" in code and "config[CONF_KEY_DATA_ID], config[CONF_SPARE_KEY_DATA_ID]" in code


def test_every_install_goes_through_the_check():
    release = (ROOT / "esphome/hatch-release.yaml").read_text()
    body = "\n".join(line for line in release.splitlines() if not line.lstrip().startswith("#"))
    front = body[body.index("- platform: hatch_update"):body.index("switch:")]
    assert 'public_key: "${update_public_key}"' in front and 'update_public_key: ""' in body
    assert "unsigned: ${update_unsigned}" in front and 'update_unsigned: "false"' in body
    # The page and the night's own update ask the one entity.
    assert "update_id: firmware_update" in body and "id(firmware_update).night(now.day_of_year, now.minute);" in body
    # There is no way to switch the check off for an address, and no key in the config that is not the build's.
    assert "skip" not in front and "trust" not in front
    # ESPHome's own install from a web address is reached from one place: the outcome of a build without a key.
    code = (COMPONENT / "hatch_update.cpp").read_text()
    assert code.count("ota_->flash()") == 1
    unchecked = code[code.index("case Installed::UNCHECKED:"):code.index("case Installed::REFUSED:")]
    assert "ota_->flash()" in unchecked
    # The page says when a build does not check, and why an update was refused.
    page = "".join(p.read_text() for p in sorted((ROOT / "esphome/components/hatch_web/page").iterdir()) if p.is_file())
    assert "Updates are not signature-checked" in page and "s.update.refused" in page
    header = (COMPONENT / "signed_manifest.h").read_text()
    assert "This update is not signed by this firmware's publisher" in header
    # A download that is not the signed image has a reason of its own (updater_test.cpp: which is given when).
    assert "The download did not match; try again later" in header and "The update changed: check again" in header


def test_a_build_without_a_key_must_say_so():
    """The release configuration does not build an image that checks nothing by an oversight."""
    import esphome.components
    import esphome.config_validation as cv
    if str(ROOT / "esphome/components") not in esphome.components.__path__:
        esphome.components.__path__.append(str(ROOT / "esphome/components"))
    from esphome.components.hatch_update.update import CONFIG_SCHEMA
    point = sign_manifest.public_point(ec.generate_private_key(ec.SECP256R1()).public_key())
    count = iter(range(1000))

    def schema(**more):
        n = next(count)          # (ESPHome refuses two entities of one name, in one run as in one configuration)
        return CONFIG_SCHEMA({"id": f"unsigned_test_{n}", "name": f"Unsigned Test {n}", **more})
    for empty in ("", " ", ",", " , ,", []):
        with pytest.raises(cv.Invalid, match="public_key is empty"):
            schema(**{"public_key": empty})
        with pytest.raises(cv.Invalid, match="public_key is empty"):
            schema(**{"public_key": empty, "unsigned": False})
        assert schema(**{"public_key": empty, "unsigned": True})["public_key"] == ()
    with pytest.raises(cv.Invalid, match="public_key is empty"):
        schema()
    assert schema(**{"public_key": point.hex()})["public_key"] == (point,)
    # Both at once is a mistake, not a choice.
    with pytest.raises(cv.Invalid, match="one or the other"):
        schema(**{"public_key": point.hex(), "unsigned": True})
    # How often it looks by itself.
    assert schema(**{"unsigned": True})["update_interval"].total_milliseconds == 12 * 3600 * 1000
    for bad in ("1s", "400d"):
        with pytest.raises(cv.Invalid):
            schema(**{"unsigned": True, "update_interval": bad})
