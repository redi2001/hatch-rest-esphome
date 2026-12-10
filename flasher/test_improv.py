import asyncio
import json
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import improv
from server import Dashboard


class Packets(unittest.TestCase):
    def test_wifi_settings_packet_matches_improv_framing(self):
        packet = improv.wifi_settings_packet("net", "pw12")
        self.assertEqual(packet[:2], bytes([0x01, 1 + 3 + 1 + 4]))
        self.assertEqual(packet[2:-1], b"\x03net\x04pw12")
        self.assertEqual(packet[-1], sum(packet[:-1]) & 0xFF)

    def test_limits(self):
        for ssid, pw in (("", "x"), ("a" * 33, "x"), ("ok", "p" * 65), ("nul\0", "x")):
            with self.subTest(ssid=ssid[:5]), self.assertRaises(improv.ImprovError):
                improv.wifi_settings_packet(ssid, pw)

    def test_rpc_result(self):
        url = b"http://192.0.2.4/x"
        body = bytes([len(url)]) + url
        packet = bytes([0x01, len(body)]) + body
        packet += bytes([sum(packet) & 0xFF])
        self.assertIsNone(improv.parse_rpc_result(packet[:5]))
        self.assertEqual(improv.parse_rpc_result(packet), ["http://192.0.2.4/x"])
        with self.assertRaises(improv.ImprovError):
            improv.parse_rpc_result(packet[:-1] + bytes([packet[-1] ^ 1]))


class Secrets(unittest.TestCase):
    def read(self, text):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "secrets.yaml"
            path.write_text(text, encoding="utf-8")
            return improv.read_secrets(path)

    def test_quoting_styles_and_comments(self):
        self.assertEqual(self.read('wifi_ssid: home # comment\nwifi_password: "a#b \\"q\\""\nother: 1\n'),
                         ("home", 'a#b "q"'))
        self.assertEqual(self.read("wifi_ssid: 'it''s'\nwifi_password: plain#notcomment\n"),
                         ("it's", "plain#notcomment"))

    def test_missing_key(self):
        with self.assertRaises(improv.ImprovError) as err:
            self.read("wifi_ssid: home\n")
        self.assertIn("wifi_password", str(err.exception))


class FakeImprovClient:
    """Simulates ESPHome esp32_improv with an authorizer button."""
    def __init__(self, device, timeout=None, joins=True):
        self.state, self.error, self.callbacks, self.writes = improv.STATE_AUTHORIZATION_REQUIRED, 0, {}, []
        self.joins = joins
        props = {improv.RPC_COMMAND: SimpleNamespace(properties=["write"])}
        self.services = SimpleNamespace(get_service=lambda u: object() if u == improv.SERVICE else None,
                                        get_characteristic=lambda u: props.get(u))
        self.mtu_size = 247
    async def __aenter__(self):
        return self
    async def __aexit__(self, *a):
        return False
    async def start_notify(self, uuid, cb):
        self.callbacks[uuid] = cb
    async def read_gatt_char(self, uuid):
        return bytes([self.state])
    def press_button(self):
        self.state = improv.STATE_AUTHORIZED
        self.callbacks[improv.STATE](None, bytes([self.state]))
    async def write_gatt_char(self, uuid, data, response=True):
        self.writes.append(bytes(data))
        async def later():
            await asyncio.sleep(0.05)
            if not self.joins:
                self.callbacks[improv.ERROR](None, bytes([3]))
                return
            self.state = improv.STATE_PROVISIONED
            self.callbacks[improv.STATE](None, bytes([self.state]))
            url = b"http://192.0.2.40"
            body = bytes([len(url)]) + url
            pkt = bytes([1, len(body)]) + body
            self.callbacks[improv.RPC_RESULT](None, pkt + bytes([sum(pkt) & 0xFF]))
        asyncio.get_running_loop().create_task(later())


class Provision(unittest.IsolatedAsyncioTestCase):
    async def run_flow(self, joins=True):
        client = FakeImprovClient(None, joins=joins)
        logs = []
        async def find(address, timeout):
            return SimpleNamespace(address=address)
        async def press():
            await asyncio.sleep(0.1)
            client.press_button()
        with patch("improv.find_improv_device", find), patch("bleak.BleakClient", lambda d, timeout=None: client):
            asyncio.get_running_loop().create_task(press())
            urls = await improv.provision("AA:BB", "home-net", "s3cret-pass", logs.append)
        return client, logs, urls

    async def test_waits_for_button_then_sends_once(self):
        client, logs, urls = await self.run_flow()
        self.assertEqual(urls, ["http://192.0.2.40"])
        self.assertEqual(b"".join(client.writes), improv.wifi_settings_packet("home-net", "s3cret-pass"))
        self.assertTrue(any("CONNECT button" in m for m in logs))
        self.assertNotIn("s3cret-pass", json.dumps(logs))

    async def test_join_failure_is_reported_without_credentials(self):
        with self.assertRaises(improv.ImprovError) as err:
            await self.run_flow(joins=False)
        self.assertIn("could not join", str(err.exception))
        self.assertNotIn("s3cret-pass", str(err.exception))


class DashboardAutoWifi(unittest.IsolatedAsyncioTestCase):
    async def test_credentials_never_reach_status_or_events(self):
        app = Dashboard({}, "192.0.2.1", 8000, ("home-net", "s3cret-pass"))
        async def fake(address, ssid, password, log, on_state=None):
            log("Sending the Wi-Fi settings")
            on_state("provisioned")
            return ["http://192.0.2.40", "javascript:bad"]
        with patch("improv.provision", fake):
            await app.auto_wifi("AA:BB")
        status = json.dumps(app.status())
        self.assertNotIn("s3cret-pass", status)
        self.assertTrue(app.status()["auto_wifi"])
        self.assertEqual(app.status()["improv"]["urls"], ["http://192.0.2.40"])
        self.assertTrue(app.status()["improv"]["joined"])

    async def test_failure_becomes_plain_error(self):
        app = Dashboard({}, "192.0.2.1", 8000, ("home-net", "s3cret-pass"))
        async def fake(*a, **k):
            raise improv.ImprovError("Nobody authorized Wi-Fi setup with the CONNECT button in time; nothing sent")
        with patch("improv.provision", fake), self.assertRaises(ValueError) as err:
            await app.auto_wifi("AA:BB")
        self.assertIn("Automatic Wi-Fi setup failed", str(err.exception))
        self.assertNotIn("s3cret-pass", str(err.exception))


if __name__ == "__main__":
    unittest.main()
