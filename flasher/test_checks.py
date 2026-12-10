"""Step 1's own checks: Bluetooth (mocked: no adapter is touched) and the advertised address. No device."""
import enum
import http.client
import http.server
import socket
import sys
import threading
import time
import types
import unittest
from unittest.mock import patch

import server
from server import Dashboard, Handler, address_check


class Reason(enum.Enum):          # bleak 2's BleakBluetoothNotAvailableReason, by name
    NO_BLUETOOTH = 1
    POWERED_OFF = 2


class NotAvailable(Exception):
    def __init__(self, msg, reason):
        super().__init__(msg, reason)
        self.reason = reason


def fake_bleak(start_error=None, hang=False):
    calls = []

    class Scanner:
        async def start(self):
            calls.append("start")
            if start_error:
                raise start_error
            if hang:
                import asyncio
                await asyncio.sleep(60)

        async def stop(self):
            calls.append("stop")
    return types.SimpleNamespace(BleakScanner=Scanner), calls


def finished(app, seconds=5):
    deadline = time.monotonic() + seconds
    while app.status()["checks"]["running"] and time.monotonic() < deadline:
        time.sleep(0.02)
    return app.status()["checks"]


class Bluetooth(unittest.TestCase):
    def setUp(self):
        for name, value in (("BLUETOOTH_CHECK_SECONDS", 0.01), ("BLUETOOTH_CHECK_TIMEOUT", 0.5)):
            patcher = patch.object(server, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        patcher = patch.object(server, "address_check", lambda *a: dict(state="ok", address=a[0], text=""))
        patcher.start()
        self.addCleanup(patcher.stop)
        self.app = Dashboard({}, "192.0.2.7", 8000)

    def check(self, bleak, platform="win32"):
        with patch.dict(sys.modules, {"bleak": bleak}), patch.object(server.sys, "platform", platform):
            self.app.run_checks()
            return finished(self.app)["bluetooth"]

    def test_unchecked_until_asked(self):
        self.assertEqual(self.app.status()["checks"]["bluetooth"]["state"], "unchecked")

    def test_an_adapter_that_is_on(self):
        bleak, calls = fake_bleak()
        self.assertEqual(self.check(bleak), dict(state="ok", text="", earlier=False))
        self.assertEqual(calls, ["start", "stop"])

    def test_no_adapter(self):
        for error in (NotAvailable("no radio", Reason.NO_BLUETOOTH), Exception("No Bluetooth adapters found.")):
            with self.subTest(error=str(error)):
                result = self.check(fake_bleak(error)[0])
                self.assertEqual((result["state"], result["text"]), ("problem", "No Bluetooth adapter found."))

    def test_adapter_off(self):
        result = self.check(fake_bleak(NotAvailable("off", Reason.POWERED_OFF))[0])
        self.assertEqual((result["state"], result["text"]),
                         ("problem", "Bluetooth is off: turn it on in Windows Settings, Bluetooth."))
        result = self.check(fake_bleak(Exception("Bluetooth device is turned off"))[0], platform="darwin")
        self.assertEqual(result["text"], "Bluetooth is off: turn it on in System Settings, Bluetooth.")

    def test_no_answer_and_no_bleak(self):
        self.assertRegex(self.check(fake_bleak(hang=True)[0])["text"], "^Bluetooth did not answer")
        self.assertRegex(self.check(None)["text"], "bleak.*not installed")

    def test_not_while_a_scan_or_install_runs(self):
        bleak, calls = fake_bleak()
        self.check(bleak)
        self.app.busy = True
        result = self.check(fake_bleak(Exception("No Bluetooth adapters found."))[0])
        self.assertEqual(result, dict(state="ok", text="", earlier=True))
        self.app.busy = False
        self.app.lease = ("token", "esphome", time.monotonic() + 60)
        self.assertTrue(self.check(bleak)["earlier"])
        self.assertEqual(calls, ["start", "stop"])

    def test_a_scan_waits_for_a_running_check(self):
        self.app._bluetooth_idle.clear()
        order = []

        async def scan():
            order.append("scan")
        self.app.scan = scan
        self.app.start("scan", {})
        time.sleep(0.1)
        self.assertEqual(order, [])
        self.app._bluetooth_idle.set()
        deadline = time.monotonic() + 2
        while not order and time.monotonic() < deadline:
            time.sleep(0.02)
        self.assertEqual(order, ["scan"])


class Address(unittest.TestCase):
    def test_loopback_and_link_local(self):
        for address in ("127.0.0.1", "169.254.10.20"):
            with self.subTest(address=address):
                result = address_check(address, 8000)
                self.assertEqual(result["state"], "problem")
                self.assertIn("cannot be reached by the Hatch", result["text"])
                self.assertIn("flash-hatch.cmd", result["text"])

    def test_an_address_this_computer_does_not_have(self):   # a real bind: TEST-NET is on no interface
        result = address_check("192.0.2.99", 8000)
        self.assertEqual(result["state"], "problem")
        self.assertIn("192.0.2.99 is not an address of this computer", result["text"])

    def fake_socket(self, refuse):
        class Fake:
            def __init__(self, *a): pass
            def __enter__(self): return self
            def __exit__(self, *a): return False
            def setsockopt(self, *a): pass
            def bind(self, where):
                if refuse(where):
                    raise OSError(99, "Cannot assign requested address")
        return patch.object(server.socket, "socket", Fake)

    def test_an_address_on_an_interface(self):
        with self.fake_socket(lambda where: False):
            self.assertEqual(address_check("192.168.1.23", 8000), dict(state="ok", address="192.168.1.23", text=""))

    def test_the_port_taken_by_another_program(self):
        with self.fake_socket(lambda where: where[1] == 8000):
            result = address_check("192.168.1.23", 8000)
        self.assertEqual(result["state"], "problem")
        self.assertIn("Port 8000 on 192.168.1.23 is in use", result["text"])

    def test_an_open_firmware_listener_counts_as_fine(self):
        with self.fake_socket(lambda where: True):
            self.assertEqual(address_check("192.168.1.23", 8000, listening=True)["state"], "ok")


class Endpoint(unittest.TestCase):
    def test_post_starts_the_checks_and_status_carries_them(self):
        app = Dashboard({}, "127.0.0.1", 0)
        main = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        main.app = app
        threading.Thread(target=main.serve_forever, daemon=True).start()
        self.addCleanup(main.server_close)
        self.addCleanup(main.shutdown)
        port = main.server_port
        bleak, _ = fake_bleak()
        with patch.dict(sys.modules, {"bleak": bleak}), patch.object(server, "BLUETOOTH_CHECK_SECONDS", 0.01):
            connection = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
            connection.request("POST", "/api/checks", body=b"{}", headers={
                "Host": f"127.0.0.1:{port}", "Origin": f"http://127.0.0.1:{port}", "Content-Type": "application/json"})
            self.assertEqual(connection.getresponse().status, 202)
            connection.close()
            checks = finished(app)
        self.assertEqual(checks["bluetooth"]["state"], "ok")
        self.assertEqual(checks["address"]["state"], "problem")      # 127.0.0.1: the Hatch cannot reach it
        connection = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
        connection.request("POST", "/api/checks", body=b"{}", headers={"Host": f"127.0.0.1:{port}"})
        self.assertEqual(connection.getresponse().status, 403, "no Origin: refused like every other POST")


if __name__ == "__main__":
    unittest.main()
