"""The device configs as ESPHome resolves them (tests/tools/esphome_config.py): each shipped config is valid, which
means every package fits the config under it and every id that is named exists; and what the firmware's design
relies on in a config is looked up in the resolved structure, where it stands whatever file and line it came from.
(These facts were looked for as lines of text in the YAML files before.)"""
from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent / "tools"))
from esphome_config import action, entity, lambdas, names, resolved  # noqa: E402

RELEASE = dict(update_unsigned="true")


@pytest.fixture(scope="module")
def release():
    return resolved("hatch-release.yaml", **RELEASE)


@pytest.fixture(scope="module")
def bluetooth():
    return resolved("hatch-release-bluetooth.yaml", **RELEASE)


@pytest.fixture(scope="module")
def example():
    return resolved("hatch-plus-example.yaml")


@pytest.fixture(scope="module")
def gift():
    return resolved("hatch-gift-example.yaml")


@pytest.mark.parametrize("name,subs", [("hatch-release.yaml", RELEASE), ("hatch-release-bluetooth.yaml", RELEASE),
                                       ("hatch-plus-example.yaml", {}), ("hatch-gift-example.yaml", {})])
def test_every_shipped_config_is_valid(name, subs):
    """The release image, the Bluetooth build, the example a build of one's own starts from and the config for a
    Hatch that goes to another house: ESPHome takes each, with every package on top of it and every id found."""
    config = resolved(name, **subs)
    assert config["esphome"]["name"]
    # ESP-IDF 6 removed the legacy calibration API used by the power controller.
    assert config["esp32"]["framework"]["version"] == "5.5.6"


def test_a_release_image_without_a_key_is_refused():
    """Built with no publisher's key and without saying "unsigned", the release config is not valid: an image that
    would install updates without checking who made them cannot be built by leaving something out."""
    with pytest.raises(AssertionError, match="public_key is empty"):
        resolved("hatch-release.yaml")


# ---------- the page (hatch_web) ----------
def test_the_page_is_given_every_part_of_the_hatch_it_shows(release, example):
    """The page's component is a package on the example config: the example itself has no page, and the release image
    hands the page the light, the player, the card, the clock, the switches and the readings it shows."""
    assert "hatch_web" not in example
    page = release["hatch_web"]
    wanted = {"controller_id": "hatch_controller", "light_id": "night_light", "media_player_id": "player", "source_id": "sd_cache_source",
              "clock_light_id": "clock_light", "display_id": "clock_display", "display_text_id": "display_text",
              "pulse_strength_id": "pulse_strength", "loop_switch_id": "loop_sound", "clock_switch_id": "show_clock",
              "clock_follow_switch_id": "clock_follows_light", "lock_switch_id": "toddler_lock", "rainbow_switch_id": "rainbow_switch",
              "volume_limit_id": "volume_limit", "amplifier_problem_id": "amplifier_problem", "restart_reason_id": "restart_reason",
              "start_count_id": "start_count", "update_id": "firmware_update", "auto_update_id": "auto_update",
              "early_update_id": "early_updates", "update_address_id": "update_address"}
    assert {key: page.get(key) for key in wanted} == wanted
    # The readings the page shows of the power are sensors the package makes for itself, beside Home Assistant's.
    for key in ("battery_id", "external_power_id", "wireless_power_id", "charging_id", "time_zone_id"):
        assert page[key].startswith("hatch_web_"), key
    power = release["hatch_plus_power"]
    assert power["battery_percent"]["id"] == page["battery_id"] and power["external_power_present"]["id"] == page["external_power_id"]
    assert power["wireless_voltage_present"]["id"] == page["wireless_power_id"] and power["charger_charging"]["id"] == page["charging_id"]


def test_the_set_up_wifi_never_closes_for_good(release):
    """ESPHome closes the set-up Wi-Fi when its provisioning window ends; the release image's window is the longest
    the setting holds. (What that number means to the installed ESPHome: tests/test_hatch_web.py.)"""
    assert release["provisioning"] == {"timeout": "4294967295ms"}


