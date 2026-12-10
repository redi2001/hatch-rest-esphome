"""Step 6: finding the set-up Hatch on the home Wi-Fi. The resolver and the Hatch's answers are stand-ins."""
import http.client
import http.server
import threading
import unittest
from unittest.mock import patch

import server
from server import Dashboard, Handler

NAME = "hatch-16e534"


def state(**extra):
    """What a set-up Hatch on its home Wi-Fi answers at /api/state (the fields step 6 reads)."""
    return {"name": "Hatch 16e534", "label": "Nursery", "fw": "2026.12.20", "setup": False, "has_wifi": True,
            "up": 42, "wifi": {"ssid": "Home Wi-Fi", "ip": "192.168.1.23", "rssi": -50}, **extra}


class Identify(unittest.TestCase):
    def test_this_hatch_on_the_home_wifi(self):
        self.assertEqual(server.hatch_on_wifi(NAME, state(), "192.168.1.23"), {
            "name": NAME, "address": "192.168.1.23", "fw": "2026.12.20", "label": "Nursery",
            "url": "http://hatch-16e534.local/", "ip_url": "http://192.168.1.23/"})

    def test_not_this_hatch_or_not_yet_on_the_home_wifi(self):
        cases = {
            "another Hatch": state(name="Hatch 16e535"),
            "its set-up Wi-Fi": state(setup=True),
            "no firmware version": {k: v for k, v in state().items() if k != "fw"},
            "no name": {k: v for k, v in state().items() if k != "name"},
            "not JSON from a Hatch": None,
            "a list": [],
        }
        for case, answer in cases.items():
            with self.subTest(case):
                self.assertIsNone(server.hatch_on_wifi(NAME, answer, "192.168.1.23"))

    def test_the_address_it_reports_wins_over_the_one_asked_only_when_it_is_a_home_address(self):
        self.assertEqual(server.hatch_on_wifi(NAME, state(wifi={"ip": "11.22.33.44"}), "192.168.1.23")["address"],
                         "192.168.1.23")
        self.assertEqual(server.hatch_on_wifi(NAME, state(wifi={"ip": "10.0.0.9"}), "192.168.1.23")["address"],
                         "10.0.0.9")

    def test_names_are_tried_in_order_and_only_home_addresses_are_asked(self):
        asked = []
        resolved = {"hatch-16e534.local": [], NAME: ["127.0.0.1", "11.22.33.44", "169.254.1.1", "192.168.1.23"]}

        def fetch(address, host):
            asked.append((address, host))
            return state()
        with patch.object(server, "resolve_host", lambda host: resolved.get(host, [])), \
                patch.object(server, "fetch_state", fetch):
            found = server.find_hatch(NAME)
        self.assertEqual(asked, [("192.168.1.23", NAME)])
        self.assertEqual(found["address"], "192.168.1.23")

    def test_nothing_found(self):
        with patch.object(server, "resolve_host", lambda host: ["192.168.1.23"]), \
                patch.object(server, "fetch_state", lambda address, host: None):
            self.assertIsNone(server.find_hatch(NAME))

    def test_the_hatch_is_asked_under_the_name_it_answers_to(self):
        sent = {}

        class Connection:
            def __init__(self, address, port, timeout):
                sent.update(address=address, port=port, timeout=timeout)

            def request(self, method, path, headers):
                sent.update(method=method, path=path, host=headers["Host"])

            def getresponse(self):
                import io
                import json
                response = io.BytesIO(json.dumps(state()).encode())
                response.status = 200
                return response

            def close(self):
                pass
        with patch.object(http.client, "HTTPConnection", Connection):
            self.assertEqual(server.fetch_state("192.168.1.23", "hatch-16e534.local")["fw"], "2026.12.20")
        self.assertEqual(sent, {"address": "192.168.1.23", "port": 80, "timeout": server.FIND_HTTP_TIMEOUT,
                                "method": "GET", "path": "/api/state", "host": "hatch-16e534.local"})

    def test_a_name_that_does_not_resolve(self):
        with patch.object(server.socket, "getaddrinfo", side_effect=OSError("not found")):
            self.assertEqual(server.resolve_host("hatch-16e534.local"), [])


