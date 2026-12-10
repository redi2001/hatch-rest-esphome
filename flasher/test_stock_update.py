import unittest

import stock_update as s


class StockUpdateTest(unittest.TestCase):
    def test_address_follows_the_model(self):
        self.assertEqual(s.firmware_url("RIOT", "7.1.650"), "https://firmware.hatchbaby.com/prod/riot/riot_DFU_7_1_650.bin")
        self.assertEqual(s.firmware_url("RIOT Plus", "7.1.649"),
                         "https://firmware.hatchbaby.com/prod/riotPlus/riotPlus_DFU_7_1_649.bin")

    def test_only_known_models_and_plain_versions(self):
        for model, version in (("Rest", "7.1.650"), ("RIOT", "7.1"), ("RIOT", "7.1.x"), ("RIOT", "../650")):
            with self.assertRaises(ValueError):
                s.firmware_url(model, version)

    def test_request_is_the_stock_one(self):
        url = s.firmware_url("RIOT", "7.1.650")
        self.assertEqual(s.requested_firmware("7.1.650", url), {"state": {"rF": {"v": "7.1.650", "i": True, "u": url}}})
        with self.assertRaises(ValueError):
            s.requested_firmware("7.1.650", "https://x/" + "a" * 300)

    def test_the_flasher_and_this_script_build_one_request(self):
        import server
        self.assertIs(server.requested_firmware, s.requested_firmware)
        self.assertIs(server.JsonReplies, s.JsonReplies)

    def test_a_certificate_failure_is_never_retried_unchecked(self):
        import ssl
        import urllib.error
        from unittest.mock import patch
        calls = []

        def refuse(request, timeout, context):
            calls.append(context)
            raise urllib.error.URLError(ssl.SSLCertVerificationError(1, "unable to get local issuer certificate"))

        with patch("urllib.request.urlopen", refuse):
            size, note = s.published("https://firmware.hatchbaby.com/x.bin")
        self.assertIsNone(size)
        self.assertEqual(calls, [None])                       # one try, with this computer's normal checking
        self.assertIn("--skip-certificate-check", note)

        class Answer:
            headers = {"Content-Length": "42"}
            def __enter__(self): return self
            def __exit__(self, *a): return False

        def answer(request, timeout, context):
            calls.append(context)
            return Answer()

        with patch("urllib.request.urlopen", answer):
            size, note = s.published("https://firmware.hatchbaby.com/x.bin", verify=False)
        self.assertEqual(size, 42)
        self.assertEqual(calls[-1].verify_mode, ssl.CERT_NONE)
        self.assertIn("NOT CHECKED", note)

    def test_only_forward(self):
        self.assertTrue(s.newer("7.1.650", "7.1.345"))
        self.assertFalse(s.newer("7.1.650", "7.1.650"))
        self.assertFalse(s.newer("7.1.99", "7.1.345"))


if __name__ == "__main__":
    unittest.main()
