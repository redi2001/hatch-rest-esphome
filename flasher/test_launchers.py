"""The Windows launchers cannot run here: these hold the few facts in them that other files depend on."""
from pathlib import Path
import importlib.util
import re
import unittest

HERE = Path(__file__).resolve().parent
WINDOWS = HERE / "windows"


def powershell_code(name):
    """The script without its comments (block comments and whole-line comments)."""
    text = re.sub(r"<#.*?#>", "", (WINDOWS / name).read_text(encoding="utf-8"), flags=re.S)
    return "\n".join(line for line in text.splitlines() if not line.lstrip().startswith("#"))


class Launchers(unittest.TestCase):
    def test_the_release_launcher_tests_a_dash_only_once_the_argument_is_known_set(self):
        # "%FIRST:~0,1%" is expanded while the line is read: combined with "if defined FIRST" it
        # mangles the line when the launcher is started with no argument (a double-click) and cmd
        # stops with "The syntax of the command is incorrect" before the server runs.
        text = (HERE.parent / "flash-hatch.cmd").read_text(encoding="utf-8")
        self.assertNotRegex(text, r"if defined \w+ if not \"%\w+:~")
        self.assertRegex(text, r"if not defined FIRST goto :?\w+")

    def test_the_release_launcher_sends_no_wifi(self):
        # The release image has no Improv: asking for it only adds a four-minute wait that ends in "not offered".
        self.assertNotIn("--wifi-secrets", (HERE.parent / "flash-hatch.cmd").read_text())

    def test_the_time_answer_and_the_hotspot_script_share_one_pid_file(self):
        spec = importlib.util.spec_from_file_location("time_responder", WINDOWS / "time_responder.py")
        responder = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(responder)
        self.assertEqual(responder.PID_FILE.parts[-2:], ("HatchFlasher", "time-responder.pid"))
        self.assertIn(r"Join-Path $env:LOCALAPPDATA 'HatchFlasher\time-responder.pid'", powershell_code("hotspot-flash.ps1"))

    def test_the_elevated_task_runs_and_reads_only_what_administrators_can_write(self):
        setup = powershell_code("hotspot-task-setup.ps1")
        self.assertIn("$AdminDir = Join-Path $env:ProgramData 'HatchHotspotFlash'", setup)
        self.assertIn("$Script = Join-Path $AdminDir 'hotspot-flash.ps1'", setup)
        self.assertIn("$Params = Join-Path $AdminDir 'hotspot-params.json'", setup)
        self.assertIn('-File `"$Script`" -FromTask', setup)
        # No grant to the signed-in account, and none beyond read for Users.
        self.assertNotIn("${userSid}:", setup)
        self.assertEqual(set(re.findall(r"S-1-5-32-545:(?:\(\w+\))*(\w+)", setup)), {"RX"})
        flash = powershell_code("hotspot-flash.ps1")
        self.assertIn("Get-Content -LiteralPath (Join-Path $AdminDir 'hotspot-params.json')", flash)
        self.assertIn("$StateFile = Join-Path $AdminDir 'hotspot-state.json'", flash)
        self.assertIn("if ($Root -ne $AdminDir) { throw", flash)

    def test_the_hosts_file_and_packet_monitor_are_not_cleared_wholesale(self):
        flash = powershell_code("hotspot-flash.ps1")
        self.assertNotRegex(flash, r"(Set|Add)-Content[^\n]*\$HostsFile")
        up = flash[flash.index("function Invoke-Up"):flash.index("function Invoke-Down")]
        self.assertNotIn("Invoke-Pktmon stop", up)
        down = flash[flash.index("function Invoke-Down"):flash.index("function Invoke-Check")]
        for line in down.splitlines():
            if "Invoke-Pktmon filter remove" in line:
                self.assertIn("if ($state.pktmonFilter)", line)
            if "Invoke-Pktmon stop" in line:
                self.assertGreater(down.index(line), down.index("if ($state.etl) {"))


if __name__ == "__main__":
    unittest.main()
