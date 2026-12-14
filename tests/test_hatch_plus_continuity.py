"""The controller across a snooze, a restart, an update back and forth, and a long uptime (no hardware).

The millisecond clock the controller reads wraps every 49.7 days, and a signed difference from a stored value turns
negative half-way there. The host tests can be built with the clock started anywhere (HATCH_TEST_CLOCK_BASE in
tests/host/hatch_plus/mock_esphome.h): the schedule, timer and restart tests run again past 2^31 ms and just before
the wrap, where "0 means not set" and "this moment is still to come" go wrong first.
"""
from pathlib import Path
import shutil
import subprocess

import pytest

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "tests/host/hatch_plus"
COMPONENT = ROOT / "esphome/components/hatch_plus"
FLAGS = ["-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-DUSE_HATCH_PLUS_PRESETS", "-DUSE_HATCH_PLUS_NIGHT_LIGHT",
         "-I", str(HOST), "-I", str(COMPONENT)]
# Past 2^31 ms (24.9 days up), and close enough to the wrap (49.7 days) that every test crosses it.
LATE = ["0x80000000u", "0xFFFFFF00u"]


@pytest.fixture(scope="module")
def controller_object(tmp_path_factory):
    """The controller compiled once for each clock base; each test then compiles only itself."""
    compiler = shutil.which("c++")
    assert compiler, "a host C++ compiler is required"
    built = {}

    def build(base):
        if base not in built:
            folder = tmp_path_factory.mktemp("controller")
            objects = []
            for source in sorted(COMPONENT.glob("*.cpp")):
                obj = folder / f"{source.stem}_{base}.o"
                subprocess.run([compiler, *FLAGS, f"-DHATCH_TEST_CLOCK_BASE={base}", "-c", str(source), "-o", str(obj)], check=True)
                objects.append(str(obj))
            built[base] = objects
        return built[base]

    return build


def run(tmp_path, controller_object, name, base):
    exe = tmp_path / name
    subprocess.run([shutil.which("c++"), *FLAGS, f"-DHATCH_TEST_CLOCK_BASE={base}", str(HOST / f"{name}.cpp"),
                    *controller_object(base), "-o", str(exe)], check=True)
    return subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_snooze_restart_rollback_and_selection(tmp_path, controller_object, base):
    """A "once" alarm can be snoozed and a snoozed alarm comes back as it was; schedule_alarm keeps a plan; a restart
    in a slow start or a sunrise goes on from where it was and keeps a snooze; the buttons in a sunrise; options
    changed by an earlier build; the selection's own record; the loop's cost; a preset over a slow sound."""
    out = run(tmp_path, controller_object, "continuity_test", base)
    assert "continuity: ok" in out


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_a_restart_in_a_run_whenever_the_clock_is_set(tmp_path, controller_object, base):
    """A restart (the Restart button, an update) at any moment of a run, with the clock set at once, after 5 to 140
    seconds, in the run's last minute or never: the sound is back within seconds, started once, never louder than the
    schedule's volume, and ends when due; a wind-down goes on from where the light was; a late card only delays the
    sound; a run turned off by hand stays off after a restart and a power cut; a power cut is picked up at the first
    minute the clock is known, for the time left."""
    out = run(tmp_path, controller_object, "restart_clock_test", base)
    assert "restart clock: ok" in out


def test_the_time_anchor(tmp_path):
    """The time through a restart: the anchor's wall clock plus what the slow oscillator's count went on by. Days
    after power-on, an oscillator a hundredth off, the count's wrap, a count that began again, an anchor too old,
    damaged, absent, without a calibration, and passed on too often without a time source."""
    exe = tmp_path / "time_anchor_test"
    subprocess.run([shutil.which("c++"), *FLAGS, str(HOST / "time_anchor_test.cpp"), "-o", str(exe)], check=True)
    assert "time anchor: ok" in subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_a_restart_with_a_clock_that_is_not_yet_confirmed(tmp_path, controller_object, base):
    """A restart in a 5-minute run, in its wind-down and in a 510-minute run, with the clock kept through the restart
    and out by 0, -32 s, +130 s, +-15 s, +-10 min, or not kept at all, and the true time arriving after 10 to 20 s,
    later, or never: back at once, started once, not ended by the unconfirmed clock, ended when due once the true
    time is there; a bedtime whose minute fell in the restart starts once; off by hand stays off. And the source
    arriving from 3 s before to 3 s after the moment the Hatch goes back to what was on, in 100 ms steps, with the
    wall clock and the source in whole seconds as on the device: the restart's length is taken off once."""
    out = run(tmp_path, controller_object, "kept_clock_test", base)
    assert "kept clock: ok" in out


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_schedule_decisions(tmp_path, controller_object, base):
    """What the Hatch says it decided about each schedule start, for Home Assistant: started, early, already, skipped,
    alarms_off, waiting, second; snoozed, back, ended, stopped; the last line again after a restart."""
    out = run(tmp_path, controller_object, "decisions_test", base)
    assert "decisions: ok" in out


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_one_record_for_a_schedule(tmp_path, controller_object, base):
    """put_schedule and the setters from before it; the book made from the records of builds up to 2026.12.13 and of
    development builds, byte for byte; damaged records; a power cut in the middle; an earlier build after a roll-back
    still reads its own records, and what it changes counts after the next update."""
    out = run(tmp_path, controller_object, "schedule_book_test", base)
    assert "schedule book: ok" in out


