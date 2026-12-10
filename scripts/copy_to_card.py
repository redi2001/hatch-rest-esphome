#!/usr/bin/env python3
"""Give a Hatch the routine sounds another Hatch has: each file is fetched by the Hatch itself from the house's sound
server onto its card (/Downloaded), with the firmware's library_fetch action, and then checked: the size the card
reports, and pieces read back from the card at random places against the server's copy.

    copy_to_card.py <entity prefix, e.g. nursery_hatch> [file ...]     (default: the eight routine files)

Environment: HA_URL (default http://192.168.1.10:8123), HA_TOKEN (a long-lived token), SOUND_SERVER (default
http://192.168.1.20:8099/f/). It waits while the Hatch is playing and never replaces a file that is there
with the right size. A file there with another size is reported and left alone.
"""
import base64, json, os, random, sys, time, urllib.error, urllib.request

HA = os.environ.get("HA_URL", "http://192.168.1.10:8123").rstrip("/")
TOKEN = os.environ["HA_TOKEN"]
SERVER = os.environ.get("SOUND_SERVER", "http://192.168.1.20:8099/f/")
ROUTINE_FILES = ["BeRIOTCreekTTR_20220701.mp3", "BeRIOTGameMusicTTR_20220607.mp3", "BeRIOTYukiTTR_20220608.mp3",
                 "RIOT_BeaconTTR_SMA_001_MFV1_20231018.mp3", "RIOT_BeaconTTR_SMA_001_MFV2_20231026.mp3",
                 "RIOT_BrownNoise_CGV3_20240115.wav", "RIOT_TFB_MerryandBright_CGV1_20221114.mp3", "noSound.wav"]
PIECE, CHECKS = 3600, 12


def ha(method, path, body=None, timeout=40):
    request = urllib.request.Request(HA + path, data=None if body is None else json.dumps(body).encode(), method=method,
                                     headers={"Authorization": "Bearer " + TOKEN, "Content-Type": "application/json"})
    return json.loads(urllib.request.urlopen(request, timeout=timeout).read() or b"null")


def act(prefix, action, **data):
    last = None
    for attempt in range(5):
        try:
            return ha("POST", f"/api/services/esphome/{prefix}_{action}?return_response", data)["service_response"]
        except (urllib.error.URLError, TimeoutError, KeyError) as error:
            last = error
            time.sleep(2 + 2 * attempt)
    raise RuntimeError(f"{action}: no answer from the Hatch ({last})")


def playing(prefix):
    try:
        return ha("GET", f"/api/states/media_player.{prefix}_speaker")["state"] == "playing"
    except Exception:
        return False


def on_card(prefix):
    files, offset = {}, 0
    while True:
        page = act(prefix, "library_page", directory="/Downloaded", offset=offset, limit=12)
        if page.get("error"):
            return files
        for entry in page.get("entries", []):
            if not entry["is_directory"]:
                files[entry["name"]] = entry["size_bytes"]
        if not page.get("has_more"):
            return files
        offset = page["next_offset"]


def server_size(name):
    with urllib.request.urlopen(urllib.request.Request(SERVER + name, method="HEAD"), timeout=20) as answer:
        return int(answer.headers["Content-Length"])


def server_piece(name, offset, length):
    request = urllib.request.Request(SERVER + name, headers={"Range": f"bytes={offset}-{offset + length - 1}"})
    return urllib.request.urlopen(request, timeout=30).read()


def check(prefix, name, size, rng):
    """Pieces at the start, the end and random places, read back from the card."""
    places = [0, max(0, size - PIECE)] + [rng.randrange(0, max(1, size - PIECE)) for _ in range(CHECKS - 2)]
    for offset in places:
        while playing(prefix):
            time.sleep(15)
        length = min(PIECE, size - offset)
        chunk = act(prefix, "library_read", path="/Downloaded/" + name, offset=offset, length=length)
        if chunk.get("error") or base64.b64decode(chunk["data"]) != server_piece(name, offset, length):
            return f"differs from the server's copy at byte {offset} ({chunk.get('error') or 'other bytes'})"
    return ""


def copy(prefix, name, rng):
    want = server_size(name)
    have = on_card(prefix).get(name)
    if have == want:
        problem = check(prefix, name, want, rng)
        print(f"  {name}: already on the card, {want} bytes" + (f" BUT {problem}" if problem else ", pieces match"))
        return not problem
    if have is not None:
        print(f"  {name}: on the card with {have} bytes, the server has {want}: left alone")
        return False
    while playing(prefix):
        print("  (the Hatch is playing: waiting)")
        time.sleep(30)
    started = time.time()
    answer = act(prefix, "library_fetch", url=SERVER + name, path="/Downloaded/" + name, replace=False)
    if not answer.get("started"):
        print(f"  {name}: not started: {answer.get('error')}")
        return False
    last = 0
    while True:
        time.sleep(3)
        status = act(prefix, "library_fetch_status")
        if status["state"] != "running":
            break
        if time.time() - last > 30:
            last = time.time()
            print(f"    {name}: {status['received'] / 1e6:.1f} of {status['total'] / 1e6:.1f} MB")
    took = time.time() - started
    if status["state"] != "done":
        print(f"  {name}: FAILED after {took:.0f} s: {status.get('error')}")
        return False
    size = on_card(prefix).get(name)
    problem = "" if size == want else f"the card lists {size} bytes, the server has {want}"
    problem = problem or check(prefix, name, want, rng)
    print(f"  {name}: {want} bytes in {took:.0f} s ({want / 1000 / max(took, 0.1):.0f} kB/s)" + (f" BUT {problem}" if problem else ", size and pieces match"))
    return not problem


def main():
    prefix, names = sys.argv[1], sys.argv[2:] or ROUTINE_FILES
    rng = random.Random()
    print(f"{prefix}: /Downloaded has {len(on_card(prefix))} files before")
    good = []
    for name in names:
        ok = copy(prefix, name, rng)
        # A download that breaks off leaves nothing behind on the card, so it is simply asked for again.
        for again in range(2):
            if ok or name in on_card(prefix):
                break
            print(f"  {name}: once more ({again + 2} of 3)")
            time.sleep(10)
            ok = copy(prefix, name, rng)
        good.append(ok)
    after = on_card(prefix)
    print(f"{prefix}: /Downloaded has {len(after)} files after; {sum(good)} of {len(names)} in order")
    return 0 if all(good) else 1


if __name__ == "__main__":
    sys.exit(main())
