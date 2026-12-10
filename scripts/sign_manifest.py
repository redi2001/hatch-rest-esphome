#!/usr/bin/env python3
"""Write and check the signed update manifest a Hatch fetches.

A manifest is ESPHome's update format (name, version, builds[].ota.path / md5) with two more fields:

  "signed":    base64 of the statement, a short text:
                   hatch-update 1
                   version=<name of the build>
                   path=<the image's file name, beside the manifest>
                   md5=<32 hex>
                   sha256=<64 hex>
                   size=<bytes>
                   channel=<stable or early>
  "signature": base64 of 64 bytes (r then s): ECDSA on P-256 over the SHA-256 of exactly the statement's bytes.

A Hatch whose firmware holds the public key installs only what a statement signed with the private key names
(esphome/components/hatch_update/signed_manifest.h). A Hatch on a firmware from before the check reads the fields
it knows and ignores these two.

  Sign:    sign_manifest.py --image hatch-release.ota.bin --version 2026.12.14 --channel early --key private.pem
                            [--summary "What is new"] [--out DIR]
           copies the image to DIR/hatch-rest-2026.12.14.ota.bin and writes DIR/manifest-early.json (stable:
           manifest.json), whose signed statement names that file. The image's name holds the version, the same
           for both channels: a manifest can only ever point at the bytes it was signed for, however long a
           server keeps an older copy of either file. For the stable channel the image is also copied to
           DIR/hatch-rest.ota.bin, the fixed name the install guide and flash-hatch.cmd download (no manifest
           names it); --also-fixed-name writes the early channel's fixed-name copy (hatch-rest-early.ota.bin)
           too. Afterwards it lists the versioned images in DIR that neither manifest names any more (it does
           not delete them). It refuses
             - an image that does not hold the public key of the private key it signs with: Hatches on that image
               could not take the next update (--any-image signs it anyway);
             - a --version that is not the name the image calls itself: a Hatch would install it, still find the
               manifest's version "newer" than its own, and install it again every night;
             - a test build (one made to fall over or never to prove itself: its image says "hatch-test-build")
               with the project's own key (esphome/update-key*.pub.pem): every Hatch would take it. A key made
               for a test signs anything. Nothing overrides this.
  Check:   sign_manifest.py --verify manifest.json --public-key public.pem [--image the-image.bin]
                            [--newer-than 2026.12.10]
           says which channel the manifest is signed for, and warns when that is not the channel its file name
           is read for (manifest.json: stable, manifest-early.json: early): Hatches at the built-in addresses
           refuse a manifest signed for the other channel, so one channel's file is never copied to the other;
           each is signed for itself. --newer-than refuses a version a Hatch on that one would not take by itself.
  The key for a build:  sign_manifest.py --public-hex public.pem [spare.pub.pem]
           (the value of the update_public_key substitution: one key, or the key in use and a spare, with a comma)

No key is ever printed, other than the public one by --public-hex.
"""
import argparse
import base64
import hashlib
import json
import pathlib
import re
import shutil
import sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature

NAME = "Hatch Rest and Rest+ (ESPHome)"
# For each channel: its manifest, and the fixed name a copy of its image can be kept under (named by no manifest).
FILES = {"stable": ("manifest.json", "hatch-rest.ota.bin"),
         "early": ("manifest-early.json", "hatch-rest-early.ota.bin")}
IMAGE_PREFIX, IMAGE_SUFFIX = "hatch-rest-", ".ota.bin"
MAX_MANIFEST = 8192      # what a Hatch will read
MAX_STATEMENT = 1024
MAX_IMAGE = 3 * 1024 * 1024
MAX_DEPTH = 8            # objects and lists inside one another, as a Hatch reads them
KEYS = ("version", "path", "md5", "sha256", "size", "channel")
DIGITS = "0123456789"
# What a build made for trying the safety nets out carries in its image (hatch-release.yaml: crash_at_start;
# hatch_fallback: never_good).
TEST_BUILD_MARK = b"hatch-test-build"
# The public halves of the keys that Hatches in use trust: this project's, beside the firmware's configs.
RELEASE_PUBLIC_KEYS = sorted((pathlib.Path(__file__).resolve().parents[1] / "esphome").glob("update-key*.pub.pem"))


