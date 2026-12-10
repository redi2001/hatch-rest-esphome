"""Bluetooth-speaker mode: the choice of mode at start is plain logic and runs on the host. The Bluetooth stack itself
needs the device."""
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_bluetooth_mode_is_for_one_start_only(tmp_path):
    compiler = shutil.which("c++")
    assert compiler, "a host C++ compiler is required"
    exe = tmp_path / "mode_test"
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "esphome/components/hatch_bluetooth"),
                    str(ROOT / "tests/host/hatch_bluetooth/mode_test.cpp"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


def test_normal_mode_gives_bluetooth_its_memory_back_and_wifi_stays_off_in_bluetooth_mode():
    """Two lines the safety of the design rests on are in the firmware source."""
    src = (ROOT / "esphome/components/hatch_bluetooth/hatch_bluetooth.cpp").read_text()
    setup = src[src.index("void HatchBluetooth::setup()"):src.index("bool HatchBluetooth::start_bluetooth_()")]
    # The note is read (and used up) before anything else is decided.
    assert setup.index("take(rtc_mode_note") < setup.index("esp_bt_mem_release")
    normal = setup[setup.index("if (this->mode_ == Mode::NORMAL)"):setup.index("set_enable_on_boot(false)")]
    assert "esp_bt_mem_release(ESP_BT_MODE_BTDM)" in normal and "return;" in normal
    assert "start_bluetooth_()" not in normal
    assert "RTC_NOINIT_ATTR ModeNote rtc_mode_note" in src


def test_the_bluetooth_package_fits_the_example_config():
    """hatch-plus-bluetooth.yaml is a package on top of the example: what it extends and uses must be there, the
    example itself stays without Bluetooth, and the lock stops the mode switch."""
    package = (ROOT / "esphome/hatch-plus-bluetooth.yaml").read_text()
    example = (ROOT / "esphome/hatch-plus-example.yaml").read_text()
    assert "hatch_bluetooth" not in example
    for extended in ("player", "btn_bottom"):
        assert f"id: !extend {extended}\n" in package and f"  id: {extended}\n" in example
    for used in ("clock_display", "hatch_controller"):
        assert f"id({used})" in package and f"id: {used}\n" in example
    body = "\n".join(line for line in package.splitlines() if not line.startswith("#"))
    assert "if (!id(hatch_controller).get_child_lock()) id(hatch_bt).switch_mode();" in body
    # Three quick presses (a hold of three seconds is travel mode's), and never a hold.
    assert body.count("ON for at most 0.6s") == 3 and "ON for at least" not in body and "- bluetooth_source" in body
    assert "name: ${bluetooth_name}" in body and "bluetooth_name: Hatch" in body
    assert "timeout: ${bluetooth_timeout}" in body
    assert "sram1_as_iram" not in body and "allow_nvm_programming" not in body


def test_bluetooth_mode_keeps_everything_else_off_the_radio():
    """While the Bluetooth speaker has the radio, the page component leaves the Wi-Fi alone (travel mode's looks for
    home, its page network, the set-up network), a firmware on trial waits, and the nightly update does not look."""
    web = ROOT / "esphome/components/hatch_web"
    assert "void set_radio_taken(bool taken)" in (web / "hatch_web.h").read_text()
    setup = (web / "hatch_web_setup.cpp").read_text()
    opener = setup[setup.index("void HatchWeb::open_setup() {"):]
    assert opener.index("if (this->radio_taken_) return;") < opener.index("wifi::global_wifi_component")
    travel = (web / "hatch_web_travel.cpp").read_text()
    loop = travel[travel.index("void HatchWeb::travel_loop_() {"):travel.index("static void drop_home_look()")]
    assert loop.index("this->radio_taken_) return;") < loop.index("this->travel_.button(")
    assert loop.index("this->radio_taken_) return;") < loop.index("radio_scan::start(")
    package = (ROOT / "esphome/hatch-plus-bluetooth.yaml").read_text()
    assert "if (id(hatch_bt).is_bluetooth()) id(hatch_web_page).set_radio_taken(true);" in package
    release = (ROOT / "esphome/hatch-release.yaml").read_text()
    assert "set_network_held(id(hatch_web_page).travel() || id(hatch_web_page).radio_taken())" in release
    assert "id(hatch_web_page).travel() || id(hatch_web_page).radio_taken()) return;" in release
    build = (ROOT / "esphome/hatch-release-bluetooth.yaml").read_text()
    assert "hatch: !include hatch-release.yaml" in build and "bluetooth: !include hatch-plus-bluetooth.yaml" in build
