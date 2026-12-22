import json
import socket
from typing import Dict, Any, Optional

class OnyxStreamProducer:
    """
    High-throughput socket-based streaming ingestion producer for Onyx.
    """

    def __init__(self, host: str = "127.0.0.1", port: int = 9091):
        self.host = host
        self.port = port
        self.sock: Optional[socket.socket] = None

    def connect(self) -> None:
        if self.sock is None:
            self.sock = socket.create_connection((self.host, self.port))

    def emit_event(self, table_name: str, record: Dict[str, Any]) -> None:
        if self.sock is None:
            raise RuntimeError("Onyx stream producer is not connected")
        payload = json.dumps({"table": table_name, "record": record}, allow_nan=False) + "\n"
        self.sock.sendall(payload.encode("utf-8"))

    def close(self) -> None:
        if self.sock:
            self.sock.close()
            self.sock = None