class Refused(Exception):
    """Why a manifest is not signed, or cannot be."""


def public_point(public_key) -> bytes:
    """The 65 bytes a firmware holds: 04, x, y."""
    if not isinstance(public_key, ec.EllipticCurvePublicKey) or not isinstance(public_key.curve, ec.SECP256R1):
        raise Refused("the key is not an ECDSA P-256 key")
    return public_key.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)


def load_private(path):
    try:
        key = serialization.load_pem_private_key(pathlib.Path(path).read_bytes(), password=None)
    except Exception:  # the reason could quote the file: say only that it failed
        raise Refused("the private key file could not be read") from None
    if not isinstance(key, ec.EllipticCurvePrivateKey) or not isinstance(key.curve, ec.SECP256R1):
        raise Refused("the key is not an ECDSA P-256 key")
    return key


def load_public(path):
    data = pathlib.Path(path).read_bytes()
    if b"PRIVATE KEY" in data:
        raise Refused("that is a private key file: give the public one")
    try:
        key = serialization.load_pem_public_key(data)
    except Exception:
        raise Refused("the public key file could not be read") from None
    public_point(key)
    return key


def image_names_version(image: bytes, version: str) -> bool:
    """Whether the image calls itself `version`: ESPHome puts "Project <name> version <version>" into every build
    that has a project version, as one text (what a Hatch compares a manifest's version with)."""
    if not version or any(not 0x21 <= ord(c) <= 0x7e for c in version):
        return False
    return re.search(rb"Project [!-~]+ version " + re.escape(version.encode()) + rb"\x00", image) is not None


def is_test_build(image: bytes) -> bool:
    return TEST_BUILD_MARK in image


def is_release_key(public_key, release_files=None) -> bool:
    """Whether this is one of the keys Hatches in use trust (a release key file that cannot be read counts as one:
    better to refuse than to guess)."""
    point = public_point(public_key)
    for path in RELEASE_PUBLIC_KEYS if release_files is None else release_files:
        try:
            if public_point(load_public(path)) == point:
                return True
        except (Refused, OSError):
            return True
    return False


def load_manifest(manifest: bytes) -> dict:
    """The manifest as JSON read one way only, as a Hatch reads it (signed_manifest.h: manifest_fields): one object,
    no key twice in any object, nothing that is not JSON, nothing nested deeper than a Hatch follows."""
    def no_twice(pairs):
        keys = [k for k, _ in pairs]
        if len(set(keys)) != len(keys):
            raise ValueError("a key twice")
        return dict(pairs)

    def not_json(name):
        raise ValueError(name)

    def depth(value):
        if isinstance(value, dict):
            return 1 + max((depth(v) for v in value.values()), default=0)
        if isinstance(value, list):
            return 1 + max((depth(v) for v in value), default=0)
        return 0
    try:
        doc = json.loads(manifest.decode("utf-8"), object_pairs_hook=no_twice, parse_constant=not_json)
    except RecursionError:
        raise ValueError("nested too deep") from None
    if not isinstance(doc, dict) or depth(doc) > MAX_DEPTH:
        raise ValueError("not a manifest")
    return doc


def decode_base64(text: str) -> bytes:
    """Standard base64 as an encoder writes it and nothing else (signed_manifest.h: base64_decode)."""
    raw = base64.b64decode(text, validate=True)
    if base64.b64encode(raw).decode("ascii") != text:
        raise ValueError("not as an encoder writes it")
    return raw


def statement_text(fields: dict) -> bytes:
    """The one way a statement is written."""
    lines = ["hatch-update 1"]
    for key in KEYS:
        value = str(fields[key])
        if not value or any(not 0x21 <= ord(c) <= 0x7e for c in value):
            raise Refused(f"{key}: letters, digits and signs only, no spaces")
        lines.append(f"{key}={value}")
    text = ("\n".join(lines) + "\n").encode("ascii")
    if len(text) > MAX_STATEMENT:
        raise Refused("the statement is too long")
    return text


