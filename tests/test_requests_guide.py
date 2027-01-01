"""docs/requests.md, the guide for another card or an automation, tried as it is written.

The requests and the scripts are read out of the guide itself and run against the firmware's own request code in front
of a pretend Hatch (tests/host/hatch_web/sim_main.cpp, asked the way Home Assistant's two actions ask it), so the
guide cannot say something the firmware does not do:

- every ```json block with "op" is a request, sent in the guide's order; a ```json block with "ok" right after one is
  the answer the guide shows for it; the ```json block with "ring" is the lists as they read after the touch ring's
  and the schedules' requests;
- every ```yaml block is a script (`script:`) or a call. The calls are run in the guide's order by a small stand-in
  for Home Assistant's script runner (templates by Jinja, the handful of script steps the guide uses, one set of
  variables a run as since Home Assistant 2025.4). The stand-in is not Home Assistant: it proves what is sent to the
  Hatch and what the scripts make of the answers, not Home Assistant's own YAML rules.

A request or a call added to the guide needs its line in WALK or CALLS here, with what it is said to do.
"""
import ast
import copy
import datetime
import json
import re
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
GUIDE = ROOT / "docs/requests.md"
NAME = "hatch_a1b2c3"
OCEAN = "hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav"
BROWN = "hatch-library:///Downloaded/RIOT_BrownNoise_CGV3_20240115.wav"
NOW = datetime.datetime(2026, 12, 11, 19, 5)   # a Friday evening

sys.path.insert(0, str(ROOT / "tests"))
sys.path.insert(0, str(ROOT / "tests/tools"))


def fenced(kind):
    return re.findall(rf"^```{kind}\n(.*?)^```$", GUIDE.read_text(), re.S | re.M)


def guide_json():
    return [json.loads(block) for block in fenced("json")]


def guide_requests():
    """The guide's requests in order, each with the answer shown right after it (None where none is shown)."""
    blocks = guide_json()
    out = []
    for at, block in enumerate(blocks):
        if "op" in block:
            after = blocks[at + 1] if at + 1 < len(blocks) else {}
            out.append((block, after if "ok" in after else None))
    return out


def guide_yaml():
    """The guide's scripts by name, and its calls in order (a call is one action or a list of them)."""
    yaml = pytest.importorskip("yaml")
    scripts, calls = {}, []
    for block in fenced("yaml"):
        node = yaml.safe_load(block)
        if isinstance(node, dict) and "script" in node:
            assert not set(node["script"]) & set(scripts), "a script is in the guide twice"
            scripts.update(node["script"])
        else:
            calls.append(node if isinstance(node, list) else [node])
    return scripts, calls


# ---------- the pretend Hatch, asked as Home Assistant's two actions ask a real one

@pytest.fixture(scope="module")
def sim_exe(tmp_path_factory):
    if not sorted(ROOT.glob("esphome/.esphome/build/*/managed_components/bblanchon__arduinojson/src/ArduinoJson.h")):
        pytest.skip("build the firmware once: the JSON library comes with a build")
    import hatch_web_sim
    return hatch_web_sim.build_sim(tmp_path_factory.mktemp("requests-guide"))


class Hatch:
    def __init__(self, exe):
        self.sim = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def _line(self, ask):
        self.sim.stdin.write(json.dumps(ask) + "\n")
        self.sim.stdin.flush()
        return json.loads(self.sim.stdout.readline())

    def request_text(self, body):
        """The action hatch_request: `status` and `body`."""
        return self._line({"action": "hatch_request", "body": body})

    def request(self, ask):
        reply = self.request_text(json.dumps(ask))
        return reply["status"], json.loads(reply["body"])

    def items(self, offset):
        """The action hatch_items: one piece."""
        return self._line({"action": "hatch_items", "offset": offset})

    def lists(self):
        text, offset = "", 0
        while offset != -1:
            piece = self.items(offset)
            text, offset = text + piece["data"], piece["next"]
        return json.loads(text)

    def state(self):
        """What is on now, as the page reads it (Home Assistant has its entities for this)."""
        return json.loads(self._line({"post": False, "path": "/api/state", "query": "", "body": ""})["body"])

    def close(self):
        self.sim.kill()
        self.sim.wait()


@pytest.fixture
def hatch(sim_exe):
    h = Hatch(sim_exe)
    yield h
    h.close()


# ---------- the requests

def ring(h):
    return [item.get("name") for item in h.lists()["ring"]]


def sched(h, i):
    return next(s for s in h.lists()["scheds"] if s["i"] == i)


