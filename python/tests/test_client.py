import io
import json
import unittest
from unittest.mock import patch

from onyx.client import OnyxClient


class ResponseContractTests(unittest.TestCase):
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
