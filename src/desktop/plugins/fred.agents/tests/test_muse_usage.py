"""Unit tests for tam-agent-usage-muse."""

import importlib.machinery
import importlib.util
import json
import os
import tempfile
import unittest
from datetime import datetime, timezone
from pathlib import Path
from unittest import mock

SCRIPT_PATH = Path(__file__).resolve().parents[1] / "bin" / "tam-agent-usage-muse"


def load_muse_module():
    loader = importlib.machinery.SourceFileLoader("tam_agent_usage_muse", str(SCRIPT_PATH))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    mod = importlib.util.module_from_spec(spec)
    loader.exec_module(mod)
    return mod


class MuseUsageTest(unittest.TestCase):
    def setUp(self):
        self.mod = load_muse_module()

    def test_scan_sessions_and_exhausted_quota(self):
        with tempfile.TemporaryDirectory() as tmp:
            now_us = int(datetime.now(timezone.utc).timestamp() * 1_000_000)
            sdir = Path(tmp) / "muse" / "sessions" / "2026" / "12" / "03" / "sess-1"
            sdir.mkdir(parents=True)
            lines = [
                json.dumps({
                    "recorded_at": now_us - 3000,
                    "payload_type": "runtime.user_intent.accepted",
                    "payload": {},
                }),
                json.dumps({
                    "recorded_at": now_us - 2000,
                    "payload_type": "runtime.session",
                    "payload": {
                        "event": {
                            "kind": "model_completed",
                            "model": "muse-spark-1.3",
                            "usage": {
                                "input_tokens": 50000,
                                "cache_read_tokens": 40000,
                                "cache_write_tokens": 0,
                                "cached_tokens": 40000,
                                "output_tokens": 500,
                                "reasoning_tokens": 200,
                            },
                        }
                    },
                }),
                json.dumps({
                    "recorded_at": now_us - 1000,
                    "payload_type": "runtime.session",
                    "payload": {
                        "event": {
                            "kind": "model_failure_terminal_intent",
                            "reason": "API error 429 [request_id=abc]: Subscription quota exhausted. Your usage window resets at 2099-01-01T00:00:00Z. (rate_limit_error)",
                        }
                    },
                }),
            ]
            (sdir / "session.jsonl").write_text("\n".join(lines) + "\n", encoding="utf-8")

            with mock.patch.dict(os.environ, {"XDG_DATA_HOME": tmp, "XDG_CACHE_HOME": tmp}):
                stats = self.mod.scan_muse_sessions()
                self.assertEqual(stats["totalPrompts"], 1)
                self.assertEqual(stats["todayPrompts"], 1)
                self.assertEqual(stats["totalSessions"], 1)
                bucket = stats["modelUsage"]["muse-spark-1.3"]
                self.assertEqual(bucket["inputTokens"], 10000)
                self.assertEqual(bucket["cacheReadInputTokens"], 40000)
                self.assertEqual(bucket["outputTokens"], 500)
                self.assertEqual(stats["todayTotalTokens"], 50500)

                with mock.patch.object(
                    self.mod,
                    "probe_muse_usage",
                    return_value={"ok": False, "retry": False, "reason": "server_sent_no_usage", "helpText": "no usage"},
                ):
                    limits = self.mod.collect_limits(stats, force=True)
                self.assertEqual(len(limits["limits"]), 1)
                self.assertEqual(limits["limits"][0]["label"], "Allowance")
                self.assertEqual(limits["limits"][0]["percent"], 1.0)
                self.assertTrue(limits["limits"][0]["resetsAt"].startswith("2099-01-01T00:00:00"))
                self.assertFalse(limits["limitsStale"])

    def test_parse_allowance_windows(self):
        limits, tier = self.mod.parse_allowance({
            "plan": "pro",
            "windows": [
                {"label": "Session", "usedPercent": 42, "resetsAt": "2099-01-01T05:00:00Z"},
                {"label": "Weekly", "usedPercent": 18, "resetsAt": "2099-01-07T00:00:00Z"},
            ],
        })
        self.assertEqual(tier, "pro")
        self.assertEqual(len(limits), 2)
        self.assertAlmostEqual(limits[0]["percent"], 0.42)
        self.assertAlmostEqual(limits[1]["percent"], 0.18)


if __name__ == "__main__":
    unittest.main()