TIMING = {"tap": 0, "fade_seconds": 1}
# Each request of the guide in its order: its name, the status it is answered with, and what it has done.
WALK = [
    ("ring_save", 200, lambda h: ring(h) == ["Bedtime"] and h.lists()["ring"][0]["uri"] == OCEAN and h.state()["sound"]["state"] == "idle"),
    ("ring_save", 200, lambda h: ring(h) == ["Bedtime", "Reading"] and h.lists()["ring"][1]["uri"] == "" and "plan" not in h.lists()["ring"][1]),
    ("ring_save", 200, lambda h: ring(h) == ["Bedtime", "Reading", "Brown noise"] and h.lists()["ring"][2]["plan"]["timing"] == {"end": 1, "seconds": 1800, **TIMING}),
    ("ring_save", 200, lambda h: ring(h) == ["Bedtime", "Reading", "Brown noise"] and h.lists()["ring"][1]["b"] == 40),
    ("ring_move", 200, lambda h: ring(h) == ["Brown noise", "Bedtime", "Reading"]),
    ("ring_delete", 200, lambda h: ring(h) == ["Brown noise", "Bedtime"]),
    ("ring_delete", 409, lambda h: ring(h) == ["Brown noise", "Bedtime"]),
    ("sched_save", 200, lambda h: {k: sched(h, 0)[k] for k in ("h", "m", "days", "minutes", "enabled", "fade_in", "sound_in", "sunrise", "once", "skip")} ==
        {"h": 6, "m": 30, "days": 62, "minutes": 30, "enabled": True, "fade_in": 10, "sound_in": 5, "sunrise": True, "once": False, "skip": 0}
        and sched(h, 0)["plan"]["wake_alarm"] and sched(h, 0)["plan"]["snooze_minutes"] == 9 and sched(h, 0)["plan"]["timing"]["tap"] == 2),
    ("sched_save", 200, lambda h: sched(h, 1)["name"] == "Bedtime" and sched(h, 1)["plan"]["child_lock"] and sched(h, 1)["plan"]["timing"]["seconds"] == 1200
        and [(s["on"], s["vol"], s["timing"]["end"]) for s in sched(h, 1)["plan"]["extra"]] == [(False, 20, 0)]),
    ("sched_on", 200, lambda h: sched(h, 1)["enabled"] is False and sched(h, 0)["enabled"] is True),
    ("sched_skip", 200, lambda h: sched(h, 0)["skip"] == 1),
    ("sched_delete", 200, lambda h: [s["i"] for s in h.lists()["scheds"]] == [0]),
    ("light", 200, lambda h: {k: h.state()["light"][k] for k in ("on", "rgbw", "b", "effect")} == {"on": True, "rgbw": [255, 120, 0, 0], "b": 40, "effect": "none"}),
    ("light", 200, lambda h: h.state()["light"]["on"] and h.state()["light"]["effect"] == "aurora"),
    ("light", 200, lambda h: not h.state()["light"]["on"]),
    ("light_depth", 200, lambda h: h.state()["light"]["depth"] == 60),
    ("sound", 200, lambda h: {k: h.state()["sound"][k] for k in ("state", "uri", "vol", "loop")} == {"state": "playing", "uri": OCEAN, "vol": 30, "loop": True}),
    ("vol", 200, lambda h: h.state()["sound"]["vol"] == 35),
    ("mute", 200, lambda h: h.state()["sound"]["muted"]),
    ("loop", 200, lambda h: not h.state()["sound"]["loop"]),
    ("pause", 200, lambda h: h.state()["sound"]["state"] == "paused"),
    ("resume", 200, lambda h: h.state()["sound"]["state"] == "playing"),
    ("stop", 200, lambda h: h.state()["sound"]["state"] == "idle"),
    ("sound", 200, lambda h: h.state()["sound"]["state"] == "playing" and not h.state()["sound"]["loop"] and h.state()["sound"]["vol"] == 35),
    ("seek", 200, lambda h: h.state()["sound"]["pos"] == 120),
    ("loudest", 200, lambda h: h.state()["loudest"] == 80),
    ("timer", 200, lambda h: h.state()["off_in"] == 1800),
    ("timer", 200, lambda h: h.state()["off_in"] == 0),
    ("play", 200, lambda h: h.state()["fav"] == 0 and h.state()["step"] == 0 and h.state()["sound"]["uri"] == BROWN),
    ("next_step", 200, lambda h: h.state()["step"] == 1),
    ("play_sched", 200, lambda h: h.state()["fav"] == sched(h, 0)["slot"] and h.state()["light"]["rgbw"] == [0, 255, 0, 0] and h.state()["snooze_minutes"] == 9),
    ("snooze", 200, lambda h: h.state()["snoozed_minutes"] == 9 and not h.state()["light"]["on"] and h.state()["sound"]["state"] == "idle"),
    ("off", 200, lambda h: h.state()["snoozed_minutes"] == 0 and h.state()["step"] == -1),
    ("alarms", 200, lambda h: h.state()["local_controls"]["alarms_enabled"] is False),
]