def test_travel_mode_is_wired_in_the_release_image(release):
    page = release["hatch_web"]
    assert page["travel_mode"] == {"hatch_plus_power_id": "plus_power_diagnostics", "button_id": "btn_bottom"}
    switch = entity(release, "switch", name="Travel Mode")
    # Kept by the Hatch itself, not by the switch: a restored "off" at a start would end travel mode.
    assert switch["id"] == "travel_mode" and switch["restore_mode"] == "DISABLED"
    assert "set_travel(true)" in lambdas(switch["turn_on_action"]) and "set_travel(false)" in lambdas(switch["turn_off_action"])
    assert entity(release, "light", id="wifi_indicator")["away_id"] == "travel_away"
    # Starting over is as it was: the Rest's ten seconds, and the Rest+'s power button with the bottom button; two
    # presses of the bottom button still show the address when not in travel mode.
    buttons = lambdas(release["binary_sensor"]) + lambdas(release.get("interval")) + lambdas(release.get("script"))
    assert "if (millis() - down >= 10000) { down = 0; id(hatch_web_page).start_over(true); }" in buttons
    assert "const bool both = id(btn_bottom).state && held != 0 && now - held < 1500;" in buttons
    assert "id(hatch_web_page).open_setup();" in lambdas(entity(release, "binary_sensor", id="btn_bottom"))


def test_a_new_hatch_tries_the_wifi_the_original_firmware_kept(release, bluetooth, gift):
    """The image other people install: its Wi-Fi is given on the set-up screen, so the network the original firmware
    kept can stand in for it. Not in a build that names a network of its own."""
    for image in (release, bluetooth):
        assert image["hatch_web"]["join_stock_wifi"] is True and image["hatch_web"]["setup_ap"] is True
        assert not image["wifi"].get("networks") and "ap" in image["wifi"]
        # Starting over forgets what it would read.
        assert image["hatch_web"]["forget_stock_data"] is True
    assert gift["hatch_web"]["join_stock_wifi"] is False


def test_the_config_for_a_hatch_that_goes_to_another_house(gift):
    """It carries nobody's Wi-Fi, offers its set-up Wi-Fi soon, and has the page with a first sign-in."""
    wifi = gift["wifi"]
    assert [n["ssid"] for n in wifi["networks"]] == ["hatch-not-set-up"] and wifi["ap"]["ap_timeout"] == "15s"
    page = gift["hatch_web"]
    assert page["setup_ap"] is True and page["first_login_password"] == "hatchsetup" and "captive_portal" not in gift
    assert "id(hatch_web_page).open_setup();" in lambdas(entity(gift, "binary_sensor", id="btn_bottom"))
    # Chicago's time unless its people choose another on the page: stated for both clocks, so it does not depend on
    # where the image was built (a config that names none takes the zone of the machine that builds it).
    assert {t["id"]: t["timezone"] for t in gift["time"]} == {"ha_time": "CST6CDT,M3.2.0,M11.1.0", "sntp_time": "CST6CDT,M3.2.0,M11.1.0"}


# ---------- the night light ----------
def test_the_night_light_is_the_firmwares_own_and_has_its_select_and_switch(example):
    light = entity(example, "light", id="night_light")
    assert light["platform"] == "hatch_night_light" and light["output_id"] == "night_light_output"
    assert (light["effect_select"]["id"], light["effect_select"]["name"]) == ("light_effect", "Light Effect")
    assert (light["rainbow_switch"]["id"], light["rainbow_switch"]["name"]) == ("rainbow_switch", "Rainbow")
    # The controller asks the light itself which effect plays, and tells it, by number: the select and the switch
    # are what Home Assistant sees of the same thing and are not handed to the controller.
    presets = example["hatch_plus"]["presets"]
    assert presets["night_light_id"] == "night_light_output"
    assert "light_effect_select_id" not in presets and "rainbow_switch_id" not in presets
    assert "hatch_night_light" in example["external_components"][0]["components"]


