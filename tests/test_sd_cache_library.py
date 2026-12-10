"""Compile and run the stock-sound library pager against a fixture card layout."""
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_local_library(tmp_path):
    host = ROOT / "tests/host/sd_cache"
    component = ROOT / "esphome/components/sd_cache"
    executable = tmp_path / "library_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host), "-I", str(component), str(host / "library_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)


def test_a_file_onto_the_card(tmp_path):
    """library_fetch.h: the copying code itself, against a folder here and a pretend web address."""
    host = ROOT / "tests/host/sd_cache"
    component = ROOT / "esphome/components/sd_cache"
    executable = tmp_path / "fetch_test"
    card = tmp_path / "card"
    card.mkdir()
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", str(host), "-I", str(component), str(host / "fetch_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable), str(card)], check=True)


def test_my_recordings(tmp_path):
    """recordings.h: names, the upload from its first piece to the file in place, deleting and renaming."""
    host = ROOT / "tests/host/sd_cache"
    component = ROOT / "esphome/components/sd_cache"
    executable = tmp_path / "recordings_test"
    card = tmp_path / "card"
    card.mkdir()
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
        "-I", str(host), "-I", str(component), str(host / "recordings_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable), str(card)], check=True)


def test_a_recording_in_pieces(tmp_path):
    """recording_pieces.h: bounded base64, the checksum, and a transfer in pieces into the page's own upload."""
    host = ROOT / "tests/host/sd_cache"
    component = ROOT / "esphome/components/sd_cache"
    executable = tmp_path / "pieces_test"
    card = tmp_path / "card"
    card.mkdir()
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
        "-I", str(host), "-I", str(component), str(host / "pieces_test.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable), str(card)], check=True)


def test_a_folder_is_read_once_and_pages_are_the_same(tmp_path):
    """library_index.h: listing a folder from what was read once gives, page for page, what reading the card for
    every page gives; it is read again only after a file was added, removed or renamed."""
    host = ROOT / "tests/host/sd_cache"
    component = ROOT / "esphome/components/sd_cache"
    executable = tmp_path / "library_index_test"
    subprocess.run([
        shutil.which("c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
        "-I", str(host), "-I", str(component), str(host / "library_index_test.cpp"),
        "-o", str(executable),
    ], check=True)
    assert "library index ok" in subprocess.run([str(executable), str(tmp_path)], check=True, capture_output=True, text=True).stdout