def walk(h, lists_after=None):
    """Sends the guide's requests in order and checks each. `lists_after`: called with the lists as they are once
    the touch ring's and the schedules' requests are done."""
    asked = guide_requests()
    assert [ask["op"] for ask, _ in asked] == [name for name, _, _ in WALK], "the guide's requests are not the ones tried here"
    for number, ((ask, shown), (name, status, done)) in enumerate(zip(asked, WALK), 1):
        reply = h.request_text(json.dumps(ask))
        answer = json.loads(reply["body"])
        where = f"request {number} of the guide ({name}): {reply}"
        assert reply["status"] == status and answer["ok"] is (status == 200), where
        if shown is not None:
            assert answer == shown, where
        assert done(h), where
        if name == "sched_delete" and lists_after is not None:
            lists_after(h.lists())


def test_every_request_of_the_guide_is_taken_and_does_what_the_guide_says(hatch):
    """Each JSON request in the guide, in its order, on a Hatch that starts with nothing kept: the status, the answer
    where the guide shows one, and what is on the Hatch afterwards. A save lights and plays nothing; the request made
    for lists that have changed since is answered 409 with the revision they have now."""
    seen = []
    walk(hatch, seen.append)
    shown = [block for block in guide_json() if "ring" in block]
    assert len(shown) == 1 and seen == shown, "the lists the guide shows are not what the Hatch hands over:\n" + json.dumps(seen[0], indent=2)


def test_the_guide_names_every_field_of_the_lists(hatch):
    """Every field the Hatch hands over in its lists is named in the guide (as `field` in a table or in the text), so
    a field added to the firmware is one the guide has to say something about."""
    walk(hatch)
    hatch.request({"op": "sched_save", "name": "Two", "h": 1, "m": 2, "days": 1, "minutes": 5, "step": {"on": True, "rgbw": [1, 2, 3, 4], "b": 5, "vol": 6},
                   "plan": {"child_lock": False, "timing": {"end": 1, "seconds": 60}, "extra": [{"on": True, "rgbw": [1, 2, 3, 4], "b": 5, "vol": 6, "timing": {"end": 0, "seconds": 0}}]}})
    fields = set()

    def gather(node):
        if isinstance(node, dict):
            fields.update(node)
            for value in node.values():
                gather(value)
        elif isinstance(node, list):
            for value in node:
                gather(value)
    gather(hatch.lists())
    gather(hatch.items(0))
    text = GUIDE.read_text()
    prose = re.sub(r"^```.*?^```$", "", text, flags=re.S | re.M)   # named in words, not only inside an example
    assert sorted(f for f in fields if f"`{f}`" not in prose) == []


