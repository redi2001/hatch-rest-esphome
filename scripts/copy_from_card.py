#!/usr/bin/env python3
"""Copy sound files off a Hatch's SD card, over the network, through Home Assistant.

Some of the sounds a routine uses exist nowhere but on the card. The firmware's `library_read` action hands a file
over in pieces (read-only, and only the sound files `library_page` lists); this asks for piece after piece and
writes them to disk. A copy that was interrupted carries on where it stopped.

  HA_URL=http://homeassistant.local:8123 HA_TOKEN=... \\
  scripts/copy_from_card.py --prefix hatch_test1_2a5d3c --list /Downloaded
  scripts/copy_from_card.py --prefix hatch_test1_2a5d3c --out ./sounds /Downloaded/Some_Sound.mp3

While the Hatch is playing, the copy waits (each piece is a short read of the card on the Hatch's main loop);
`--even-while-playing` copies anyway.
"""
import argparse
import base64
import hashlib
import json
import os
import random
import sys
import time
import urllib.error
import urllib.request

# ESPHome cuts the JSON of an action's reply at 5120 bytes; 3600 bytes of sound are 4800 of base64.
PIECE_MAX = 3600
# Entries a listing asks for at a time, for the same reason (long file names).
PAGE = 12


class CopyError(Exception):
    pass


class Unreachable(CopyError):
    """Home Assistant or the Hatch did not answer: worth another try, unlike an answer that is wrong."""


