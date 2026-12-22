import unittest
from unittest.mock import patch
from onyx.streaming import OnyxStreamProducer

class TestOnyxStreaming(unittest.TestCase):
    def test_producer_initialization(self):
        producer = OnyxStreamProducer(host="127.0.0.1", port=9091)
        self.assertEqual(producer.host, "127.0.0.1")
        self.assertEqual(producer.port, 9091)
        self.assertIsNone(producer.sock)

    def test_disconnected_producer_cannot_silently_drop_a_record(self):
        producer = OnyxStreamProducer()
        with self.assertRaisesRegex(RuntimeError, "not connected"):
            producer.emit_event("ticks", {"count": 1})

    @patch("onyx.streaming.socket.create_connection")
    def test_failed_connect_leaves_producer_disconnected(self, connect):
        connect.side_effect = ConnectionRefusedError("no listener")
        producer = OnyxStreamProducer()
        with self.assertRaises(ConnectionRefusedError):
            producer.connect()
        self.assertIsNone(producer.sock)
        with self.assertRaisesRegex(RuntimeError, "not connected"):
            producer.emit_event("ticks", {"count": 1})

    @patch("onyx.streaming.socket.create_connection")
    def test_nonfinite_json_is_not_sent(self, connect):
        producer = OnyxStreamProducer()
        producer.connect()
        for number in (float("nan"), float("inf"), -float("inf")):
            with self.subTest(number=number), self.assertRaises(ValueError):
                producer.emit_event("ticks", {"nested": [number]})
        connect.return_value.sendall.assert_not_called()
        producer.emit_event("ticks", {"count": 1.5})
        connect.return_value.sendall.assert_called_once()

    @patch("onyx.streaming.socket.create_connection")
    def test_connected_producer_writes_and_close_rejects_new_records(self, connect):
        producer = OnyxStreamProducer()
        producer.connect()
        producer.emit_event("ticks", {"count": 1})
        connect.assert_called_once_with(("127.0.0.1", 9091))
        connect.return_value.sendall.assert_called_once_with(
            b'{"table": "ticks", "record": {"count": 1}}\n')
        producer.close()
        connect.return_value.close.assert_called_once()
        with self.assertRaisesRegex(RuntimeError, "not connected"):
            producer.emit_event("ticks", {"count": 2})


if __name__ == "__main__":
    unittest.main()