def test_the_guide_gives_the_limits_the_firmware_has(hatch):
    """The ranges the guide gives are the ones the request code holds to: one inside is taken, one outside is not."""
    step = {"on": True, "rgbw": [255, 0, 0, 0], "b": 10, "vol": 0}
    sched_ask = {"op": "sched_save", "name": "x", "h": 1, "m": 1, "days": 1, "minutes": 0, "step": step}
    tries = [
        ({"op": "light", "b": 100}, 200), ({"op": "light", "b": 0}, 400), ({"op": "light", "b": 101}, 400),
        ({"op": "light", "rgbw": [0, 0, 0, 255]}, 200), ({"op": "light", "rgbw": [0, 0, 0, 0]}, 400), ({"op": "light", "rgbw": [256, 0, 0, 0]}, 400),
        ({"op": "light", "effect": "twinkle"}, 200), ({"op": "light", "effect": "sparkle"}, 400),
        ({"op": "vol", "v": 100}, 200), ({"op": "vol", "v": 101}, 400), ({"op": "sound", "uri": OCEAN, "vol": 101}, 400),
        ({"op": "sound", "uri": "ftp://example.com/a.mp3"}, 400), ({"op": "sound", "uri": "https://example.com/" + "a" * 235}, 200),
        ({"op": "sound", "uri": "https://example.com/" + "a" * 236}, 400),
        ({"op": "light_depth", "v": 100}, 200), ({"op": "light_depth", "v": 101}, 400),
        ({"op": "loudest", "v": 10}, 200), ({"op": "loudest", "v": 9}, 400),
        ({"op": "timer", "minutes": 1440}, 200), ({"op": "timer", "minutes": 1441}, 400),
        ({"op": "off"}, 200), ({"op": "next_step"}, 409), ({"op": "snooze"}, 409),
        ({"op": "nothing"}, 400), ({"op": "play", "i": 0}, 404), ({"op": "play_sched", "i": 0}, 404),
        ({"op": "ring_save", "name": "x" * 32, "step": step}, 200), ({"op": "ring_save", "name": "x" * 33, "step": step}, 400),
        ({"op": "ring_save", "name": "x", "step": {"on": True, "rgbw": [255, 0, 0, 0], "b": 10}}, 400),          # no volume
        ({"op": "ring_save", "name": "x", "step": {"vol": 10}}, 400),                                            # neither light nor sound
        ({"op": "ring_save", "name": "x", "step": step, "plan": {"child_lock": False, "wake_alarm": True, "wait_if_playing": False, "snooze_minutes": 0,
                                                                 "timing": {"end": 0, "seconds": 0}, "extra": []}}, 400),   # an alarm on the ring
        ({"op": "ring_save", "name": "x", "step": step, "plan": {"child_lock": False, "timing": {"end": 1, "seconds": 86400}, "extra": []}}, 200),
        ({"op": "ring_save", "name": "x", "step": step, "plan": {"child_lock": False, "timing": {"end": 1, "seconds": 86401}, "extra": []}}, 400),
        ({"op": "ring_save", "name": "x", "step": step, "plan": {"child_lock": False, "timing": {"end": 2, "seconds": 0}, "extra": []}}, 400),   # no sound to end with
        ({"op": "ring_save", "name": "x", "step": step, "plan": {"timing": {"end": 1, "seconds": 60}, "extra": []}}, 400),                    # child_lock is not optional
        ({"op": "ring_save", "name": "x", "step": step, "plan": {"child_lock": False, "timing": {"end": 1, "seconds": 60}}}, 400),            # nor is extra
        ({"op": "ring_save", "name": "x", "i": 9, "step": step}, 404), ({"op": "ring_move", "i": 0, "to": 9}, 404), ({"op": "ring_delete", "i": 9}, 404),
        (sched_ask, 200), ({**sched_ask, "minutes": 1440, "fade_in": 60, "fade_out": 60, "sound_in": 60}, 200),
        ({**sched_ask, "h": 24}, 400), ({**sched_ask, "m": 60}, 400), ({**sched_ask, "days": 0}, 400), ({**sched_ask, "days": 128}, 400),
        ({**sched_ask, "minutes": 1441}, 400), ({**sched_ask, "fade_in": 61}, 400), ({**sched_ask, "once": 1}, 400),
        ({k: v for k, v in sched_ask.items() if k != "minutes"}, 400),
        ({**sched_ask, "plan": {"child_lock": False, "wake_alarm": True, "timing": {"end": 0, "seconds": 0}, "extra": []}}, 400),   # the three alarm fields go together
        ({**sched_ask, "plan": {"child_lock": False, "wake_alarm": False, "wait_if_playing": False, "snooze_minutes": 5, "timing": {"end": 0, "seconds": 0}, "extra": []}}, 400),
        ({**sched_ask, "i": 7}, 404), ({"op": "sched_on", "i": 7}, 404), ({"op": "sched_delete", "i": 7}, 404), ({"op": "sched_skip", "i": 0, "times": 61}, 404),
        ({"op": "sched_skip", "i": 0, "times": 60}, 200), ({"op": "sched_skip", "i": 0, "times": 0}, 200),
    ]
    for ask, status in tries:
        got, answer = hatch.request(ask)
        assert got == status and answer["ok"] is (status == 200) and (status == 200 or answer["error"]), f"{ask} -> {got} {answer}"
    assert hatch.request_text("not json")["status"] == 400
    assert hatch.request_text(json.dumps({"op": "vol", "v": 1, "pad": "x" * 4096}))["status"] == 400    # over 4096 bytes


def test_ten_places_are_shared_and_a_full_hatch_says_so(hatch):
    """The ring and the schedules share ten places, eight schedules at most: `room` and `sched_room` count down, and
    one more is answered 409."""
    step = {"on": True, "rgbw": [255, 0, 0, 0], "b": 10, "vol": 0}
    for n in range(8):
        assert hatch.request({"op": "sched_save", "name": f"s{n}", "h": n, "m": 0, "days": 127, "minutes": 0, "step": step})[0] == 200
    assert (hatch.lists()["room"], hatch.lists()["sched_room"]) == (2, False)
    assert hatch.request({"op": "sched_save", "name": "one more", "h": 9, "m": 0, "days": 127, "minutes": 0, "step": step})[0] == 409
    for n in range(2):
        assert hatch.request({"op": "ring_save", "name": f"r{n}", "step": step})[0] == 200
    assert hatch.lists()["room"] == 0
    status, answer = hatch.request({"op": "ring_save", "name": "one more", "step": step})
    assert status == 409 and answer["error"] == "There is no room for another one"


