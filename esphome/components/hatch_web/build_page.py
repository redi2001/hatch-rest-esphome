#!/usr/bin/env python3
"""Builds the web page the Hatch serves: the files in page/ put together into one page, with the sound catalogue put
in, gzipped, as a C array.

  python3 build_page.py              writes page_gz.h
  python3 build_page.py --html FILE  also writes the page itself to FILE, to look at
  python3 build_page.py --check      exits 1 when page_gz.h is not what the sources give (a test runs this)

The firmware build does not run this: page_gz.h is kept in the repository, and tests/test_hatch_web.py fails when
it is older than the files in page/ or catalog.json.

The page is one file with one style sheet and one script, so that a Hatch in a house without internet shows it whole.
It is written in parts (page/): page.html is the frame, with a line for the style sheet and a line for the script;
the script's parts are joined in the order of SCRIPT below, as they are, into that one script. They share one scope:
a part may use what an earlier part defines when it is read, and anything at all once the page runs.
"""
import gzip
import hashlib
import json
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
PAGE = HERE / "page"
FRAME = "page.html"
STYLE = ["page.css"]
SCRIPT = [
    "helpers.js",        # the catalogue's data, icons, colours, how times and lengths are written
    "sounds.js",         # names for what is on the card
    "state.js",          # what the page knows, and its requests to the Hatch (get, act, poll)
    "wav.js",            # a WAV file from decoded sound: names, sizes, mixing, the bytes (nothing of the page in it)
    "stock.js",          # the favourites the original firmware kept on the card: reading its file (nothing of the page in it)
    "library.js",        # the card's sound list; a person's own recordings and sending one; the original's favourites offered
    "zones.js",          # timezones
    "draw_home.js",      # the Home and Schedule screens, and what several screens share
    "draw_play.js",      # the Play screen: light, sound list
    "draw_settings.js",  # the Settings screen: health, recent, firmware, travel, clock and child lock
    "draw_editor.js",    # the editor of a touch-ring item or a schedule, and its sound picker
    "render.js",         # which screen is shown (the set-up and password screens are here), and how it is put there
    "do_forms.js",       # the set-up form and the password form
    "do_click.js",       # every button
    "do_input.js",       # sliders, boxes and choices
    "start.js",          # listening, and the first look at the Hatch
]


def files() -> list:
    """Every file the page is made of, the catalogue aside."""
    return [PAGE / name for name in [FRAME] + STYLE + SCRIPT]


def source() -> str:
    """The page as it is written: the frame with the style sheet and the script's parts put in, the data not yet."""
    extra = sorted(p.name for p in PAGE.iterdir() if p.is_file() and p not in files())
    assert not extra, f"page/ holds files the page is not built from: {extra}"

    def joined(names):
        parts = [(PAGE / name).read_text(encoding="utf-8") for name in names]
        assert all(part.endswith("\n") for part in parts), "every part of the page ends with a line end"
        return "".join(parts)

    frame = (PAGE / FRAME).read_text(encoding="utf-8")
    for marker in ("/*STYLE*/\n", "/*SCRIPT*/\n"):
        assert frame.count(marker) == 1, f"page/{FRAME} must hold {marker.strip()} once, on a line of its own"
    # (The style sheet goes in first: the script may hold anything, the style sheet holds no marker.)
    return frame.replace("/*STYLE*/\n", joined(STYLE)).replace("/*SCRIPT*/\n", joined(SCRIPT))


def page() -> str:
    source_text = source()
    data = json.dumps(json.loads((HERE / "catalog.json").read_text(encoding="utf-8")), separators=(",", ":"), ensure_ascii=False)
    # A "</script" inside the data would end the script early.
    data = data.replace("</", "<\\/")
    marker = "/*DATA*/{}/*END*/"
    assert source_text.count(marker) == 1, "the page must hold the data marker once (page/helpers.js)"
    return source_text.replace(marker, data)


def etag(html: str) -> str:
    """What a browser's copy of the page is known by: it changes when the page does, and only then."""
    return hashlib.sha256(html.encode("utf-8")).hexdigest()[:16]


def header(html: str, packed: bytes) -> str:
    rows = [", ".join(str(b) for b in packed[i:i + 24]) for i in range(0, len(packed), 24)]
    return ("// Made by build_page.py from the files in page/ and catalog.json. Do not edit: change those and run it again.\n"
            "#pragma once\n#include <cstddef>\n#include <cstdint>\n\n"
            "// The page's tag (ETag): a browser that holds this page is told so and loads nothing.\n"
            f"#define HATCH_PAGE_ETAG \"{etag(html)}\"\n\nnamespace esphome::hatch_web {{\n"
            f"// {len(html.encode('utf-8'))} bytes of page, {len(packed)} gzipped.\n"
            f"inline constexpr size_t PAGE_GZ_SIZE = {len(packed)};\n"
            "inline constexpr uint8_t PAGE_GZ[] = {\n  " + ",\n  ".join(rows) + "\n};\n}  // namespace esphome::hatch_web\n")


def main() -> int:
    html = page()
    target = HERE / "page_gz.h"
    if "--check" in sys.argv:
        # zlib versions may compress identical input differently. Verify the C array
        # and the page that the firmware actually serves.
        try:
            text = target.read_text(encoding="utf-8")
            payload = re.search(r"PAGE_GZ\[\] = \{([\d,\s]+)\};", text)
            if payload:
                packed = bytes(int(byte) for byte in payload[1].split(","))
                if gzip.decompress(packed) == html.encode("utf-8") and text == header(html, packed):
                    return 0
        except (OSError, ValueError, EOFError):
            pass
        print("page_gz.h is out of date: run esphome/components/hatch_web/build_page.py")
        return 1
    packed = gzip.compress(html.encode("utf-8"), compresslevel=9, mtime=0)
    text = header(html, packed)
    target.write_text(text, encoding="utf-8")
    if "--html" in sys.argv:
        pathlib.Path(sys.argv[sys.argv.index("--html") + 1]).write_text(html, encoding="utf-8")
    print(f"page: {len(html.encode('utf-8'))} bytes, gzipped {len(packed)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