def test_the_routine_runner_alone(tmp_path):
    """RoutineRunner (routine_runner.h) built from routine_runner.cpp alone, with a pretend Hatch: steps by a timer,
    a track's end and a tap; an alarm back from a snooze; the tone for an alarm whose sound does not play; a last
    step that went dark and quiet; a restart in a step."""
    exe = tmp_path / "routine_runner_test"
    subprocess.run([shutil.which("c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(COMPONENT),
                    str(HOST / "routine_runner_test.cpp"), str(COMPONENT / "routine_runner.cpp"), "-o", str(exe)], check=True)
    assert "routine runner: ok" in subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout


def test_stores_alone(tmp_path):
    """Stores (stores.h) built from stores.cpp and schedule_records.cpp alone, with pretend preferences: favourites,
    the selection's own record, an earlier build's record, plans, the book in two steps, both in one write, the
    revision, the night light, writes that fail."""
    exe = tmp_path / "stores_test"
    subprocess.run([shutil.which("c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(HOST), "-I", str(COMPONENT),
                    str(HOST / "stores_test.cpp"), str(COMPONENT / "stores.cpp"), str(COMPONENT / "schedule_records.cpp"),
                    "-o", str(exe)], check=True)
    assert "stores: ok" in subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout


@pytest.mark.parametrize("base", ["0u", LATE[1]])
def test_how_the_schedule_book_is_kept(tmp_path, controller_object, base):
    """The stored record (generation, checksum, the book before it); the records of 2026.12.18 byte for byte as that
    build wrote them (fixtures_2026_12_18.h); a power cut at every point of a save and of a start; each kind of edit
    an earlier build makes after a roll-back, taken over as a whole; writes that fail; damaged records; what an
    earlier build finds; the records a save writes."""
    out = run(tmp_path, controller_object, "schedule_storage_test", base)
    assert "schedule storage: ok" in out


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_the_clock_tick_in_the_controller(tmp_path, controller_object, base):
    """The 1 s tick: a minute is looked at once, only with a clock set since the start; a minute a restart covered is
    caught up; a clock put back starts nothing twice; sensors are published when they change."""
    out = run(tmp_path, controller_object, "schedule_tick_test", base)
    assert "schedule tick: ok" in out


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_a_run_through_restarts_cuts_hands_and_edits(tmp_path, controller_object, base):
    """A restart in the first seconds of a schedule's start begins it again, whole (card and web sound, a crash and
    an update); turned off by hand it stays off through a power cut; a brightness button in a slow light; a sound
    started over a schedule from an app ends its run; a snoozed alarm is not judged by a clock that is not set yet;
    the schedule that is on, stored again, runs on; every write moves the revision and a restart gives none again;
    how late a schedule may start; a restart over the end of summer time; a hand in a start; the note for a power
    cut waits for the fade; a run that went quiet by itself."""
    out = run(tmp_path, controller_object, "run_through_test", base)
    assert "run through: ok" in out


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_a_light_changed_by_hand_in_a_running_schedule(tmp_path, controller_object, base):
    """The rule in scheduler.h: a call to the light (the page, an app, Home Assistant), the brightness buttons and the
    night-light button change only the light; the run, its sound and its end go on, and the wind-down takes down the
    light as it then is, before it begins and while it is under way."""
    out = run(tmp_path, controller_object, "hand_light_test", base)
    assert "hand light: ok" in out


@pytest.mark.parametrize("base", LATE)
@pytest.mark.parametrize("name", ["schedule_test", "schedule_extras_test", "app_hooks_test", "restart_end_test",
                                  "resume_test", "stock_test"])
def test_schedules_timers_and_restarts_at_a_long_uptime(tmp_path, controller_object, name, base):
    """The existing schedule, timer, wind-down and restart tests, unchanged, 24.9 and 49.7 days after the start (the
    wind-down after a restart was dead from 2^31 ms on)."""
    run(tmp_path, controller_object, name, base)


@pytest.mark.parametrize("base", ["0u", *LATE])
def test_keep_same_sound(tmp_path, controller_object, base):
    """Keep Same Sound: off or not configured, a schedule that starts over its own sound starts it again; on, the
    same looping sound plays on through the start and through a later step, and only the volume moves; another
    sound, or a track that plays once, still starts afresh."""
    out = run(tmp_path, controller_object, "keep_sound_test", base)
    assert "keep sound: ok" in out


def test_stored_records_keep_their_layout():
    """A byte with two names (the effect that was "rainbow", the length code that was "reserved") is one byte: the
    records are read from flash at their exact size."""
    favourites = (COMPONENT / "favorites.h").read_text()
    routine = (COMPONENT / "routine.h").read_text()
    assert "union {\n    uint8_t timer_code{0};\n    uint8_t reserved;\n  };" in favourites
    assert "union {\n    uint8_t effect;\n    uint8_t rainbow;\n  };" in favourites
    assert "union {\n    uint8_t effect{0};\n    uint8_t rainbow;\n  };" in routine
    # The sizes themselves are static_asserts at the top of continuity_test.cpp.
    assert "sizeof(FavoriteStore) == 4928" in (HOST / "continuity_test.cpp").read_text()
