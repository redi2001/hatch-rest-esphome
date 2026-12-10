"""Compile and run the tests for finding a time inside an audio file and for the position reporter."""
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_seek_math(tmp_path):
    host = ROOT / "tests/host/sd_cache"
    component = ROOT / "esphome/components/sd_cache"
    executable = tmp_path / "seek_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host), "-I", str(component), str(host / "seek_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def _host(tmp_path, name, *args, sanitize=False):
    host = ROOT / "tests/host/sd_cache"
    component = ROOT / "esphome/components/sd_cache"
    executable = tmp_path / name
    flags = ["-fsanitize=address,undefined"] if sanitize else []
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", *flags,
        "-I", str(host), "-I", str(component), str(host / f"{name}.cpp"), "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable), *args], check=True)


def test_the_config_uses_position_and_seek():
    """The device config calls these by name from its lambdas; nothing else here compiles the config."""
    header = (ROOT / "esphome/components/sd_cache/sd_cache_media_source.h").read_text()
    for name in ("int32_t position_ms() const", "uint32_t duration_ms() const", "bool seek(", "current_uri() const", "bool is_moving() const"):
        assert name in header, name
    config = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    for needle in ("action: media_seek", "name: Media Position", "name: Media Duration", "name: Now Playing", "PositionReporter"):
        assert needle in config, needle


def test_the_player_cannot_hold_the_main_program_off_the_processor(tmp_path):
    """A unit restarted mid-story (task watchdog, the player decoding): the player ran above the main program and
    did not have to wait. Its priority, its rests, the pace of a download and the size of a card read are rules in
    player_tuning.h, checked for what each is for (tests/host/sd_cache/tuning_test.cpp)."""
    _host(tmp_path, "tuning_test", str(tmp_path))


def test_a_file_on_repeat_is_played_again_by_the_same_session(tmp_path):
    """A file on the card, or a sound in memory, that is on repeat is read again from its start by the session
    that played it (pass_loop.h, card_feed.h): seven passes, one open. Whatever stands in the way (the file cannot
    be put back to its start) ends the session as a pass always ended, and another is started; a card that stops
    giving the file in the middle of a pass is a failure. The file a session plays is opened by CardFeed, which
    reads it a card-sized piece at a time (checked on the stream itself)."""
    _host(tmp_path, "loop_test", str(tmp_path), sanitize=True)


def test_readings_are_sent_when_they_change():
    """What the timing run on a unit showed to be waste in the config, and was taken out."""
    config = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    # Home Assistant is told readings when they change, not every second.
    assert config.count("filters: *motion_filter") == 2 and "filters: &motion_filter" in config
    assert "filters: *power_filter" in config and "id: current_favorite_sensor" in config
    assert "baud_rate: 921600" in config
    # Tried and taken out again, because the timing run showed no gain: the MP3 decoder's memory in internal RAM
    # (26 % of a core either way, and 26 KB of internal heap gone while it plays).
    assert "buffer_memory: internal" not in config


def test_what_the_player_does_when_a_download_or_the_card_goes_away(tmp_path):
    """A story whose download breaks off is picked up on a new connection; a card that does not mount is tried
    again; a card that fails after it mounted is started afresh; a pass that broke off is a failure, not an end;
    "idle" is said only when the play task is gone. The rules are plain functions (resilience.h)."""
    _host(tmp_path, "resilience_test")
    config = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    assert "name: Card Problem" in config and "id(sd_cache_source).card_problem()" in config


def test_who_may_use_the_card(tmp_path):
    """One rule for "is the card busy" (card_use.h) and one for what a file is by its name (audio_ext.h)."""
    _host(tmp_path, "card_use_test", sanitize=True)
    # The card is asked for its free room in one place only.
    source = "".join(p.read_text() for p in sorted((ROOT / "esphome/components/sd_cache").glob("*.cpp")))
    assert source.count("esp_vfs_fat_info(") == 1