class HomeAssistant:
    """The two things the copy needs from Home Assistant: an action with a reply, and an entity's state."""

    def __init__(self, url, token, prefix, timeout=30):
        self.url, self.token, self.prefix, self.timeout = url.rstrip("/"), token, prefix, timeout

    def _request(self, path, body=None):
        request = urllib.request.Request(
            self.url + path, data=None if body is None else json.dumps(body).encode(),
            headers={"Authorization": "Bearer " + self.token, "Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(request, timeout=self.timeout) as reply:
                return json.load(reply)
        except urllib.error.HTTPError as error:
            try:
                said = json.load(error).get("message", "")
            except Exception:  # noqa: BLE001 - whatever came back, it was not an answer
                said = ""
            raise Unreachable(f"Home Assistant answered {error.code}: {said or error.reason}") from None
        except (urllib.error.URLError, TimeoutError, ConnectionError) as error:
            raise Unreachable(f"no answer from Home Assistant ({error})") from None

    def action(self, name, **data):
        reply = self._request(f"/api/services/esphome/{self.prefix}_{name}?return_response", data)
        return reply.get("service_response") or {}

    def playing(self):
        return self._request(f"/api/states/media_player.{self.prefix}_speaker").get("state") == "playing"


def list_directory(hatch, directory):
    """Every entry of one directory on the card (the action hands them over a page at a time)."""
    entries, offset = [], 0
    while True:
        page = hatch.action("library_page", directory=directory, offset=offset, limit=PAGE)
        if page.get("error"):
            raise CopyError(f"{directory}: {page['error']}")
        entries += page.get("entries", [])
        if not page.get("has_more"):
            return entries
        if page.get("next_offset", 0) <= offset:
            raise CopyError(f"{directory}: the listing does not advance")
        offset = page["next_offset"]


def read_piece(hatch, path, offset, length):
    """One piece, checked: the Hatch echoes the offset, and the length matches the data."""
    reply = hatch.action("library_read", path=path, offset=offset, length=length)
    if reply.get("error"):
        raise CopyError(f"{path}: {reply['error']}")
    data = base64.b64decode(reply.get("data") or "", validate=True)
    if reply.get("offset") != offset or reply.get("length") != len(data) or len(data) > length:
        raise CopyError(f"{path}: the reply at {offset} does not match what was asked")
    return int(reply["size_bytes"]), data


RETRY_AFTER = (3, 10, 30, 60, 120)


def read_patiently(hatch, path, offset, length, sleep=time.sleep):
    """read_piece, tried again when nothing answered (a Wi-Fi hiccup, the Hatch restarting): a long copy survives."""
    for wait in RETRY_AFTER:
        try:
            return read_piece(hatch, path, offset, length)
        except Unreachable:
            sleep(wait)
    return read_piece(hatch, path, offset, length)


def copy_file(hatch, path, out_dir, piece=PIECE_MAX, wait_while_playing=True, checks=20, sleep=time.sleep,
              progress=lambda done, size: None):
    """Copies one file; returns (final path, size, md5). `<name>.part` holds an unfinished copy and is carried on."""
    if not 1 <= piece <= PIECE_MAX:
        raise CopyError(f"a piece is 1..{PIECE_MAX} bytes")
    os.makedirs(out_dir, exist_ok=True)
    final = os.path.join(out_dir, os.path.basename(path))
    part = final + ".part"
    if os.path.exists(final):
        raise CopyError(f"{final} is already there; it is not overwritten")
    done = os.path.getsize(part) if os.path.exists(part) else 0
    size = None
    with open(part, "ab") as out:
        while True:
            while wait_while_playing and hatch.playing():
                sleep(20)
            total, data = read_patiently(hatch, path, done, piece, sleep)
            if size is None:
                size = total
                if done > size:
                    raise CopyError(f"{part} is longer than the file on the card ({done} > {size}); remove it")
            elif total != size:
                raise CopyError(f"{path}: its size changed during the copy ({size} -> {total})")
            if not data:
                break
            if len(data) != min(piece, size - done):
                raise CopyError(f"{path}: a short piece at {done}")
            out.write(data)
            done += len(data)
            progress(done, size)
    if done != size:
        raise CopyError(f"{path}: copied {done} of {size} bytes")
    # Read some pieces a second time, anywhere in the file (the unfinished part from an earlier run included).
    with open(part, "rb") as copy:
        for _ in range(checks if size else 0):
            offset = random.randrange(size)
            _, data = read_patiently(hatch, path, offset, min(piece, 2048), sleep)
            copy.seek(offset)
            if copy.read(len(data)) != data:
                raise CopyError(f"{path}: a second read at {offset} differs from the copy; {part} is kept")
    digest = hashlib.md5()
    with open(part, "rb") as copy:
        for block in iter(lambda: copy.read(1 << 20), b""):
            digest.update(block)
    os.replace(part, final)
    return final, size, digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--prefix", required=True, help="the Hatch's entity prefix, e.g. hatch_test1_2a5d3c")
    parser.add_argument("--list", metavar="DIRECTORY", help="list a directory on the card and stop")
    parser.add_argument("--out", default=".", help="where the copies go")
    parser.add_argument("--piece", type=int, default=PIECE_MAX, help=f"bytes per request (1..{PIECE_MAX})")
    parser.add_argument("--even-while-playing", action="store_true", help="do not wait while the Hatch plays")
    parser.add_argument("paths", nargs="*", help="files on the card, e.g. /Downloaded/Some_Sound.mp3")
    args = parser.parse_args()
    url, token = os.environ.get("HA_URL"), os.environ.get("HA_TOKEN")
    if not url or not token:
        sys.exit("set HA_URL and HA_TOKEN (a long-lived access token)")
    hatch = HomeAssistant(url, token, args.prefix)
    try:
        if args.list:
            for entry in list_directory(hatch, args.list):
                print(f"{'dir ' if entry['is_directory'] else '    '}{entry['size_bytes']:>12}  {entry['name']}")
            return
        for path in args.paths:
            started, shown = time.time(), [0.0]

            def progress(done, size):
                if time.time() - shown[0] >= 5 or done == size:
                    shown[0] = time.time()
                    rate = done / max(time.time() - started, 0.001) / 1024
                    print(f"  {path}: {done * 100 // max(size, 1)} %  ({done} of {size} bytes, {rate:.0f} KB/s)", flush=True)

            final, size, md5 = copy_file(hatch, path, args.out, args.piece, not args.even_while_playing,
                                         progress=progress)
            print(f"{final}: {size} bytes, md5 {md5}")
    except CopyError as error:
        sys.exit(f"stopped: {error}")


if __name__ == "__main__":
    main()