def test_a_save_of_a_schedule_stores_every_option_and_keeps_the_skip_only_with_its_time(hatch):
    """As the guide says of sched_save with `i`: the options left out are stored as off; the skip stays while the
    days and the time do, and goes with another time."""
    walk(hatch)
    was = sched(hatch, 0)
    assert (was["fade_in"], was["sound_in"], was["sunrise"], was["skip"]) == (10, 5, True, 1)
    same_time = {"op": "sched_save", "i": 0, "name": was["name"], "h": was["h"], "m": was["m"], "days": was["days"], "minutes": was["minutes"], "step": was}
    assert hatch.request(same_time)[0] == 200    # (the step as it was read: what a request does not know it ignores)
    now = sched(hatch, 0)
    assert (now["fade_in"], now["sound_in"], now["sunrise"], now["skip"]) == (0, 0, False, 1) and "plan" not in now
    assert {k: now[k] for k in ("on", "rgbw", "b", "effect", "uri", "vol", "clock", "loop")} == {k: was[k] for k in ("on", "rgbw", "b", "effect", "uri", "vol", "clock", "loop")}
    assert hatch.request({**same_time, "m": was["m"] + 1})[0] == 200
    assert sched(hatch, 0)["skip"] == 0


def test_the_revision_alone_is_told_at_offset_minus_one(hatch):
    """hatch_items with offset -1: `rev` and nothing read; it is the `rev` of a whole read and of the last change."""
    walk(hatch)
    alone = hatch.items(-1)
    assert (alone["data"], alone["next"], alone["status"]) == ("", -1, 200) and alone["rev"] == hatch.lists()["rev"] == hatch.items(0)["rev"]
    status, answer = hatch.request({"op": "sched_on", "i": 0, "on": False, "rev": alone["rev"]})
    assert status == 200 and answer["rev"] == hatch.items(-1)["rev"] != alone["rev"]


# ---------- the scripts and calls, run by a stand-in for Home Assistant's script runner

class Stop:
    def __init__(self, response):
        self.response = response


class HomeAssistant:
    """The steps the guide's scripts are made of: `variables`, `action` with `data` and `response_variable`, `repeat`
    with `sequence` and `until`, `stop` with `response_variable`. A step of another kind fails the test, so the
    guide cannot use one that is not tried. Templates are rendered by Jinja and read back as Home Assistant reads a
    template's result (a number, a list, a dictionary where the text is one; a text argument of an action keeps the
    text). A run has one set of variables."""

    def __init__(self, hatch, scripts, states=None):
        jinja2 = pytest.importorskip("jinja2")
        self.hatch, self.scripts = hatch, scripts
        self.env = jinja2.Environment()
        self.env.filters.update(to_json=lambda v: json.dumps(v, separators=(",", ":")), from_json=json.loads, bitwise_and=lambda a, b: a & b)
        self.env.globals.update(now=lambda: NOW, timedelta=datetime.timedelta, states=lambda entity: (states or {})[entity])
        self.sent = []       # what went to the Hatch: ("request", the body as an object) or ("items", offset)
        self.before = None   # called before each of them: a test's way to have something happen in between

    @staticmethod
    def templated(node):
        return isinstance(node, str) and ("{{" in node or "{%" in node)

    def text(self, template, variables):
        return self.env.from_string(template).render(**variables).strip()

    def value(self, node, variables):
        if isinstance(node, dict):
            return {key: self.value(value, variables) for key, value in node.items()}
        if isinstance(node, list):
            return [self.value(value, variables) for value in node]
        if not self.templated(node):
            return node
        rendered = self.text(node, variables)
        try:
            parsed = ast.literal_eval(rendered)
        except (ValueError, SyntaxError, TypeError, MemoryError):
            return rendered
        return rendered if isinstance(parsed, str) else parsed

    def call(self, action, data, variables, wants_reply):
        if action.startswith("script."):
            script = self.scripts[action[len("script."):]]
            fields = self.value(data, variables)
            assert set(fields) <= set(script.get("fields", {})), f"{action} has no such field: {fields}"
            stop = self.run(script["sequence"], dict(fields))
            assert stop is not None and isinstance(stop.response, dict), f"{action} ends without an answer"
            return copy.deepcopy(stop.response)
        assert action in (f"esphome.{NAME}_hatch_request", f"esphome.{NAME}_hatch_items"), f"not one of the Hatch's two actions: {action}"
        assert wants_reply, f"{action} is refused when no reply is asked for"
        if self.before is not None:
            self.before(action)
        if action.endswith("_hatch_request"):
            assert set(data) == {"body"}
            body = self.text(data["body"], variables) if self.templated(data["body"]) else data["body"]
            assert isinstance(body, str), "the body is JSON text"
            self.sent.append(("request", json.loads(body)))
            return self.hatch.request_text(body)
        assert set(data) == {"offset"}
        offset = int(self.value(data["offset"], variables))
        self.sent.append(("items", offset))
        return self.hatch.items(offset)

    def run(self, sequence, variables):
        for step in sequence:
            if set(step) == {"variables"}:
                for key, node in step["variables"].items():
                    variables[key] = self.value(node, variables)
            elif "action" in step and set(step) <= {"action", "data", "response_variable"}:
                reply = self.call(step["action"], step.get("data", {}), variables, "response_variable" in step)
                if "response_variable" in step:
                    variables[step["response_variable"]] = reply
            elif set(step) == {"repeat"} and set(step["repeat"]) == {"sequence", "until"}:
                for index in range(1, 51):
                    variables["repeat"] = {"index": index}
                    stop = self.run(step["repeat"]["sequence"], variables)
                    if stop is not None:
                        return stop
                    if self.value(step["repeat"]["until"], variables) is True:
                        break
                else:
                    raise AssertionError("a loop of the guide does not end")
            elif "stop" in step and set(step) <= {"stop", "response_variable"}:
                return Stop(variables[step["response_variable"]] if "response_variable" in step else None)
            else:
                raise AssertionError(f"a script step the stand-in does not know: {sorted(step)}")
        return None


