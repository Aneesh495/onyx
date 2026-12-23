import io
import json
import unittest
from unittest.mock import patch

from onyx.client import OnyxClient


class ResponseContractTests(unittest.TestCase):
    def test_request_authority_for_ipv6_and_named_hosts(self):
        for host, authority in (("::1", "[::1]"), ("[::1]", "[::1]"),
                                ("127.0.0.1", "127.0.0.1"), ("localhost", "localhost")):
            with self.subTest(host=host):
                client = OnyxClient(host=host, port=8123)
                with patch("onyx.client.urllib.request.urlopen", return_value=io.BytesIO(b"{}")) as request:
                    self.assertEqual(client.query("SELECT 1"), {})
                self.assertEqual(request.call_args.args[0].full_url,
                                 f"http://{authority}:8123/query")

    def test_query_and_metrics_keep_dictionary_contract(self):
        client = OnyxClient()
        for call, args in ((client.query, ("SELECT 1",)), (client.get_metrics, ())):
            for payload in (b"null", b"[]", b"<html>not ready</html>", b"\xff"):
                with self.subTest(call=call.__name__, payload=payload):
                    with patch("onyx.client.urllib.request.urlopen", return_value=io.BytesIO(payload)):
                        result = call(*args)
                    self.assertEqual(result["status"], "Error")
                    self.assertIn("JSON object", result["message"])
            with patch("onyx.client.urllib.request.urlopen", return_value=io.BytesIO(json.dumps({"rows": 1}).encode())):
                self.assertEqual(call(*args), {"rows": 1})

    def test_table_catalog_keeps_list_of_dictionaries_contract(self):
        client = OnyxClient()
        for payload in (b"null", b'{"tables":null}', b'{"tables":[1]}', b"invalid"):
            with self.subTest(payload=payload):
                with patch("onyx.client.urllib.request.urlopen", return_value=io.BytesIO(payload)):
                    self.assertEqual(client.list_tables(), [])
        with patch("onyx.client.urllib.request.urlopen", return_value=io.BytesIO(b'{"tables":[{"name":"telemetry"}]}')):
            self.assertEqual(client.list_tables(), [{"name": "telemetry"}])

    def test_reject_nonfinite_and_ambiguous_response_json(self):
        client = OnyxClient()
        invalid = (b'{"rows":[NaN]}', b'{"rows":[Infinity]}',
                   b'{"rows":[-Infinity]}', b'{"rows":[1e309]}',
                   b'{"rows":1,"rows":2}', b'{"rows":[{"x":1,"x":2}]}')
        for payload in invalid:
            for call, args in ((client.query, ("SELECT 1",)), (client.get_metrics, ())):
                with self.subTest(call=call.__name__, payload=payload):
                    with patch("onyx.client.urllib.request.urlopen", return_value=io.BytesIO(payload)):
                        result = call(*args)
                    self.assertEqual(result["status"], "Error")
                    self.assertIn("JSON object", result["message"])
        with patch("onyx.client.urllib.request.urlopen",
                   return_value=io.BytesIO(b'{"tables":[{"name":"t","size":NaN}]}')):
            self.assertEqual(client.list_tables(), [])
        with patch("onyx.client.urllib.request.urlopen",
                   return_value=io.BytesIO(b'{"rows":[1e-10,3.5,2]}')):
            self.assertEqual(client.query("SELECT 1"), {"rows": [1e-10, 3.5, 2]})
