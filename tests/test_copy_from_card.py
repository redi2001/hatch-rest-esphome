"""The card-to-disk copy tool against a pretend Hatch: whole copies, carrying on, and every way it must stop."""
import base64
import hashlib
import importlib.util
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("copy_from_card", ROOT / "scripts/copy_from_card.py")
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

SOUND = bytes((i * 31 + i // 251) & 0xFF for i in range(70001))


class Hatch:
    """Answers library_read / library_page as the firmware does; `spoil` changes a reply on its way out."""

    def __init__(self, files, spoil=None, playing=()):
        self.files, self.spoil, self.reads, self.states = dict(files), spoil, [], list(playing)

    def playing(self):
        return self.states.pop(0) if self.states else False

    def action(self, name, **data):
        if name == "library_page":
            names = sorted(self.files)
            page = names[data["offset"]:data["offset"] + 2]
            return {"error": "", "next_offset": data["offset"] + len(page), "has_more": data["offset"] + 2 < len(names),
                    "entries": [{"name": n.rsplit("/", 1)[1], "uri": "hatch-library://" + n, "is_directory": False,
                                 "size_bytes": len(self.files[n])} for n in page]}
        assert name == "library_read"
        path, offset, length = data["path"], data["offset"], data["length"]
        self.reads.append((offset, length))
        if path not in self.files:
            return {"error": "File unavailable", "size_bytes": 0, "offset": offset, "length": 0, "data": ""}
        piece = self.files[path][offset:offset + length]
        reply = {"error": "", "size_bytes": len(self.files[path]), "offset": offset, "length": len(piece),
                 "data": base64.b64encode(piece).decode()}
        return self.spoil(self, reply) if self.spoil else reply


def test_a_whole_file_comes_across(tmp_path):
    hatch = Hatch({"/Downloaded/a.mp3": SOUND})
    seen = []
    final, size, md5 = tool.copy_file(hatch, "/Downloaded/a.mp3", tmp_path, piece=3500,
                                      progress=lambda done, total: seen.append((done, total)))
    assert Path(final).read_bytes() == SOUND and size == len(SOUND) and md5 == hashlib.md5(SOUND).hexdigest()
    assert not Path(final + ".part").exists()
    assert seen[-1] == (len(SOUND), len(SOUND)) and [d for d, _ in seen] == sorted(d for d, _ in seen)
    # twenty-one pieces (the last is one byte), one empty read that says "the end", then the second reads
    assert hatch.reads[:22] == [(i * 3500, 3500) for i in range(21)] + [(70001, 3500)]
    assert len(hatch.reads) == 22 + 20


@pytest.mark.parametrize("piece", [1000, 7, 3600])
def test_any_piece_size(tmp_path, piece):
    sound = SOUND[:3001]
    final, _, _ = tool.copy_file(Hatch({"/Downloaded/a.mp3": sound}), "/Downloaded/a.mp3", tmp_path, piece=piece)
    assert Path(final).read_bytes() == sound


def test_an_interrupted_copy_carries_on(tmp_path):
    (tmp_path / "a.mp3.part").write_bytes(SOUND[:30000])
    hatch = Hatch({"/Downloaded/a.mp3": SOUND})
    final, _, _ = tool.copy_file(hatch, "/Downloaded/a.mp3", tmp_path, piece=3500)
    assert Path(final).read_bytes() == SOUND and hatch.reads[0] == (30000, 3500)


def test_a_wrong_part_from_an_earlier_run_is_found(tmp_path):
    (tmp_path / "a.mp3.part").write_bytes(bytes(30000))   # not this file's start
    with pytest.raises(tool.CopyError, match="second read"):
        tool.copy_file(Hatch({"/Downloaded/a.mp3": SOUND}), "/Downloaded/a.mp3", tmp_path, piece=3500, checks=200)
    assert (tmp_path / "a.mp3.part").exists() and not (tmp_path / "a.mp3").exists()


def test_it_never_overwrites_a_finished_copy(tmp_path):
    (tmp_path / "a.mp3").write_bytes(b"kept")
    with pytest.raises(tool.CopyError, match="already there"):
        tool.copy_file(Hatch({"/Downloaded/a.mp3": SOUND}), "/Downloaded/a.mp3", tmp_path)
    assert (tmp_path / "a.mp3").read_bytes() == b"kept"


def test_a_part_longer_than_the_file_stops_it(tmp_path):
    (tmp_path / "a.mp3.part").write_bytes(bytes(80000))
    with pytest.raises(tool.CopyError, match="longer than the file"):
        tool.copy_file(Hatch({"/Downloaded/a.mp3": SOUND}), "/Downloaded/a.mp3", tmp_path)


def spoiled(change):
    def spoil(hatch, reply):
        return change(dict(reply), len(hatch.reads))
    return spoil


@pytest.mark.parametrize("change, message", [
    (lambda r, n: {**r, "error": "Read failed", "data": "", "length": 0} if n == 3 else r, "Read failed"),
    (lambda r, n: {**r, "offset": r["offset"] + 1} if n == 3 else r, "does not match"),
    (lambda r, n: {**r, "length": r["length"] - 1} if n == 3 else r, "does not match"),
    (lambda r, n: {**r, "size_bytes": r["size_bytes"] + 5} if n == 3 else r, "size changed"),
    (lambda r, n: {**r, "data": base64.b64encode(base64.b64decode(r["data"])[:-1]).decode(),
                   "length": r["length"] - 1} if n == 3 else r, "short piece"),
    (lambda r, n: {**r, "data": "", "length": 0} if n == 3 else r, "copied 7000 of 70001"),
    (lambda r, n: {**r, "data": "!!!notbase64"} if n == 3 else r, None),
])
def test_a_bad_reply_stops_the_copy_and_leaves_no_file(tmp_path, change, message):
    hatch = Hatch({"/Downloaded/a.mp3": SOUND}, spoil=spoiled(change))
    with pytest.raises(Exception) as caught:
        tool.copy_file(hatch, "/Downloaded/a.mp3", tmp_path, piece=3500)
    if message:
        assert isinstance(caught.value, tool.CopyError) and message in str(caught.value)
    assert not (tmp_path / "a.mp3").exists()


def test_a_missing_file(tmp_path):
    with pytest.raises(tool.CopyError, match="File unavailable"):
        tool.copy_file(Hatch({}), "/Downloaded/a.mp3", tmp_path)


def test_a_piece_that_changes_between_two_reads_is_found(tmp_path):
    # the second reads (after the copy) see a different byte: the card or the path is not to be trusted
    def change(reply, n):
        if n > 22 and reply["data"]:
            data = bytearray(base64.b64decode(reply["data"]))
            data[0] ^= 0xFF
            reply["data"] = base64.b64encode(bytes(data)).decode()
        return reply
    with pytest.raises(tool.CopyError, match="second read"):
        tool.copy_file(Hatch({"/Downloaded/a.mp3": SOUND}, spoil=spoiled(change)), "/Downloaded/a.mp3", tmp_path)
    assert not (tmp_path / "a.mp3").exists() and (tmp_path / "a.mp3.part").exists()


def test_it_waits_while_the_hatch_plays(tmp_path):
    hatch = Hatch({"/Downloaded/a.mp3": SOUND[:100]}, playing=[True, True, False])
    naps = []
    tool.copy_file(hatch, "/Downloaded/a.mp3", tmp_path, sleep=naps.append, checks=0)
    assert naps == [20, 20]
    hatch = Hatch({"/Downloaded/b.mp3": SOUND[:100]}, playing=[True] * 50)
    tool.copy_file(hatch, "/Downloaded/b.mp3", tmp_path, wait_while_playing=False, sleep=naps.append, checks=0)
    assert naps == [20, 20] and len(hatch.states) == 50


def test_piece_size_limits(tmp_path):
    for piece in (0, -1, 3601):
        with pytest.raises(tool.CopyError):
            tool.copy_file(Hatch({"/Downloaded/a.mp3": SOUND}), "/Downloaded/a.mp3", tmp_path, piece=piece)


def test_listing_goes_through_every_page():
    hatch = Hatch({f"/Downloaded/{c}.mp3": SOUND[:10] for c in "abcde"})
    assert [e["name"] for e in tool.list_directory(hatch, "/Downloaded")] == [f"{c}.mp3" for c in "abcde"]


def test_no_answer_is_tried_again_and_a_wrong_answer_is_not(tmp_path):
    class Flaky(Hatch):
        def __init__(self, files, fail):
            super().__init__(files); self.fail = list(fail)

        def action(self, name, **data):
            if name == "library_read" and self.fail and self.fail.pop(0):
                raise tool.Unreachable("no answer")
            return super().action(name, **data)

    naps = []
    hatch = Flaky({"/Downloaded/a.mp3": SOUND[:9000]}, [True, True, False, True])
    final, _, _ = tool.copy_file(hatch, "/Downloaded/a.mp3", tmp_path, piece=3500, sleep=naps.append, checks=0)
    assert Path(final).read_bytes() == SOUND[:9000] and naps == [3, 10, 3]
    # never answering: it gives up after the last wait, and the part stays for the next run
    hatch = Flaky({"/Downloaded/b.mp3": SOUND[:9000]}, [False] + [True] * 50)
    naps.clear()
    with pytest.raises(tool.Unreachable):
        tool.copy_file(hatch, "/Downloaded/b.mp3", tmp_path, piece=3500, sleep=naps.append, checks=0)
    assert naps == list(tool.RETRY_AFTER) and (tmp_path / "b.mp3.part").stat().st_size == 3500


def test_limits_match_what_a_reply_can_hold():
    """A piece as base64 plus the rest of the reply fits ESPHome's 5120-byte JSON; the firmware has the same limit."""
    assert tool.PIECE_MAX * 4 // 3 + 200 < 5120
    header = (ROOT / "esphome/components/sd_cache/local_library.h").read_text()
    assert f"READ_MAX = {tool.PIECE_MAX};" in header
