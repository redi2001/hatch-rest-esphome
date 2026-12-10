"""Compile offline charge and composed task cores without ESPHome or a bus adapter."""
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_standalone_power_controller(tmp_path):
    compiler = shutil.which("clang++") or shutil.which("g++")
    assert compiler, "a C++17 compiler is required for the standalone power core"
    executable = tmp_path / "power_controller_test"
    subprocess.run([
        compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
        "-I", str(ROOT), str(ROOT / "tests/host/power_controller_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_hardware_id(tmp_path):
    """The board's hardware ID from the two readings of its ID line: the table, the order of the steps, and every
    way the reading can go wrong (tests/host/hardware_id_test.cpp)."""
    compiler = shutil.which("clang++") or shutil.which("g++")
    assert compiler, "a C++17 compiler is required"
    executable = tmp_path / "hardware_id_test"
    subprocess.run([
        compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
        "-I", str(ROOT), str(ROOT / "tests/host/hardware_id_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_battery_display(tmp_path):
    """The battery level that is shown: the original firmware's figure on battery (its candidate filter, writing
    rules, limits and step table), a measured rate while charging, full only when the charger is done
    (tests/host/battery_display_test.cpp)."""
    compiler = shutil.which("clang++") or shutil.which("g++")
    assert compiler, "a C++17 compiler is required"
    executable = tmp_path / "battery_display_test"
    subprocess.run([
        compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
        "-I", str(ROOT), str(ROOT / "tests/host/battery_display_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_power_health(tmp_path):
    """Problems that used to leave no trace: the amplifier's enable not taking, and what set Power Owner Fault
    (tests/host/power_health_test.cpp)."""
    compiler = shutil.which("clang++") or shutil.which("g++")
    assert compiler, "a C++17 compiler is required"
    executable = tmp_path / "power_health_test"
    subprocess.run([
        compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
        "-I", str(ROOT), str(ROOT / "tests/host/power_health_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_example_config_has_the_health_reports_and_the_power_off_hook():
    """The device config asks for every report that makes a silent failure visible, and puts the card away before
    the unit switches itself off."""
    body = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    for name in ("Amplifier Problem", "Amplifier Enable Failures", "Charge Temperature Read Failures",
                 "Power Fault Causes", "Power Latch", "Sound Task Stuck", "Card Errors", "Card Free Space",
                 "Button Bus Errors", "Button Read Failures", "Motion Sensor Part", "Start Count",
                 "Hardware Version", "Charger Reports Charging"):
        assert f"name: {name}\n" in body, name
    hook = body.index("on_before_power_off:")
    assert "id(sd_cache_source).prepare_power_off();" in body[hook:hook + 120]
    # The start counter is written to flash at once: a unit that restarts again and again must still count.
    boot = body.index("on_boot:")
    assert "global_preferences->sync();" in body[boot:boot + 900] and "id(start_count).publish_state(count);" in body[boot:boot + 900]
