"""Does a firmware image hold anything from secrets.yaml?

Every value of 6 characters or more is looked for in the image as it is, and base64 values (the API keys) also as
their 32 raw bytes. Prints only the NAMES of what is found, never a value.

Usage: scan_image.py <firmware.bin> [secrets.yaml]
Exit 1 when something is found, when the image is too big for a slot, or when there was nothing to look for
(an empty or unreadable secrets file must not read as "clean").
"""
import base64
import pathlib
import sys

import yaml

MIN_LENGTH = 6
# A Rest+ keeps the original's partition table: each firmware slot is 0x300000 bytes (3 MB), whatever the build believes.
SLOT = 0x300000
MARGIN = 0x10000


def secrets_in(text: str) -> dict:
    """Name -> value for every scalar in a secrets file, as YAML reads it (quotes, '#' and all)."""
    data = yaml.safe_load(text) or {}
    if not isinstance(data, dict):
        raise ValueError("the secrets file is not a mapping")
    return {str(k): str(v) for k, v in data.items() if isinstance(v, (str, int, float)) and not isinstance(v, bool)}


def scan(image: bytes, secrets: dict):
    """(names found, how many were looked for, names too short to look for)."""
    found, looked, short = [], 0, []
    for name, value in secrets.items():
        value = value.strip()
        if len(value) < MIN_LENGTH:
            short.append(name)
            continue
        looked += 1
        needles = [value.encode()]
        try:
            raw = base64.b64decode(value, validate=True)
            if len(raw) == 32:
                needles.append(raw)
        except Exception:
            pass
        if any(n in image for n in needles):
            found.append(name)
    return found, looked, short


def main(argv) -> int:
    if len(argv) < 2:
        print(__doc__)
        return 2
    image = pathlib.Path(argv[1]).read_bytes()
    path = pathlib.Path(argv[2]) if len(argv) > 2 else pathlib.Path(__file__).resolve().parents[1] / "esphome/secrets.yaml"
    found, looked, short = scan(image, secrets_in(path.read_text()))
    print(f"{looked} secrets looked for in {len(image)} bytes:", "NONE FOUND" if not found else "FOUND: " + ", ".join(found))
    if short:
        print(f"not looked for (shorter than {MIN_LENGTH} characters): " + ", ".join(short))
    if looked == 0:
        print("NOTHING TO LOOK FOR: this is not a pass")
    big = len(image) > SLOT - MARGIN
    print(f"size: {len(image)} of {SLOT} bytes a slot holds" + (": TOO BIG (or within 64 KB of it)" if big else ""))
    return 1 if found or big or looked == 0 else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