def requests_sent(ha):
    return [what for kind, what in ha.sent if kind == "request"]


def check_lists(h, ha, reply):
    assert reply == h.lists() and ha.sent == [("items", 0)]


def check_upcoming(h, ha, reply):
    # Monday to Friday at 6:30 with one start left out, asked on a Friday evening: Monday's is skipped.
    assert reply == {"starts": [{"at": "2026-12-15T06:30:00", "i": 0, "name": "Wake up", "minutes": 30}]}


def check_time(h, ha, reply):
    assert reply["status"] == 200 and json.loads(reply["body"])["ok"] is True
    s = sched(h, 0)
    assert {k: s[k] for k in ("h", "m", "days", "minutes", "enabled", "fade_in", "fade_out", "sound_in", "once", "sunrise", "name", "uri", "vol", "b", "rgbw")} == \
        {"h": 7, "m": 15, "days": 62, "minutes": 30, "enabled": True, "fade_in": 10, "fade_out": 0, "sound_in": 5, "once": False, "sunrise": True,
         "name": "Wake up", "uri": OCEAN, "vol": 20, "b": 5, "rgbw": [0, 255, 0, 0]}
    assert s["plan"]["wake_alarm"] and s["plan"]["snooze_minutes"] == 9 and s["skip"] == 0   # another time: the skip is gone
    assert requests_sent(ha)[-1]["rev"] == 12


def check_quieter(h, ha, reply):
    assert reply["status"] == 200
    s = sched(h, 0)
    assert (s["h"], s["m"], s["days"], s["vol"], s["b"], s["uri"], s["rgbw"], s["fade_in"]) == (7, 15, 127, 15, 20, OCEAN, [0, 255, 0, 0], 10)
    assert s["plan"]["wake_alarm"] and s["plan"]["snooze_minutes"] == 9


def check_switched_off(h, ha, reply):
    assert reply["status"] == 200 and sched(h, 0)["enabled"] is False and sched(h, 0)["h"] == 7
    assert [kind for kind, _ in ha.sent[-2:]] == ["items", "request"] and ha.sent[-2][1] == -1


def check_plays(h, ha, reply):
    assert reply["status"] == 200
    s, bedtime = sched(h, 0), h.lists()["ring"][1]
    assert bedtime["name"] == "Bedtime" and {k: s[k] for k in ("name", "on", "rgbw", "b", "effect", "uri", "vol", "clock", "loop")} == \
        {k: bedtime[k] for k in ("name", "on", "rgbw", "b", "effect", "uri", "vol", "clock", "loop")}
    assert (s["h"], s["m"], s["days"], s["minutes"], s["enabled"], s["fade_in"], s["sound_in"], s["sunrise"]) == (7, 15, 127, 30, False, 10, 5, True)
    assert "plan" not in s    # the ring item has none: the schedule is not a wake-up alarm any more
    assert ring(h) == ["Brown noise", "Bedtime"]


def check_now(h, ha, reply):
    state = h.state()
    assert (state["light"]["on"], state["light"]["rgbw"], state["light"]["b"]) == (True, [0, 0, 255, 0], 25)
    assert (state["sound"]["state"], state["sound"]["uri"], state["sound"]["vol"]) == ("playing", OCEAN, 45)


def check_value(h, ha, reply):
    assert reply["status"] == 200 and h.state()["sound"]["vol"] == 55 and requests_sent(ha)[-1] == {"op": "vol", "v": 55}


def check_nap(h, ha, reply):
    assert reply["status"] == 200
    nap = next(s for s in h.lists()["scheds"] if s["name"] == "Nap")
    assert (nap["h"], nap["m"], nap["days"], nap["minutes"], nap["enabled"], nap["uri"], nap["b"]) == (13, 0, 127, 90, True, OCEAN, 10)
    assert h.state()["sound"]["vol"] == 55    # nothing is played by a save