def parse_statement(text: bytes) -> dict:
    """As the firmware reads it (signed_manifest.h: parse_statement)."""
    try:
        lines = text.decode("ascii").split("\n")
    except UnicodeDecodeError:
        raise Refused("the statement is not plain text") from None
    if len(text) > MAX_STATEMENT or lines[0] != "hatch-update 1" or lines[-1] != "":
        raise Refused("the statement is not in the format this reads")
    fields = {}
    for line in lines[1:-1]:
        key, eq, value = line.partition("=")
        if not eq or key not in KEYS or key in fields or not value or any(not 0x21 <= ord(c) <= 0x7e for c in value):
            raise Refused("the statement is not in the format this reads")
        fields[key] = value
    hexes = set("0123456789abcdef")
    if (set(fields) != set(KEYS) or len(fields["md5"]) != 32 or not set(fields["md5"]) <= hexes
            or len(fields["sha256"]) != 64 or not set(fields["sha256"]) <= hexes
            or not fields["size"].isdigit() or fields["size"][0] == "0" or len(fields["size"]) > 8
            or not 0 < int(fields["size"]) <= MAX_IMAGE):
        raise Refused("the statement is not in the format this reads")
    fields["size"] = int(fields["size"])
    return fields


def sign(private_key, image: bytes, version: str, channel: str, path: str, summary: str = "", release_url: str = "",
         name: str = NAME) -> bytes:
    """The manifest's bytes for this image."""
    if not 0 < len(image) <= MAX_IMAGE:
        raise Refused("the image is empty or larger than a firmware slot")
    if "/" in path or "http" in path:
        raise Refused("the image's name is a file name beside the manifest")
    md5 = hashlib.md5(image).hexdigest()
    text = statement_text({"version": version, "path": path, "md5": md5, "sha256": hashlib.sha256(image).hexdigest(),
                           "size": len(image), "channel": channel})
    r, s = decode_dss_signature(private_key.sign(text, ec.ECDSA(hashes.SHA256())))
    ota = {"md5": md5, "path": path}
    if summary:
        ota["summary"] = summary
    if release_url:
        ota["release_url"] = release_url
    manifest = {"name": name, "version": version, "builds": [{"chipFamily": "ESP32", "ota": ota}],
                "signed": base64.b64encode(text).decode(),
                "signature": base64.b64encode(r.to_bytes(32, "big") + s.to_bytes(32, "big")).decode()}
    data = (json.dumps(manifest, indent=1) + "\n").encode()
    if len(data) > MAX_MANIFEST:
        raise Refused("the manifest is larger than a Hatch reads: shorten the summary")
    verify(data, private_key.public_key(), image)
    return data


def verify(manifest: bytes, public_key, image: bytes | None = None) -> dict:
    """The statement of a manifest signed by this key, checked the way a Hatch checks it; Refused otherwise."""
    if not manifest or len(manifest) > MAX_MANIFEST:
        raise Refused("the manifest is empty or larger than a Hatch reads")
    try:
        doc = load_manifest(manifest)
    except ValueError:
        raise Refused("the manifest is not JSON as a Hatch reads it (one object, no key twice)") from None
    try:
        signed, signature = doc["signed"], doc["signature"]
        if not isinstance(signed, str) or not isinstance(signature, str):
            raise ValueError
    except (ValueError, KeyError, TypeError):
        raise Refused("the manifest has no statement and signature") from None
    try:
        text = decode_base64(signed)
        raw = decode_base64(signature)
    except ValueError:
        raise Refused("the statement or the signature is not base64 as an encoder writes it") from None
    if len(raw) != 64 or not text:
        raise Refused("the signature is not 64 bytes")
    try:
        public_key.verify(encode_dss_signature(int.from_bytes(raw[:32], "big"), int.from_bytes(raw[32:], "big")),
                          text, ec.ECDSA(hashes.SHA256()))
    except InvalidSignature:
        raise Refused("the signature is not this key's") from None
    fields = parse_statement(text)
    # What a Hatch compares before it installs: the fields ESPHome reads against the statement.
    try:
        ota = next(b["ota"] for b in doc["builds"] if b.get("chipFamily") == "ESP32")
        same = doc["version"] == fields["version"] and ota["path"] == fields["path"] and ota["md5"] == fields["md5"]
    except (KeyError, TypeError, StopIteration, AttributeError):
        same = False
    if not same:
        raise Refused("the manifest names another version, file or MD5 than its statement")
    if image is not None and (len(image) != fields["size"] or hashlib.sha256(image).hexdigest() != fields["sha256"]
                              or hashlib.md5(image).hexdigest() != fields["md5"]):
        raise Refused("the image is not the one the statement names")
    return fields


