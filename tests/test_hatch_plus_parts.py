"""Input (esphome/components/hatch_plus/input.h) and LightSound (light_sound.h) by themselves, each against a stand-in
for the Hatch: no controller and no ESPHome component is compiled in. Run at three uptimes: from 0, past 2^31 ms and
just before the clock wraps."""
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "esphome/components/hatch_plus"
HOST = ROOT / "tests/host/hatch_plus"
BASES = ["0u", "0x80000000u", "0xFFFFFF00u"]


def build_and_run(tmp_path, name, sources, includes, base):
    compiler = shutil.which("c++")
    assert compiler, "a host C++ compiler is required"
    exe = tmp_path / name
    flags = [flag for include in includes for flag in ("-I", str(include))]
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-DHATCH_TEST_CLOCK_BASE={base}", *flags,
                    *(str(source) for source in sources), "-o", str(exe)], check=True)
    return subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout


@pytest.mark.parametrize("base", BASES)
def test_input_with_a_stand_in_hatch(tmp_path, base):
    """Taps, double and triple taps, holds, repeats, the original's counted taps and ramps, the lock, a button down
    too long, the holds that save and delete a favourite."""
    # HOST only for the stand-in of the log header that input.cpp includes.
    out = build_and_run(tmp_path, "input_test", [HOST / "input_test.cpp", COMPONENT / "input.cpp"], [HOST, COMPONENT], base)
    assert "input: ok" in out


@pytest.mark.parametrize("base", BASES)
def test_light_and_sound_with_a_stand_in_lamp_and_player(tmp_path, base):
    """The fades between sounds, the original's fade times, the loudest volume, the glide, a schedule's slow sound and
    slow light, a favourite's light and effect, the night-light button's light, the buttons' steps. Built without
    any stand-in for ESPHome: light_sound.cpp includes none of it."""
    out = build_and_run(tmp_path, "light_sound_test", [HOST / "light_sound_test.cpp", COMPONENT / "light_sound.cpp"], [COMPONENT], base)
    assert "light and sound: ok" in out
