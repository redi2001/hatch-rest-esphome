"""The touch ring and schedules as editable lists, and a favourite written from values (no hardware)."""
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_ring_model_and_favourite_from_values(tmp_path):
    exe = tmp_path / "ring_model_test"
    subprocess.run([shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-I", str(ROOT / "esphome/components/hatch_plus"),
                    str(ROOT / "tests/host/hatch_plus/ring_model_test.cpp"), "-o", str(exe)], check=True)
    out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
    assert "ring model ok" in out


def test_what_the_web_page_uses_of_the_controller(tmp_path):
    """Both records replaced at once, a sound with the favourite's fade, and everything off after a while."""
    host = ROOT / "tests/host/hatch_plus"
    component = ROOT / "esphome/components/hatch_plus"
    exe = tmp_path / "app_hooks_test"
    subprocess.run([shutil.which("c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DUSE_HATCH_PLUS_PRESETS",
                    "-I", str(host), "-I", str(component),
                    str(host / "app_hooks_test.cpp"), *sorted(str(source) for source in component.glob("*.cpp")), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


def test_a_restart_keeps_the_end_where_it_was(tmp_path):
    """An update in the middle of a schedule with a length: the end comes back where it was due, not as late as the
    update took (found on hardware 2026-11-22)."""
    host = ROOT / "tests/host/hatch_plus"
    component = ROOT / "esphome/components/hatch_plus"
    exe = tmp_path / "restart_end_test"
    subprocess.run([shutil.which("c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DUSE_HATCH_PLUS_PRESETS",
                    "-I", str(host), "-I", str(component),
                    str(host / "restart_end_test.cpp"), *sorted(str(source) for source in component.glob("*.cpp")), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


def test_schedule_extras_and_the_alarm_tone(tmp_path):
    """Skip the next N, once, a slow sound; and the tone a wake alarm falls back to when its sound does not play."""
    host = ROOT / "tests/host/hatch_plus"
    component = ROOT / "esphome/components/hatch_plus"
    exe = tmp_path / "schedule_extras_test"
    subprocess.run([shutil.which("c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DUSE_HATCH_PLUS_PRESETS",
                    "-I", str(host), "-I", str(component),
                    str(host / "schedule_extras_test.cpp"), *sorted(str(source) for source in component.glob("*.cpp")), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


def test_sunrise_colours(tmp_path):
    """A schedule's sunrise: deep red, orange and amber, then the schedule's own colour; white late; no overshoot."""
    compiler = shutil.which("c++")
    assert compiler, "a host C++ compiler is required"
    exe = tmp_path / "sunrise_test"
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "esphome/components/hatch_plus"),
                    str(ROOT / "tests/host/hatch_plus/sunrise_test.cpp"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
