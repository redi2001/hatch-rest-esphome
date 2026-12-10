"""The night light's fade: arithmetic on the host, and that the Plus config uses the component."""
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_fade_math(tmp_path):
    host = ROOT / "tests/host/hatch_night_light"
    component = ROOT / "esphome/components/hatch_night_light"
    executable = tmp_path / "fade_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host), "-I", str(component), str(host / "fade_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_stock_brightness_curve(tmp_path):
    """The original firmware's brightness curve, its inverse, and fades that stay a straight line in light."""
    host = ROOT / "tests/host/hatch_night_light"
    component = ROOT / "esphome/components/hatch_night_light"
    executable = tmp_path / "curve_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host / "mock"), "-I", str(host), "-I", str(component), str(host / "curve_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_rainbow(tmp_path):
    """The built-in rainbow: the cycle's arithmetic, and how the light begins, plays and ends it."""
    host = ROOT / "tests/host/hatch_night_light"
    component = ROOT / "esphome/components/hatch_night_light"
    executable = tmp_path / "rainbow_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host / "mock"), "-I", str(host), "-I", str(component), str(host / "rainbow_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_effects(tmp_path):
    """Candle, ocean and breathing: the arithmetic (range, pace, floors, palette, seed), and the light playing them."""
    host = ROOT / "tests/host/hatch_night_light"
    component = ROOT / "esphome/components/hatch_night_light"
    executable = tmp_path / "effects_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host / "mock"), "-I", str(host), "-I", str(component), str(host / "effects_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_sound_follow(tmp_path):
    """With the sound: the smoothing and the depth on known levels, and the light playing it."""
    host = ROOT / "tests/host/hatch_night_light"
    component = ROOT / "esphome/components/hatch_night_light"
    executable = tmp_path / "sound_follow_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host / "mock"), "-I", str(host), "-I", str(component), str(host / "sound_follow_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_audio_level(tmp_path):
    """The level the light follows: up for a quiet voice, down for the hiss between sentences, steady for a steady
    sound, on the beat for music."""
    executable = tmp_path / "audio_level_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(ROOT / "esphome/components/speaker_source"), str(ROOT / "tests/host/speaker_source/audio_level_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_plus_config_has_the_effect_select():
    config = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    light = config.split("- platform: hatch_night_light")[1].split("\n- platform:")[0]
    assert "  effect_select:\n    id: light_effect\n    name: Light Effect\n" in light
    # hatch_plus asks the light itself which effect plays, and tells it, by number: the select and the switch are
    # what Home Assistant sees of the same thing, and are not handed to hatch_plus.
    assert "  output_id: night_light_output\n" in light
    presets = config.split("\nhatch_plus:")[1]
    assert "    night_light_id: night_light_output\n" in presets
    assert "light_effect_select_id" not in presets and "rainbow_switch_id" not in presets
    controller = (ROOT / "esphome/components/hatch_plus/hatch_plus_light.cpp").read_text()
    assert "hatch_night_light::effects::KIND_COUNT == LIGHT_EFFECT_COUNT" in controller   # one numbering, checked at compile time
    assert "current_option" not in controller.split("uint8_t HatchPlus::light_effect() const")[1].split("\n}")[0]
    # The select's options are the effects in the order of the arithmetic's numbers, which are also the numbers a
    # favourite stores (hatch_plus/favorites.h).
    source = (ROOT / "esphome/components/hatch_night_light/light.py").read_text()
    assert 'EFFECTS = ["None", "Rainbow", "Candle", "Ocean", "Breathing", "With the sound", "Aurora", "Sunset", "Twinkle"]' in source
    maths = (ROOT / "esphome/components/hatch_night_light/effects_math.h").read_text()
    assert 'NAMES[KIND_COUNT] = {"None", "Rainbow", "Candle", "Ocean", "Breathing", "With the sound", "Aurora", "Sunset", "Twinkle"}' in maths
    favourites = (ROOT / "esphome/components/hatch_plus/favorites.h").read_text()
    assert 'LIGHT_EFFECT_OPTIONS[LIGHT_EFFECT_COUNT] = {"None", "Rainbow", "Candle", "Ocean", "Breathing", "With the sound", "Aurora", "Sunset", "Twinkle"}' in favourites


def test_plus_config_has_the_rainbow_switch():
    for name in ("hatch-plus-example.yaml",):
        config = (ROOT / "esphome" / name).read_text()
        light = config.split("- platform: hatch_night_light")[1].split("\n- platform:")[0]
        assert "  rainbow_switch:\n    id: rainbow_switch\n    name: Rainbow\n" in light
        # The switch is the light's own; hatch_plus reaches the rainbow, like every effect, through the light.
        assert "    night_light_id: night_light_output\n" in config.split("\nhatch_plus:")[1]


def test_plus_config_uses_the_night_light_component():
    config = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    assert "- platform: hatch_night_light\n  id: night_light\n" in config
    assert "  - hatch_night_light\n" in config.split("external_components:")[1].split("i2c:")[0]
    header = (ROOT / "esphome/components/hatch_night_light/hatch_night_light.h").read_text()
    # The fade is made in light: both ends through the original firmware's curve, mixed, and back.
    assert "create_default_transition() override" in header
    assert "light_of(this->state_, this->start_values_" in header and "curve::split(" in header
