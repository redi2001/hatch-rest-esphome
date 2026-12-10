"""The firmware URL: how long it lives, who can fetch it, and what the dashboard answers to. No BLE, no device."""
import asyncio
import http.client
import http.server
import socket
import threading
import time
import types
import unittest
from unittest.mock import AsyncMock, patch

import server
from server import Dashboard, Handler, LanListener
from test_server import app as application
from test_wifi import FakeClient


class Clock:
    def __init__(self):
        self.now = 1000.0

    def __call__(self):
        return self.now


class UrlLifetime(unittest.TestCase):
    def setUp(self):
        self.clock = Clock()
        patcher = patch("server.time.monotonic", self.clock)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.app = Dashboard({}, "192.0.2.7", 8000)
        self.app.payloads["esphome"] = b"x" * 100
        self.app.lease = ("token", "esphome", self.clock.now + server.FIRMWARE_URL_SECONDS)

    def test_bytes_moving_keep_the_url_alive(self):
        token, _ = self.app.download_started()
        for _ in range(40):                                  # a download four times as long as the URL's first life
            self.clock.now += 30
            self.app.download_progress(token, 1)
            self.assertTrue(self.app.lease_live())
        self.clock.now += server.FIRMWARE_IDLE_SECONDS + 1    # and it does end once nothing moves
        self.assertFalse(self.app.lease_live())

    def test_an_interrupted_fetch_leaves_time_for_another(self):
        token, _ = self.app.download_started()
        self.app.download_finished(token, False)
        self.assertEqual(self.app.download_ended, "interrupted")
        self.clock.now += server.FIRMWARE_IDLE_SECONDS - 1
        self.assertTrue(self.app.lease_live())
        self.clock.now += 2
        self.assertFalse(self.app.lease_live())
        self.assertIsNone(self.app.download_started())

    def test_one_interrupted_of_two_fetches_changes_nothing(self):
        first, _ = self.app.download_started()
        self.app.download_started()
        deadline = self.app.lease[2]
        self.app.download_finished(first, False)
        self.assertEqual(self.app.lease[2], deadline)
        self.app.download_finished(first, True)
        self.assertEqual(self.app.download_ended, "complete")
        self.app.download_finished(first, False)             # a late failure never takes "complete" back
        self.assertEqual(self.app.download_ended, "complete")

    def test_a_complete_download_ends_the_url_after_a_short_grace(self):
        token, _ = self.app.download_started()
        self.app.download_finished(token, True)
        self.clock.now += server.FIRMWARE_DONE_SECONDS - 1
        self.assertIsNotNone(self.app.download_started())
        self.clock.now += 2
        self.assertIsNone(self.app.download_started())


class FlashWait(unittest.IsolatedAsyncioTestCase):
    async def flash(self, script):
        """Run flash() with a fake unit; script(app, tick) plays the unit's HTTP fetches, one call per second waited."""
        app = Dashboard({}, "192.0.2.7", 8000)
        app.payloads["esphome"] = b"fake-firmware"
        app.device_info = {"address": "unit", "model": "RIOT Plus", "firmware": "7.1.650",
                           "hardware": "8.0.2", "protocol": "wsup", "supported": True}
        app.install = dict(address="unit", image="esphome", route="wsup", stage="connecting", answer=None,
                           time=None, cloud=False, outcome=None, error=None)
        client = FakeClient()
        client.read_gatt_char = AsyncMock(side_effect=lambda uuid: {
            "2a24": b"RIOT Plus", "2a26": b"7.1.650", "2a27": b"8.0.2"}[uuid[4:8]])
        ticks = []

        async def no_rejection(awaitable, seconds):
            awaitable.close()
            raise asyncio.TimeoutError

        async def sleeper(seconds):
            ticks.append(seconds)
            self.assertLess(len(ticks), 50, "the wait never ended")
            script(app, len(ticks))

        with patch.object(app, "check_advertise_address"), \
                patch.dict("sys.modules", {"bleak": types.SimpleNamespace(BleakClient=lambda *a, **kw: client)}), \
                patch("server.asyncio.wait_for", side_effect=no_rejection), patch("server.asyncio.sleep", sleeper):
            await app.flash({"address": "unit", "image": "esphome"})
        return app, ticks

    async def test_an_interrupted_first_fetch_does_not_end_the_wait(self):
        state = {}

        def script(app, tick):
            if tick == 1:
                state["token"], _ = app.download_started()
            elif tick == 2:
                app.download_finished(state["token"], False)
            elif tick == 4:                                   # the unit fetches again
                app.download_started()
            elif tick == 6:
                app.download_finished(state["token"], True)

        app, ticks = await self.flash(script)
        # Six seconds listening while it fetched, then one wait for it to restart, measured from the last byte.
        self.assertEqual(len(ticks), 7)
        self.assertEqual(ticks[:6], [1] * 6)
        self.assertGreater(ticks[6], server.INSTALL_SETTLE_SECONDS - 5)
        self.assertLessEqual(ticks[6], server.INSTALL_SETTLE_SECONDS)
        self.assertEqual(app.operation, "Installed; the Hatch is restarting")
        self.assertEqual((app.install["stage"], app.install["outcome"]), ("downloaded", "installed"))
        self.assertTrue(app.lease_live())                     # the short grace after a complete download

    async def test_leaving_bluetooth_never_hangs(self):
        """It restarts on its new firmware and is gone: Windows can wait a long time to disconnect from it."""
        client = FakeClient()

        async def hangs(*exc):
            await asyncio.Event().wait()                      # never returns
        client.__aexit__ = hangs
        with patch.object(server, "BLE_LEAVE_SECONDS", 0.05):
            self.assertFalse(await asyncio.wait_for(server.ble_session(client).__aexit__(None, None, None), 2))

        async def fails(*exc):
            raise OSError("device is gone")
        client.__aexit__ = fails
        self.assertFalse(await server.ble_session(client).__aexit__(None, None, None))

    async def test_listening_ends_when_the_download_is_complete(self):
        def script(app, tick):
            if tick == 1:
                token, _ = app.download_started()
                app.download_finished(token, True)

        app, ticks = await self.flash(script)
        self.assertEqual(app.install["outcome"], "installed")
        self.assertEqual(len(ticks), 2)                       # one second listening, then the wait to restart

    async def test_no_fetch_at_all_ends_as_not_completed_and_clears_the_url(self):
        def script(app, tick):
            if tick == 3:
                app.lease = (app.lease[0], app.lease[1], 0)   # the deadline passes

        app, ticks = await self.flash(script)
        self.assertEqual(app.operation, "Download not completed")
        self.assertIsNone(app.lease)
        self.assertEqual((app.install["stage"], app.install["outcome"]), ("sent", "not_fetched"))


