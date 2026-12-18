import json
import urllib.request
import urllib.error
from typing import Dict, Any, List

def _read_object(response) -> Dict[str, Any]:
    try:
        data = json.loads(response.read().decode("utf-8"))
    except (UnicodeError, ValueError) as exc:
        raise ValueError("Expected a JSON object from Onyx") from exc
    if not isinstance(data, dict):
        raise ValueError("Expected a JSON object from Onyx")
    return data


class OnyxClient:
    """
    Client for interacting with the Onyx GPU query engine server.
    """

    def __init__(self, host: str = "127.0.0.1", port: int = 8080):
        authority = f"[{host}]" if ":" in host and not host.startswith("[") else host
        self.base_url = f"http://{authority}:{port}"

    def query(self, sql: str) -> Dict[str, Any]:
        """
        Execute a SQL query against the Onyx GPU query engine.
        """
        url = f"{self.base_url}/query"
        payload = json.dumps({"query": sql}).encode("utf-8")
        req = urllib.request.Request(
            url, data=payload, headers={"Content-Type": "application/json"}
        )
        try:
            with urllib.request.urlopen(req) as response:
                return _read_object(response)
        except (urllib.error.URLError, ValueError) as e:
            return {"status": "Error", "message": str(e)}

    def get_metrics(self) -> Dict[str, Any]:
        """
        Fetch real-time GPU memory and execution engine telemetry.
        """
        url = f"{self.base_url}/metrics"
        try:
            with urllib.request.urlopen(url) as response:
                return _read_object(response)
        except (urllib.error.URLError, ValueError) as e:
            return {"status": "Error", "message": str(e)}

    def list_tables(self) -> List[Dict[str, Any]]:
        """
        Fetch catalog tables currently in memory.
        """
        url = f"{self.base_url}/tables"
        try:
            with urllib.request.urlopen(url) as response:
                tables = _read_object(response).get("tables", [])
                if isinstance(tables, list) and all(isinstance(item, dict) for item in tables):
                    return tables
                return []
        except (urllib.error.URLError, ValueError):
            return []
