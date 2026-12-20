import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "gen_telemetry.py"


class GenTelemetryArguments(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(SCRIPT), *args],
            cwd=ROOT,
            capture_output=True,
            text=True,
        )

    def test_help_prints_usage(self):
        result = self.run_tool("--help")
        self.assertEqual(result.returncode, 0)
        self.assertIn("usage:", result.stdout)
        self.assertNotIn("Traceback", result.stderr)

    def test_negative_count_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "neg.csv"
            result = self.run_tool("-5", str(out))
            self.assertEqual(result.returncode, 2)
            self.assertIn("zero or greater", result.stderr)
            self.assertFalse(out.exists())

    def test_non_integer_count_is_rejected(self):
        result = self.run_tool("abc", "/tmp/onyx-abc.csv")
        self.assertEqual(result.returncode, 2)
        self.assertNotIn("Traceback", result.stderr)

    def test_small_count_writes_rows(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "small.csv"
            result = self.run_tool("3", str(out))
            self.assertEqual(result.returncode, 0, result.stderr)
            lines = out.read_text().splitlines()
            self.assertEqual(len(lines), 4)
            self.assertEqual(lines[0], "device_id,latency_us,temperature,status,timestamp")


if __name__ == "__main__":
    unittest.main()