def test_home_assistants_sound_list_the_page_and_the_firmware_name_the_same_files(example, tmp_path):
    """One table of named sounds (hatch_plus/stock_sounds.h). Home Assistant's Stock Sound list is "None" and the
    table's names in its order; the page's own tables (catalog.json: `basics`, then `classics`) give the same
    names to the same files; nothing of the list is kept in flash (it says what plays). The names an earlier
    list had keep meaning the files they meant, for a preset saved then."""
    import json
    import shutil
    import subprocess
    root = Path(__file__).resolve().parents[1]
    source = tmp_path / "table.cpp"
    source.write_text(r"""
#include <cstdio>
#include "stock_sounds.h"
using namespace esphome::hatch_plus::stock;
int main() {
  for (const auto &s : SOUNDS) std::printf("now\t%s\t%s\n", s.name, s.file);
  for (const auto &s : EARLIER) std::printf("earlier\t%s\t%s\n", s.name, s.file);
  for (const char *name : {"Heartbeat", "Stream", "Pink Noise", "Dryer", "Ocean", "Wind", "Rain", "Birds", "Crickets",
                           "Brahms", "Twinkle", "Rockabye", "None", "Nothing of the kind"}) {
    const char *file = earlier_file_of(name);
    std::printf("was\t%s\t%s\n", name, file == nullptr ? "" : file);
  }
  for (const auto &s : SOUNDS) {
    if (address_of(s.name) != std::string(LIBRARY) + s.file || std::string(name_of_address(address_of(s.name))) != s.name) return 1;
  }
  if (!address_of("None").empty() || !address_of("Pink Noise").empty()) return 2;
  for (const char *other : {"", "hatch-library:///Stories/a.mp3", "http://example.org/Rest_Sounds/wav/006_wind16.wav",
                            "hatch-library:///Rest_Sounds/wav/006_wind16.wav.bak"}) {
    if (name_of_address(other) != NONE) return 3;
  }
  return 0;
}
""")
    exe = tmp_path / "table"
    subprocess.run([shutil.which("c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I",
                    str(root / "esphome/components/hatch_plus"), str(source), "-o", str(exe)], check=True)
    rows = [line.split("\t") for line in subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.splitlines()]
    table = [(name, file) for kind, name, file in rows if kind == "now"]
    names = [name for name, _ in table]
    assert len(set(names)) == len(names) == 17 and len({file for _, file in table}) == 17

    select = entity(example, "select", id="stock_sound")
    assert list(select["options"]) == ["None", *names]
    assert select.get("restore_value", False) is False and select["initial_option"] == "None"

    catalog = json.loads((root / "esphome/components/hatch_web/catalog.json").read_text())
    assert [tuple(pair) for pair in catalog["basics"] + catalog["classics"]] == table
    assert [name for name, _ in catalog["classics"]] == [f"{name} (older recording)" for name in ("Ocean", "Rain", "Birds")]
    assert "sounds" not in catalog and "stock" not in catalog

    # The twelve names of the list up to 2026.12.54, and the file each one played then.
    was = {name: file for kind, name, file in rows if kind == "was"}
    assert was == {
        "Heartbeat": "/Rest_Sounds/wav/001_heartbeat.wav", "Stream": "/Rest_Sounds/wav/002_waterstreamsmallclose16.wav",
        "Pink Noise": "/Rest_Sounds/wav/003_pinknoise16.wav", "Dryer": "/Rest_Sounds/wav/004_dryerclothes16.wav",
        "Ocean": "/Rest_Sounds/wav/005_oceanwaves16.wav", "Wind": "/Rest_Sounds/wav/006_wind16.wav",
        "Rain": "/Rest_Sounds/wav/007_rain16.wav", "Birds": "/Rest_Sounds/wav/009_birdschorus16.wav",
        "Crickets": "/Rest_Sounds/wav/010_crickets16.wav", "Brahms": "/Rest_Sounds/wav/011_brahms16.wav",
        "Twinkle": "/Rest_Sounds/wav/013_twinkle16.wav", "Rockabye": "/Rest_Sounds/wav/014_rockabye16.wav",
        "None": "", "Nothing of the kind": ""}
    # Each earlier name's file is still in the list, under the name it has now.
    now = {file: name for name, file in table}
    assert {name: now[file] for name, file in was.items() if file} == {
        "Heartbeat": "Heartbeat", "Stream": "Water", "Pink Noise": "White Noise", "Dryer": "Dryer",
        "Ocean": "Ocean (older recording)", "Wind": "Wind", "Rain": "Rain (older recording)",
        "Birds": "Birds (older recording)", "Crickets": "Crickets", "Brahms": "Brahms Lullaby", "Twinkle": "Twinkle",
        "Rockabye": "Rockabye"}


# ---------- the controller ----------
def test_the_controller_is_given_the_clock_and_the_sensors_it_publishes(example):
    ids = {key: value for key, value in example["hatch_plus"].items() if key.endswith("_id")}
    assert ids == {"light_id": "night_light", "media_player_id": "player", "time_id": "ha_time",
                   "current_favorite_sensor_id": "current_favorite_sensor", "routine_step_sensor_id": "routine_step_sensor",
                   "alarm_snooze_sensor_id": "alarm_snooze_sensor", "alarm_snoozed_sensor_id": "alarm_snoozed_sensor",
                   "schedule_decision_sensor_id": "schedule_decision", "next_schedule_sensor_id": "next_schedule",
                   "next_schedule_name_sensor_id": "next_schedule_name", "turns_off_sensor_id": "turns_off",
                   "keep_sound_switch_id": "keep_same_sound"}
    # Keep Same Sound is off until switched on, and stays as it was set through a restart.
    keep = entity(example, "switch", id="keep_same_sound")
    assert keep["name"] == "Keep Same Sound" and keep["restore_mode"] == "RESTORE_DEFAULT_OFF" and keep["optimistic"] is True
    assert keep["entity_category"] == "config"
    # The two moments are told as timestamps; the name beside the first is plain text.
    assert entity(example, "text_sensor", id="next_schedule")["device_class"] == "timestamp"
    assert entity(example, "text_sensor", id="turns_off")["device_class"] == "timestamp"
    assert "device_class" not in entity(example, "text_sensor", id="next_schedule_name")


def test_spoken_messages_have_a_switch_and_only_a_button_makes_the_hatch_speak(release, bluetooth, example):
    """The release image's "Spoken Messages" switch (on unless switched off, kept through a restart) is the one the
    page's component asks; starting over speaks for the button hold and not for Home Assistant's action; the
    Bluetooth build speaks for the three presses and not for Home Assistant's button."""
    switch = entity(release, "switch", id="spoken_messages")
    assert switch["name"] == "Spoken Messages" and switch["restore_mode"] == "RESTORE_DEFAULT_ON" and switch["optimistic"] is True
    assert switch["entity_category"] == "config"
    web = release["hatch_web"]
    assert web["voice_prompts"] is True and web["voice_switch_id"] == "spoken_messages"
    action = next(a for a in release["api"]["actions"] if a["action"] == "start_over")
    assert "id(hatch_web_page).start_over();" in lambdas(action) and "start_over(true)" not in lambdas(action)
    assert lambdas(release["binary_sensor"]).count("start_over(true)") + lambdas(release.get("interval")).count("start_over(true)") \
        + lambdas(release.get("script")).count("start_over(true)") == 2
    # Bluetooth mode's two lines go through the same rule (by a button), and only the three presses say "by a button".
    mode = bluetooth["hatch_bluetooth"]
    assert "id(hatch_web_page).say(name.c_str(), true);" in lambdas(mode["say"])
    everything = lambdas(bluetooth)
    assert everything.count("switch_mode(true)") == 1 and "switch_mode();" in lambdas(entity(bluetooth, "button", name="Bluetooth Speaker"))
    assert "spoken_messages" not in str(example)


def test_the_hatch_tells_home_assistant_its_address(release, bluetooth):
    """Home Assistant's card links a Hatch's address to the Hatch's own page: the entity it reads is "IP Address"."""
    for config in (release, bluetooth):
        found = [e["ip_address"] for e in config["text_sensor"] if e.get("platform") == "wifi_info" and "ip_address" in e]
        assert len(found) == 1 and found[0]["name"] == "IP Address" and found[0]["entity_category"] == "diagnostic"


def test_home_assistant_is_told_whether_the_buttons_are_locked(release, bluetooth):
    """The lock switch is the lock by hand alone; "Buttons Locked" also covers the lock's own rule and a routine's
    lock, and the card reads the Hatch again when it changes."""
    for config in (release, bluetooth):
        found = [e for e in config["binary_sensor"] if e.get("platform") == "template" and e.get("name") == "Buttons Locked"]
        assert len(found) == 1 and "get_child_lock()" in str(found[0]["lambda"]) and "entity_category" not in found[0]
        lock = [e for e in config["switch"] if e.get("name") == "Toddler Lock"]
        assert len(lock) == 1 and "set_child_lock(true)" in str(lock[0]["on_turn_on"]) and "set_child_lock(false)" in str(lock[0]["on_turn_off"])


@pytest.mark.parametrize("which", ["release", "bluetooth", "gift"])
def test_the_page_is_told_the_track_of_music_from_another_app(which, request):
    """Music Assistant names the track it sends: the Hatch's page shows it, from the source that plays that music and
    the two texts that source's hub keeps. Neither text is an entity in Home Assistant, which has the player's own."""
    config = request.getfixturevalue(which)
    web = config["hatch_web"]
    assert web["music_source_id"] == "sendspin_source" and web["music_title_id"] == "music_title" and web["music_artist_id"] == "music_artist"
    assert [m["id"] for m in config["media_source"] if m["platform"] == "sendspin"] == ["sendspin_source"]
    kinds = {e["id"]: e for e in config["text_sensor"] if e.get("platform") == "sendspin"}
    assert kinds["music_title"]["type"] == "title" and kinds["music_artist"]["type"] == "artist"
    assert all(e["internal"] is True for e in kinds.values())


@pytest.mark.parametrize("which", ["example", "release", "bluetooth", "gift"])
def test_sendspin_startup_profile(which, request):
    """The early player configuration supplies startup lead and preserves the source formats."""
    config = request.getfixturevalue(which)
    source = entity(config, "media_source", id="sendspin_source")
    assert source["buffer_size"] == 180000
    # The advertised two thirds must hold the 500 ms live target at the highest wire rate.
    stereo_bytes_per_second = source["sample_rate"] * 2 * 2
    assert source["buffer_size"] * 2 // 3 >= stereo_bytes_per_second // 2
    assert source["codecs"] == ["flac", "opus", "pcm"]
    assert source["sample_rate"] == 48000
    assert source["fixed_delay"] == "0us" and source["initial_static_delay"] == "0ms"
    assert not source.get("task_stack_in_psram") and "decode_memory" not in source
    (boot,) = [b for b in config["esphome"]["on_boot"] if "set_player_config(" in lambdas(b)]
    assert boot["priority"] > 200  # before the hub starts after Wi-Fi
    setup = lambdas(boot)
    assert "Codec::FLAC, Codec::OPUS, Codec::PCM" in setup
    assert "channels : {2, 1}" in setup and "channels, 48000, 16" in setup
    assert f"audio_buffer_capacity = {source['buffer_size']};" in setup
    assert "required_lead_time_ms = 900;" in setup
    assert "id(sendspin_hub).set_player_config(player);" in setup


def test_the_player_reports_where_it_is_and_can_be_moved(example):
    seek = action(example, "media_seek")
    assert "id(sd_cache_source).seek(" in lambdas(seek)
    assert {"Media Position", "Media Duration", "Now Playing", "Card Problem"} <= names(example)
    assert "id(sd_cache_source).card_problem()" in lambdas(entity(example, "binary_sensor", name="Card Problem"))
    assert "PositionReporter" in lambdas(example["interval"])


def test_readings_are_told_when_they_change(example):
    """What a timing run on a unit showed to be waste, and was taken out: Home Assistant is told a reading when it
    changes, not every second."""
    motion = example["hatch_accelerometer"]
    filtered = [key for key, value in motion.items() if isinstance(value, dict) and value.get("filters")]
    assert len(filtered) >= 2, filtered
    assert example["logger"]["baud_rate"] == 921600
    # Tried and taken out again, because the timing run showed no gain: the MP3 decoder's memory in internal RAM.
    assert "buffer_memory" not in str(example.get("media_player")) and "buffer_memory" not in str(example.get("speaker"))


# ---------- power ----------
def test_every_report_that_makes_a_silent_failure_visible_is_asked_for(example):
    assert {"Amplifier Problem", "Amplifier Enable Failures", "Charge Temperature Read Failures", "Power Fault Causes",
            "Power Latch", "Sound Task Stuck", "Card Errors", "Card Free Space", "Button Bus Errors", "Button Read Failures",
            "Motion Sensor Part", "Start Count", "Hardware Version", "Charger Reports Charging"} <= names(example)
    power = example["hatch_plus_power"]
    # The card is put away before the unit switches itself off.
    assert "id(sd_cache_source).prepare_power_off();" in lambdas(power["on_before_power_off"])
    # The start counter is written to flash at once: a unit that restarts again and again must still count.
    boot = lambdas(example["esphome"]["on_boot"])
    assert "global_preferences->sync();" in boot and "id(start_count).publish_state(count);" in boot


@pytest.mark.parametrize("which", ["release", "bluetooth", "example", "gift"])
def test_the_power_chip_is_never_programmed_and_the_memory_map_is_left_alone(which, request):
    """Two settings no shipped config may switch on: writing the power chip's permanent memory, and the memory
    layout that the original bootloader does not start."""
    config = request.getfixturevalue(which)
    assert config["hatch_plus_power"]["allow_nvm_programming"] is False
    assert config["esp32"]["framework"]["advanced"]["sram1_as_iram"] is False


# ---------- updates ----------
def test_the_hatch_has_one_updater(release):
    """ESPHome's own update platform is not in the image: nothing looks for updates, or installs one, but the entity
    that checks."""
    assert [u["platform"] for u in release["update"]] == ["hatch_update"]
    updater = release["update"][0]
    assert (updater["id"], updater["name"], updater["update_interval"]) == ("firmware_update", "Firmware", "12h")
    # Nothing in the config makes it look on a schedule of its own, and no second source of firmware is named.
    asked = []

    def walk(node):
        if isinstance(node, dict):
            if "component.update" in node:
                asked.append(node["component.update"])
            for value in node.values():
                walk(value)
        elif isinstance(node, list):
            for value in node:
                walk(value)
    walk(release)
    assert all(a.get("id") != "firmware_update" for a in asked), asked
    assert "firmware_source" not in str(release) and "http_request" not in [u["platform"] for u in release["update"]]


# ---------- the Bluetooth speaker build ----------
def test_the_bluetooth_build_is_the_release_image_with_the_speaker_mode_on_top(bluetooth, release, example):
    assert "hatch_bluetooth" not in example and "hatch_bluetooth" not in release and "hatch_bluetooth" in bluetooth
    mode = bluetooth["hatch_bluetooth"]
    assert mode["name"] == "Hatch" and mode["id"] == "hatch_bt" and mode["timeout"] == "30min"
    # The player has the speaker mode as one more source of sound.
    assert "bluetooth_source" in entity(bluetooth, "media_player", id="player")["media_pipeline"]["sources"]
    assert "bluetooth_source" not in entity(release, "media_player", id="player")["media_pipeline"]["sources"]
    bottom = entity(bluetooth, "binary_sensor", id="btn_bottom")
    # Three quick presses (a hold of three seconds is travel mode's), never a hold; the lock stops the switch.
    presses = [click for click in bottom["on_multi_click"] if "switch_mode(true)" in lambdas(click)]
    assert len(presses) == 1
    downs = [step for step in presses[0]["timing"] if step["state"] is True]
    assert [(step["min_length"], step["max_length"]) for step in downs] == [("0ms", "600ms")] * 3
    way = lambdas(presses[0])
    assert way.index("if (id(hatch_controller).get_child_lock()) return;") < way.index("id(hatch_bt).switch_mode(true);")
    # Leaving by the button: the start that follows takes the travel-mode hold at once (no three minutes' wait).
    assert way.index("if (id(hatch_bt).is_bluetooth()) id(hatch_web_page).no_wait_at_next_start();") < way.index("id(hatch_bt).switch_mode(true);")
    # While the speaker has the radio: the page leaves the Wi-Fi alone, a firmware on trial waits, the nightly update
    # does not look.
    boot = lambdas(bluetooth["esphome"]["on_boot"])
    assert "if (id(hatch_bt).is_bluetooth()) {" in boot
    assert "id(hatch_web_page).set_radio_taken(true);" in boot
    assert "id(sendspin_hub).set_enabled(false);" in boot
    assert "if (id(hatch_bt).is_bluetooth()) id(firmware_update).pause_for_speaker();" in boot
    assert mode["buffer_size"] == 131072
    assert "hatch_stream" in release and "hatch_stream" in bluetooth
    everything = lambdas(bluetooth)
    assert "set_network_held(id(hatch_web_page).travel() || id(hatch_web_page).radio_taken())" in everything
    assert "id(hatch_web_page).travel() || id(hatch_web_page).radio_taken()) return;" in everything