class Served(unittest.TestCase):
    """Real sockets on loopback: 127.0.0.1 is the dashboard, 127.0.0.2 stands in for the advertised address."""
    def setUp(self):
        self.app = Dashboard({}, "127.0.0.2", 0)
        self.main = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.main.app = self.app
        self.port = self.main.server_port
        self.app.port = self.port
        threading.Thread(target=self.main.serve_forever, daemon=True).start()
        self.addCleanup(self.main.server_close)
        self.addCleanup(self.main.shutdown)
        self.image = bytes(application()) * 500
        self.app.payloads["esphome"] = self.image

    def get(self, path, host=None, address="127.0.0.1"):
        connection = http.client.HTTPConnection(address, self.port, timeout=3)
        connection.request("GET", path, headers={"Host": host or f"127.0.0.1:{self.port}"})
        response = connection.getresponse()
        result = response.status, response.read(), response.getheader("Location")
        connection.close()
        return result

    def test_dashboard_and_status_answer_only_to_their_own_name(self):
        self.assertEqual(self.get("/api/status")[0], 200)
        self.assertEqual(self.get("/")[0], 200)
        for host in ("attacker.example", f"attacker.example:{self.port}", "127.0.0.1", f"localhost:{self.port}"):
            with self.subTest(host=host):
                self.assertEqual(self.get("/api/status", host=host)[0], 403)
        status, _, location = self.get("/", host=f"localhost:{self.port}")
        self.assertEqual((status, location), (307, f"http://127.0.0.1:{self.port}/"))
        self.assertEqual(self.get("/", host="attacker.example")[0], 403)

    def test_the_advertised_address_serves_the_firmware_only_while_its_url_lives(self):
        try:
            with socket.socket() as probe:
                probe.bind(("127.0.0.2", 0))
        except OSError:
            self.skipTest("this system has no second loopback address")
        lan = LanListener(self.app, "127.0.0.2", self.port)
        with self.assertRaises(OSError):                      # nothing listens there before an install
            self.get("/fw/token.bin", address="127.0.0.2")
        self.app.lease = ("token", "esphome", time.monotonic() + 60)
        lan.open()
        lan.open()                                            # a second install while it is open: no second bind
        self.assertEqual(self.get("/fw/wrong.bin", address="127.0.0.2")[0], 404)
        self.assertEqual(self.get("/api/status", address="127.0.0.2")[0], 403)
        self.assertEqual(self.get("/", address="127.0.0.2")[0], 403)
        status, body, _ = self.get("/fw/token.bin", address="127.0.0.2", host=f"127.0.0.2:{self.port}")
        self.assertEqual((status, body), (200, self.image))
        self.assertEqual(self.app.download_ended, "complete")
        self.assertEqual(self.app.transfer["sent"], len(self.image))
        self.assertLessEqual(self.app.lease[2], time.monotonic() + server.FIRMWARE_DONE_SECONDS)
        self.app.lease = None                                 # the grace over
        deadline = time.monotonic() + 5
        while lan.server is not None and time.monotonic() < deadline:
            time.sleep(0.1)
        self.assertIsNone(lan.server)
        with self.assertRaises(OSError):
            self.get("/fw/token.bin", address="127.0.0.2")
        self.assertEqual(self.get("/fw/token.bin")[0], 404)

    def test_an_address_this_computer_does_not_have_is_a_clear_error(self):
        lan = LanListener(self.app, "192.0.2.99", self.port)
        with self.assertRaisesRegex(ValueError, "--advertise"):
            lan.open()
        self.assertIsNone(lan.server)


class Limits(unittest.TestCase):
    def test_an_image_larger_than_a_slot_is_refused_with_the_reason(self):
        app = Dashboard({}, "192.0.2.7", 8000)
        self.assertEqual(server.MAX_IMAGE_BYTES, 0x300000 - 0x10000)
        with self.assertRaisesRegex(ValueError, "firmware slot"):
            app.load_esphome(bytes(server.MAX_IMAGE_BYTES + 1))
        self.assertEqual(app.payloads, {})

    def test_bad_arguments_end_with_a_message_not_a_traceback(self):
        import contextlib
        import io
        for value in ("not-an-address", "192.168.1", "0.0.0.0"):
            with self.subTest(value=value), patch("sys.argv", ["server.py", "--advertise", value]), \
                    contextlib.redirect_stderr(io.StringIO()) as err, self.assertRaises(SystemExit) as stop:
                server.main()
            self.assertEqual(stop.exception.code, 2)
            self.assertIn("--advertise", err.getvalue())


if __name__ == "__main__":
    unittest.main()
