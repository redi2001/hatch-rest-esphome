"""The Scheduler by itself (esphome/components/hatch_plus/scheduler.h) against a stand-in for the Hatch: no controller
and no ESPHome component is compiled in. Run at three uptimes: from 0, past 2^31 ms and just before the clock wraps."""
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "esphome/components/hatch_plus"
HOST = ROOT / "tests/host/hatch_plus"


@pytest.mark.parametrize("base", ["0u", "0x80000000u", "0xFFFFFF00u"])
def test_scheduler_with_a_stand_in_actuator(tmp_path, base):
    compiler = shutil.which("c++")
    assert compiler, "a host C++ compiler is required"
    exe = tmp_path / "scheduler_test"
    # HOST only for the stand-in of the log header that scheduler*.cpp include.
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-DHATCH_TEST_CLOCK_BASE={base}",
                    "-I", str(HOST), "-I", str(COMPONENT), str(HOST / "scheduler_test.cpp"),
                    str(COMPONENT / "scheduler.cpp"), str(COMPONENT / "scheduler_run.cpp"), "-o", str(exe)], check=True)
    out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
    assert "scheduler: ok" in out


def test_the_scheduler_names_no_esphome_type():
    for name in ("scheduler.h", "scheduler.cpp", "scheduler_run.cpp", "light_snapshot.h", "recent_log.h"):
        text = (COMPONENT / name).read_text()
        for word in ("light::", "media_player::", "ESPPreferenceObject", "global_preferences", "millis()", "hatch_plus.h"):
            assert word not in text, f"{name} uses {word}"