def compare_versions(a: str, b: str) -> int:
    """How two version names stand to each other, as a Hatch decides it (components/hatch_fallback/trial.h):
    below 0 when `a` is the older, 0 for the same version, above 0 when `a` is the newer. Dotted numbers compare as
    numbers (2026.12.7 is 2026.12.07); what follows the first "-" marks a pre-release, older than the same numbers
    without it (2026.12.08-rc1 < 2026.12.08); two pre-releases compare by that suffix, numbers in it as numbers."""
    def pieces(x: str, y: str) -> int:
        i = j = 0
        while i < len(x) and j < len(y):
            if x[i] in DIGITS and y[j] in DIGITS:
                i2, j2 = i, j
                while i2 < len(x) and x[i2] in DIGITS:
                    i2 += 1
                while j2 < len(y) and y[j2] in DIGITS:
                    j2 += 1
                m, n = int(x[i:i2]), int(y[j:j2])
                if m != n:
                    return 1 if m > n else -1
                i, j = i2, j2
            else:
                if x[i] != y[j]:
                    return 1 if x[i] > y[j] else -1
                i, j = i + 1, j + 1
        left_x, left_y = len(x) - i, len(y) - j
        return (left_x > left_y) - (left_x < left_y)

    core_a, pre_a, rest_a = a.partition("-")
    core_b, pre_b, rest_b = b.partition("-")
    numbers = pieces(core_a, core_b)
    if numbers:
        return numbers
    if bool(pre_a) != bool(pre_b):
        return -1 if pre_a else 1
    return pieces(rest_a, rest_b) if pre_a else 0


def image_name(version: str) -> str:
    """The file an image of this version is published as: the same for both channels, and never reused for other
    bytes (a version is one build)."""
    if not version or not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]*", version) or "http" in version:
        raise Refused("the version is not usable in a file name: letters, digits, '.', '_', '+' and '-' only")
    name = IMAGE_PREFIX + version + IMAGE_SUFFIX
    if name in {fixed for _, fixed in FILES.values()}:
        raise Refused("that version would give the image one of the fixed names")
    return name


def images_not_named(folder: pathlib.Path) -> list:
    """The versioned images in `folder` that neither channel's manifest names (a manifest that cannot be read names
    none)."""
    named = set()
    for manifest_name, _ in FILES.values():
        try:
            doc = load_manifest((folder / manifest_name).read_bytes())
            named.update(build["ota"]["path"] for build in doc["builds"])
        except (OSError, ValueError, KeyError, TypeError):
            pass
    fixed = {name for _, name in FILES.values()}
    return sorted(p.name for p in folder.glob(IMAGE_PREFIX + "*" + IMAGE_SUFFIX) if p.name not in named and p.name not in fixed)


def channel_of_file(name: str):
    """The channel a manifest of this file name is read for at the built-in addresses (None: a name of one's own)."""
    for channel, (manifest_name, _) in FILES.items():
        if pathlib.PurePath(name).name == manifest_name:
            return channel
    return None