class Looking(unittest.TestCase):
    def setUp(self):
        self.app = Dashboard({}, "192.0.2.7", 8000)
        self.started = []
        patcher = patch.object(self.app, "_start_lookup", self.started.append)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_one_look_at_a_time_then_found_for_good(self):
        self.assertEqual(self.app.find(NAME), {"name": NAME, "state": "looking", "looks": 0, "hatch": None})
        self.app.find(NAME)
        self.assertEqual(len(self.started), 1, "no second look while one runs")
        with patch.object(server, "find_hatch", lambda name: None):
            self.app._lookup(self.started[0])
        self.app.find(NAME)
        self.assertEqual(len(self.started), 1, "the next look waits a few seconds")
        self.app.lookup["ended"] -= server.FIND_INTERVAL_SECONDS
        self.app.find(NAME)
        self.assertEqual(len(self.started), 2)
        with patch.object(server, "find_hatch", lambda name: server.hatch_on_wifi(name, state(), "192.168.1.23")):
            self.app._lookup(self.started[1])
        answer = self.app.find(NAME)
        self.assertEqual((answer["state"], answer["looks"], answer["hatch"]["address"]), ("found", 2, "192.168.1.23"))
        self.app.lookup["ended"] -= server.FIND_INTERVAL_SECONDS
        self.app.find(NAME)
        self.assertEqual(len(self.started), 2, "found: no more looks")
        self.assertIn("is on the home Wi-Fi at 192.168.1.23", self.app.events[-1]["message"])

    def test_a_look_that_fails_is_a_look_that_found_nothing(self):
        self.app.find(NAME)
        with patch.object(server, "find_hatch", side_effect=RuntimeError("resolver")):
            self.app._lookup(self.started[0])
        self.assertEqual((self.app.lookup["running"], self.app.lookup["looks"]), (False, 1))

    def test_another_name_starts_over(self):
        self.app.find(NAME)
        self.assertEqual(self.app.find("hatch-aaaaaa")["looks"], 0)
        self.assertEqual(len(self.started), 2)

    def test_only_setup_names(self):
        for name in ("", "hatch-16E534", "hatch-16e53", "example.com", "hatch-16e534.local", None, "192.168.1.23"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                self.app.find(name)
        self.assertEqual(self.started, [])


class Endpoint(unittest.TestCase):
    def setUp(self):
        self.app = Dashboard({}, "127.0.0.2", 0)
        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.httpd.app = self.app
        self.port = self.httpd.server_port
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.addCleanup(self.httpd.server_close)
        self.addCleanup(self.httpd.shutdown)
        patcher = patch.object(self.app, "_start_lookup", lambda record: None)
        patcher.start()
        self.addCleanup(patcher.stop)

    def get(self, path, **headers):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=3)
        connection.request("GET", path, headers={"Host": f"127.0.0.1:{self.port}", **headers})
        response = connection.getresponse()
        result = response.status, response.read()
        connection.close()
        return result

    def test_the_page_asks(self):
        import json
        status, body = self.get(f"/api/find?name={NAME}", **{"Sec-Fetch-Site": "same-origin"})
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(body)["state"], "looking")
        self.assertEqual(self.get("/api/find?name=example.com")[0], 400)
        self.assertEqual(self.get("/api/find")[0], 400)

    def test_nobody_else_asks(self):
        self.assertEqual(self.get(f"/api/find?name={NAME}", Host="attacker.example")[0], 403)
        self.assertEqual(self.get(f"/api/find?name={NAME}", Origin="http://attacker.example")[0], 403)
        self.assertEqual(self.get(f"/api/find?name={NAME}", **{"Sec-Fetch-Site": "cross-site"})[0], 403)
        self.assertEqual(self.app.lookup["name"], None, "no look was started")


if __name__ == "__main__":
    unittest.main()
