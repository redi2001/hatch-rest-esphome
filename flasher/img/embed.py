#!/usr/bin/env python3
"""Put the pictures in this folder into dashboard.html as data: URIs (the page is one file and works offline).
Run after changing a picture; test_pictures.py checks the page matches these files."""
import base64
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
PAGE = HERE.parent / "dashboard.html"
PICTURES = {"rest-plus": "hatch-rest-plus.jpg", "rest": "hatch-rest.jpg"}   # drawing key -> file


def block():
    lines = [f"  '{key}': 'data:image/jpeg;base64,{base64.b64encode((HERE / name).read_bytes()).decode()}',"
             for key, name in PICTURES.items()]
    return "const PICTURES = {\n" + "\n".join(lines) + "\n};"


def main():
    page = PAGE.read_text(encoding="utf-8")
    new, count = re.subn(r"const PICTURES = \{.*?\n\};", lambda _: block(), page, flags=re.S)
    if count != 1:
        raise SystemExit("dashboard.html has no PICTURES block")
    PAGE.write_text(new, encoding="utf-8")


if __name__ == "__main__":
    main()