def check_favorite(h, ha, reply):
    assert reply["status"] == 200 and ring(h) == ["Brown noise", "Bedtime", "Night light"]
    last = h.lists()["ring"][2]
    assert (last["on"], last["rgbw"], last["b"], last["uri"]) == (True, [255, 0, 0, 0], 5, "")
    assert h.request({"op": "play", "i": 2})[0] == 200 and h.state()["light"]["rgbw"] == [255, 0, 0, 0]


def check_vacation_actions(hatch, ha, direct, request):
    """Check the native action's signature and run its equivalent JSON through the firmware."""
    action = f"esphome.{NAME}_set_wake_alarms"
    assert direct == [{"action": action, "data": {"enabled": False}}]
    config = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    assert re.search(r"- action: set_wake_alarms\s+variables:\s+enabled: bool\b", config)
    before = hatch.lists()
    assert hatch.request({"op": "alarms", "on": True})[0] == 200
    assert hatch.state()["local_controls"]["alarms_enabled"] is True
    variables = {}
    assert ha.run(request, variables) is None
    assert variables["hatch_reply"]["status"] == 200
    assert requests_sent(ha) == [{"op": "alarms", "on": direct[0]["data"]["enabled"]}]
    assert hatch.state()["local_controls"]["alarms_enabled"] is False
    assert hatch.lists() == before


# Each call after the vacation examples, in guide order.
CALLS = [
    ("script.hatch_lists", check_lists),
    ("script.hatch_upcoming", check_upcoming),
    ("script.hatch_schedule_change", check_time),
    ("script.hatch_schedule_change", check_quieter),
    ("script.hatch_schedule_switch", check_switched_off),
    ("script.hatch_schedule_plays", check_plays),
    (f"esphome.{NAME}_hatch_request x3", check_now),
    (f"esphome.{NAME}_hatch_request", check_value),
    (f"esphome.{NAME}_hatch_request", check_nap),
    (f"esphome.{NAME}_hatch_request", check_favorite),
]


def test_every_script_and_call_of_the_guide_does_what_the_guide_says(hatch):
    """The guide's examples, one after the other, on the Hatch as the guide's requests left it: reading the lists,
    the coming starts, a schedule's time, then its days, volume and brightness, switching it off, having it play an
    item of the ring, a color and a sound and a volume now, a new schedule and a new favorite."""
    walk(hatch)
    scripts, calls = guide_yaml()
    direct, request, *calls = calls
    assert [call[0]["action"] + (f" x{len(call)}" if len(call) > 1 else "") for call in calls] == [name for name, _ in CALLS], \
        "the guide's calls are not the ones tried here"
    assert {call[0]["action"][len("script."):] for call in calls if call[0]["action"].startswith("script.")} == set(scripts), "a script of the guide is never called in it"
    ha = HomeAssistant(hatch, scripts, states={"input_number.nursery_volume": "55.0"})
    check_vacation_actions(hatch, ha, direct, request)
    for call, (name, done) in zip(calls, CALLS):
        ha.sent.clear()
        variables = {}
        assert ha.run(call, variables) is None
        assert all("response_variable" in action for action in call), name
        done(hatch, ha, variables[call[-1]["response_variable"]])
    for kind, what in ha.sent:
        assert kind != "request" or len(json.dumps(what)) <= 4096


def test_the_lists_are_read_in_pieces_and_read_again_when_they_change_in_between(hatch):
    """The guide's script for reading the lists, on a Hatch whose lists take more than one piece: the pieces are
    joined; and when the lists change between two pieces (another `rev`), it starts again and hands over the new ones."""
    scripts, _ = guide_yaml()
    for n in range(9):
        assert hatch.request({"op": "ring_save", "name": f"Sound {n}", "step": {"on": False, "vol": 10, "uri": f"https://example.com/{n}/" + "a" * 220}})[0] == 200
    ha = HomeAssistant(hatch, scripts)
    lists = ha.call("script.hatch_lists", {}, {}, True)
    offsets = [what for _, what in ha.sent]
    assert lists == hatch.lists() and len(offsets) >= 2 and offsets[0] == 0 and offsets == sorted(offsets)

    ha.sent.clear()
    changed = []

    def change_once(action):
        if ha.sent and not changed:    # the first piece is read: the lists change before the second
            changed.append(hatch.request({"op": "ring_move", "i": 0, "to": 1}))
    ha.before = change_once
    lists = ha.call("script.hatch_lists", {}, {}, True)
    offsets = [what for _, what in ha.sent]
    assert changed and changed[0][0] == 200 and offsets.count(0) == 2, offsets
    assert lists == hatch.lists() and [item["name"] for item in lists["ring"]][:2] == ["Sound 1", "Sound 0"]


