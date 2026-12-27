import json
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "portable"))
from stats import Library, Stats, quota

KEY = "00000000-0000-0000-0000-000000000001"


def usage(n, percent=4):
    return {"type": "token_count",
            "rate_limits": {"limit_id": "codex", "primary": {
                "window_minutes": 300, "used_percent": percent, "resets_at": 2000000000}},
            "info": {"total_token_usage": {"input_tokens": n - 5, "output_tokens": 5,
                                           "cached_input_tokens": 20, "total_tokens": n},
                     "last_token_usage": {"input_tokens": 50, "cached_input_tokens": 40}}}


def log(*events):
    return "".join(json.dumps({"timestamp": f"2026-01-01T12:00:{i:02}Z",
                               "type": "response_item" if p["type"].endswith("call") else "event_msg",
                               "payload": p}) + "\n" for i, p in enumerate(events))


class TestStats(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.path = self.home / "sessions/2026/01/01" / f"rollout-test-{KEY}.jsonl"
        self.path.parent.mkdir(parents=True)
        self.s = Stats()

    def test_partial_and_truncate(self):
        data = log(usage(100), {"type": "task_started"},
                   {"type": "function_call", "name": "exec", "arguments": "tools.exec_command()"},
                   usage(160, 7), usage(160, 7))
        self.path.write_bytes(data.rstrip().encode())
        self.s.read(self.path, 0)
        stamp = self.s.stamp
        with self.path.open("ab") as f:
            f.write(b"\n")
        self.s.read(self.path, 0)
        self.assertEqual(self.s.stamp, stamp)
        self.assertEqual(self.s.total - self.s.base, 60)
        self.assertEqual(self.s.calls, {"exec_command": 1})
        self.assertEqual(self.s.cost["exec_command"], 60)
        self.assertEqual(quota({KEY: self.s}, KEY, 0), (3, 93))
        self.assertEqual(quota({KEY: self.s}, KEY, 2000000001), (None, None))
        self.path.write_text(log(usage(75)))
        self.s.read(self.path, 0)
        self.assertEqual((self.s.total, self.s.calls.total()), (75, 0))

    def test_shared(self):
        self.path.write_text("invalid\n" + log(usage(100), {"type": "web_search_call"},
                             {"type": "custom_tool_call", "name": "apply_patch"}, usage(180)))
        self.s.read(self.path, 0)
        self.assertEqual(self.s.cost, {"shared": 80})
        self.assertEqual(self.s.calls.total(), 2)

    def test_resolve(self):
        self.path.write_text(log(usage(100)))
        (self.home / "session_index.jsonl").write_text(json.dumps({"thread_name": "Demo", "id": KEY}) + "\n")
        lib = Library(self.home)
        lib.scan()
        self.assertEqual(lib.resolve("Demo — Codex"), KEY)
        self.assertIsNone(lib.resolve("Other"))
        self.assertEqual(lib.refresh(KEY)[0].total, 100)

    def test_other_chat(self):
        other = Stats()
        other.samples = [(1, 200, 30), (3, 200, 45)]
        self.s.samples = [(2, 200, 32), (4, 200, 47)]
        self.assertEqual(quota({"a": self.s, "b": other}, "a", 0), (4, 53))


if __name__ == "__main__":
    unittest.main()
