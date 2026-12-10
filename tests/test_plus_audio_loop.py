"""Production speaker_source C++ with passive host interfaces, not a player model."""
from pathlib import Path
import shutil
import subprocess
import pytest
ROOT = Path(__file__).resolve().parents[1]

@pytest.fixture(scope="module")
def pipeline_exe(tmp_path_factory):
    host = ROOT / "tests/host/speaker_source"
    component = ROOT / "esphome/components/speaker_source"
    # Use the project's installed MediaSource contract; platform interfaces alone are mocked.
    esphome = pytest.importorskip("esphome", reason="ESPHome is not installed here")
    installed = Path(esphome.__file__).parent.parent
    builds = ROOT / "esphome/.esphome/build"
    wav = next((path for path in sorted(builds.glob("*/managed_components/esphome__micro-wav"))
                if (path / "src/wav_decoder.cpp").is_file()), None)
    if wav is None:
        pytest.skip("the micro-wav decoder comes with a firmware build (or fetch it as the Host tests workflow does)")
    compiler = shutil.which("c++")
    assert compiler, "host C++ compiler required"
    exe = tmp_path_factory.mktemp("speaker-pipeline") / "pipeline_test"
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter",
                    "-DUSE_ESP32", "-I", str(host), "-I", str(component), "-I", str(installed), "-I", str(wav / "include"),
                    str(host / "pipeline_test.cpp"), str(component / "speaker_source_media_player.cpp"),
                    str(component / "speaker_source_hatch.cpp"),
                    str(wav / "src/wav_decoder.cpp"),
                    "-o", str(exe)], check=True)
    return exe

@pytest.mark.parametrize("scenario", ["eof_repeat", "no_sound_repeat", "broke_off_repeat", "repeat_flags", "stop", "replace", "volume", "repeat_all", "smart_to_stock", "idle_smart_to_stock", "pending_smart_to_stock", "sendspin_restart_mid_stream", "stuck_source_released", "stuck_source_stop", "released_source_new_stream", "slow_simple_source", "loudness_trim", "audio_level", "audio_level_pieces", "pending_stock_reselection", "replace_idle_before_loop", "replace_preserves_other_pipeline", "stop_pending_smart"])
def test_speaker_pipeline(pipeline_exe, scenario):
    subprocess.run([str(pipeline_exe), scenario], check=True)

@pytest.mark.parametrize("channels", [1, 2])
@pytest.mark.parametrize("chunk", [1, 3, 43, 44, 55, 56, 4095, 4096, 4097])
def test_real_wav_pcm_loops(pipeline_exe, channels, chunk):
    subprocess.run([str(pipeline_exe), "wav", str(chunk), str(channels)], check=True)


@pytest.mark.parametrize("channels", [1, 2])
@pytest.mark.parametrize("chunk", [1, 44, 4096, 4097])
@pytest.mark.parametrize("scenario", ["wav_one_session", "wav_session_breaks"])
def test_a_file_on_repeat_played_by_one_session(pipeline_exe, scenario, chunk, channels):
    """A file on repeat is played pass after pass by one playback session of the card's source (sd_cache
    pass_loop.h): for the player that is one start, a source that stays PLAYING, and every pass's audio once."""
    subprocess.run([str(pipeline_exe), scenario, str(chunk), str(channels)], check=True)