def main(argv=None, release_keys=None) -> int:
    ap = argparse.ArgumentParser(description="Write and check a Hatch's signed update manifest.")
    ap.add_argument("--image")
    ap.add_argument("--version")
    ap.add_argument("--channel", choices=sorted(FILES))
    ap.add_argument("--summary", default="")
    ap.add_argument("--release-url", default="")
    ap.add_argument("--key", help="private key (PEM, ECDSA P-256): read, never shown")
    ap.add_argument("--out", default=".", help="folder the manifest and the image's copy go to")
    ap.add_argument("--also-fixed-name", action="store_true",
                    help="also copy the image to the channel's fixed name (the stable channel's is always written)")
    ap.add_argument("--any-image", action="store_true",
                    help="sign an image that does not hold this key's public half (Hatches on it take no further update)")
    ap.add_argument("--verify", metavar="MANIFEST")
    ap.add_argument("--public-key")
    ap.add_argument("--newer-than", metavar="VERSION",
                    help="with --verify: refuse a version that a Hatch on VERSION would not install by itself")
    ap.add_argument("--public-hex", metavar="PUBLIC_KEY", nargs="+",
                    help="public key file(s): the key in use, then a spare; prints the build's update_public_key")
    args = ap.parse_args(argv)
    try:
        if args.public_hex:
            points = [public_point(load_public(path)).hex() for path in args.public_hex]
            if len(points) > 2 or len(set(points)) != len(points):
                raise Refused("a build takes one key, or two different ones: the one in use and a spare")
            print(",".join(points))
            return 0
        if args.verify:
            if not args.public_key:
                ap.error("--verify needs --public-key")
            image = pathlib.Path(args.image).read_bytes() if args.image else None
            fields = verify(pathlib.Path(args.verify).read_bytes(), load_public(args.public_key), image)
            print(f"signed for the {fields['channel']} channel: {fields['version']}, {fields['path']}, "
                  f"{fields['size']} bytes" + (", image checked" if image is not None else ""))
            read_for = channel_of_file(args.verify)
            if read_for is not None and read_for != fields["channel"]:
                print(f"warning: {pathlib.PurePath(args.verify).name} is the {read_for} channel's file, and this "
                      f"manifest is signed for {fields['channel']}: Hatches reading it refuse it. Sign for "
                      f"{read_for} with --channel {read_for}; never copy one channel's manifest to the other",
                      file=sys.stderr)
            if args.newer_than and compare_versions(fields["version"], args.newer_than) <= 0:
                raise Refused(f"{fields['version']} is not newer than {args.newer_than}: a Hatch on "
                              f"{args.newer_than} does not install it by itself")
            return 0
        if not (args.image and args.version and args.channel and args.key):
            ap.error("signing needs --image, --version, --channel and --key")
        key = load_private(args.key)
        image = pathlib.Path(args.image).read_bytes()
        # (An image built with two keys holds both; the one that signs must be one of them.)
        if public_point(key.public_key()) not in image and not args.any_image:
            raise Refused("the image does not hold this key's public half: build it with -s update_public_key "
                          "(see --public-hex)")
        if not image_names_version(image, args.version):
            raise Refused(f"the image does not call itself {args.version}: --version is the build's release_version")
        if is_test_build(image) and is_release_key(key.public_key(), release_keys):
            raise Refused("this image is a test build (made to fall over, or never to prove itself): it is not "
                          "signed with the key Hatches in use trust. Sign it with a key made for the test")
        manifest_name, fixed_name = FILES[args.channel]
        name = image_name(args.version)
        data = sign(key, image, args.version, args.channel, name, args.summary, args.release_url)
        out = pathlib.Path(args.out)
        out.mkdir(parents=True, exist_ok=True)
        target = out / name
        # A version's file is never given other bytes: Hatches may be fetching it, and the other channel's manifest
        # may name it.
        if target.exists() and target.read_bytes() != image:
            raise Refused(f"{target} is there already and is another image: a version is published once")
        wrote = [target]
        # The stable image under its fixed name as well: what the install guide and flash-hatch.cmd download.
        if args.channel == "stable" or args.also_fixed_name:
            wrote.append(out / fixed_name)
        for copy in wrote:
            if pathlib.Path(args.image).resolve() != copy.resolve():
                shutil.copyfile(args.image, copy)
        # The image first, the manifest last and in one step: a manifest never names an image that is not there.
        part = out / (manifest_name + ".part")
        part.write_bytes(data)
        part.replace(out / manifest_name)
        print(f"wrote {out / manifest_name} and {', '.join(str(p) for p in wrote)}: {args.version} ({args.channel}), "
              f"{len(image)} bytes")
        for old in images_not_named(out):
            print(f"no manifest names {out / old} any more (not deleted)")
        return 0
    except Refused as why:
        print(f"refused: {why}", file=sys.stderr)
        return 1
    except OSError as why:
        print(f"refused: {why.strerror}: {why.filename}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
