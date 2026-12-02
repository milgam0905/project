"""Receiver startup/reuse checks; never opens the user's browser."""

import errno
import json
import threading
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from test_server import ROOT, server


class StartupTests(unittest.TestCase):
    def setUp(self):
        self.receiver = server.Server(("127.0.0.1", 0), server.Store())
        port = self.receiver.server_address[1]
        self.settings = patch.multiple(server, PORT=port, URL=f"http://127.0.0.1:{port}")
        self.settings.start()
        self.worker = threading.Thread(target=self.receiver.serve_forever, daemon=True)
        self.worker.start()

    def tearDown(self):
        self.receiver.shutdown()
        self.worker.join(timeout=3)
        self.receiver.server_close()
        self.settings.stop()

    def test_health_and_host_validation(self):
        self.assertTrue(server.receiver_ready())
        with urlopen(server.URL + "/api/health", timeout=1) as response:
            self.assertEqual(json.load(response), {"schema": "world-monitor.health.v1", "ready": True})
        request = Request(server.URL + "/api/health", headers={"Host": "other.invalid"})
        with self.assertRaises(HTTPError) as denied:
            urlopen(request, timeout=1)
        self.assertEqual(denied.exception.code, 403)

    def test_arcana_snapshot_http_round_trip(self):
        data = json.loads((ROOT / "examples/village.json").read_bytes())
        data["entities"][0]["id"] = "arcana:belheim:resident:17"
        data["entities"][0]["target_id"] = "arcana:monster:42"
        request = Request(server.URL + "/api/snapshots", data=json.dumps(data).encode("utf-8"),
                          headers={"Content-Type": "application/json"}, method="POST")
        with urlopen(request, timeout=1) as response:
            self.assertEqual(response.status, 202)
        with urlopen(server.URL + "/api/state", timeout=1) as response:
            state = json.load(response)
        self.assertEqual(len(state["worlds"]), 1)
        self.assertEqual(state["worlds"][0]["snapshot"]["entities"][0]["id"],
                         "arcana:belheim:resident:17")

    def test_existing_receiver_is_reused_and_browser_opens_once(self):
        with patch.object(server, "Server") as create, \
             patch.object(server.webbrowser, "open", return_value=True) as browser:
            self.assertEqual(server.run(open_browser=True), 0)
            create.assert_not_called()
            browser.assert_called_once_with(server.URL, new=2)
        self.assertTrue(server.receiver_ready())

    def test_duplicate_bind_is_rejected(self):
        with self.assertRaises(OSError):
            server.Server(self.receiver.server_address, server.Store())

    def test_older_receiver_is_reused(self):
        original = server.Handler.do_GET

        def legacy_get(handler):
            if handler.path == "/api/health":
                return handler.error(404, "Not found")
            return original(handler)

        with patch.object(server.Handler, "do_GET", legacy_get):
            self.assertTrue(server.receiver_ready())

    def test_unrelated_response_is_not_ready(self):
        def other_service(handler):
            handler.respond(200, b'{"ready":true}')

        with patch.object(server.Handler, "do_GET", other_service):
            self.assertFalse(server.receiver_ready())

    def test_browser_failure_keeps_receiver_running(self):
        with patch.object(server.webbrowser, "open", side_effect=OSError("No browser")):
            self.assertEqual(server.run(open_browser=True), 0)
        self.assertTrue(server.receiver_ready())

    def test_occupied_port_does_not_open_unrelated_service(self):
        with patch.object(server, "receiver_ready", return_value=False), \
             patch.object(server, "Server", side_effect=OSError(errno.EADDRINUSE, "Port busy")), \
             patch.object(server.time, "monotonic", side_effect=[0, 4]), \
             patch.object(server.webbrowser, "open") as browser:
            self.assertEqual(server.run(open_browser=True), 1)
            browser.assert_not_called()

    def test_browser_waits_for_readiness(self):
        with patch.object(server, "receiver_ready", side_effect=[False, True]) as ready, \
             patch.object(server.time, "sleep"), \
             patch.object(server.webbrowser, "open", return_value=True) as browser:
            server.open_when_ready()
            self.assertEqual(ready.call_count, 2)
            browser.assert_called_once_with(server.URL, new=2)


if __name__ == "__main__":
    unittest.main()