def test_a_piece_that_ends_in_a_space_is_joined_whole(sim_exe):
    """Home Assistant takes the spaces off the ends of a text a template makes (the stand-in does too): the guide's
    script keeps the pieces as a list, so a piece that ends in a space inside a name or an address loses nothing."""
    scripts, _ = guide_yaml()

    def filled(pad):
        h = Hatch(sim_exe)
        for n in range(10):
            more = min(pad, 80) if n == 0 else max(0, pad - 80) if n == 1 else 0
            uri = "hatch-library:///Recordings/" + "x" * more + "good night " * 13 + ".mp3"
            assert h.request({"op": "ring_save", "name": f"Sound {n}", "step": {"on": False, "vol": 10, "uri": uri}})[0] == 200
        return h
    first = filled(0)
    try:
        whole = json.dumps(first.lists(), separators=(",", ":"))
        assert first.items(0)["next"] == 3000 and whole == first.items(0)["data"] + first.items(3000)["data"]   # the text as the Hatch writes it
        # So many more letters in the first two addresses put a space of a later one at the end of the first piece.
        pad = next(p for p in range(161) if whole[2999 - p] == " ")
    finally:
        first.close()
    hatch = filled(pad)
    try:
        assert hatch.items(0)["data"].endswith(" ") and hatch.items(0)["next"] == 3000
        ha = HomeAssistant(hatch, scripts)
        assert ha.call("script.hatch_lists", {}, {}, True) == hatch.lists()
    finally:
        hatch.close()


def test_a_change_made_for_lists_that_changed_is_made_again(hatch):
    """The guide's script that switches a schedule: when the lists change between its look at the revision and its
    request, the Hatch answers 409, and the script looks and asks again."""
    walk(hatch)
    scripts, _ = guide_yaml()
    ha = HomeAssistant(hatch, scripts)
    changed = []

    def change_once(action):
        if action.endswith("_hatch_request") and not changed:
            changed.append(hatch.request({"op": "ring_move", "i": 0, "to": 1}))
    ha.before = change_once
    reply = ha.call("script.hatch_schedule_switch", {"index": 0, "on": False}, {}, True)
    assert reply["status"] == 200 and sched(hatch, 0)["enabled"] is False
    asked = requests_sent(ha)
    assert len(asked) == 2 and asked[0]["rev"] != asked[1]["rev"] == hatch.lists()["rev"] - 1


def test_the_coming_starts_are_in_order_and_leave_out_what_does_not_run(hatch):
    """The guide's script for the coming starts: soonest first, a schedule that is switched off left out, a start
    of today that is still to come counted, one that has passed not."""
    scripts, _ = guide_yaml()
    step = {"on": True, "rgbw": [255, 0, 0, 0], "b": 10, "vol": 0}
    for name, h, m, days, enabled in (("Weekend", 8, 0, 65, True), ("Passed", 19, 5, 127, True), ("Off", 20, 0, 127, False), ("Late", 21, 30, 127, True)):
        assert hatch.request({"op": "sched_save", "name": name, "h": h, "m": m, "days": days, "minutes": 10, "enabled": enabled, "step": step})[0] == 200
    assert hatch.request({"op": "sched_skip", "i": 0, "times": 2})[0] == 200    # Weekend: Saturday's and Sunday's left out
    ha = HomeAssistant(hatch, scripts)
    reply = ha.call("script.hatch_upcoming", {}, {}, True)
    assert [(s["name"], s["at"]) for s in reply["starts"]] == [("Late", "2026-12-11T21:30:00"), ("Passed", "2026-12-12T19:05:00"), ("Weekend", "2026-12-19T08:00:00")]


# ---------- what the guide names is there

def test_the_entities_and_actions_the_guide_names_are_in_the_release_image():
    """The sensors, the buttons and the actions of the guide, by the names the release config gives them."""
    from esphome_config import action, entity, resolved
    config = resolved("hatch-release.yaml", update_unsigned="true")
    text = GUIDE.read_text()
    for domain, config_domain, name in (("sensor", "text_sensor", "Next Schedule"), ("sensor", "text_sensor", "Next Schedule Name"),
                                        ("sensor", "text_sensor", "Turns Off"), ("sensor", "text_sensor", "Schedule Decision"),
                                        ("sensor", "sensor", "Routine Step"), ("button", "button", "Start Next Schedule"),
                                        ("button", "button", "Skip Next Schedule")):
        entity(config, config_domain, name=name)
        assert f"`{domain}.{NAME}_{name.lower().replace(' ', '_')}`" in text, name
    entity(config, "number", name="Loudest Volume")
    for name, takes in (("hatch_request", {"body"}), ("hatch_items", {"offset"}), ("favorite_play", {"index"}), ("library_page", {"directory", "offset", "limit"})):
        assert set(action(config, name)["variables"]) == takes and name in text, name
    # Both of the Hatch's two actions are a reply and nothing else: the guide says a call without one is refused.
    assert action(config, "hatch_request")["supports_response"] == action(config, "hatch_items")["supports_response"] == "only"
