"""Unit tests for tam-agent-usage-cursor (Grok Build)."""

import importlib.machinery
import importlib.util
import json
import os
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

SCRIPT_PATH = Path(__file__).resolve().parents[1] / "bin" / "tam-agent-usage-cursor"


def load_cursor_module():
    loader = importlib.machinery.SourceFileLoader("tam_agent_usage_cursor", str(SCRIPT_PATH))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    mod = importlib.util.module_from_spec(spec)
    loader.exec_module(mod)
    return mod


class CursorUsageTest(unittest.TestCase):
    def setUp(self):
        self.mod = load_cursor_module()

    def test_agent_label_and_id(self):
        self.assertEqual(self.mod.AGENT_ID, "cursor")
        self.assertEqual(self.mod.AGENT_NAME, "Grok Build")

    def test_parse_usage_summary_payload(self):
        payload = {
            "membershipType": "pro",
            "billingCycleEnd": "2099-01-01T00:00:00Z",
            "individualUsage": {
                "plan": {
                    "totalPercentUsed": 82.5,
                    "autoPercentUsed": 100,
                    "apiPercentUsed": 100,
                }
            },
        }
        limits, tier = self.mod.parse_usage_payload(payload)
        self.assertEqual(tier, "pro")
        self.assertEqual(len(limits), 3)
        self.assertEqual(limits[0]["label"], "Monthly (billing cycle)")
        self.assertAlmostEqual(limits[0]["percent"], 0.825)
        self.assertEqual(limits[1]["label"], "Auto usage (billing cycle)")
        self.assertAlmostEqual(limits[1]["percent"], 1.0)
        self.assertEqual(limits[2]["label"], "API usage (billing cycle)")
        self.assertAlmostEqual(limits[2]["percent"], 1.0)

    def test_parse_current_period_usage_payload(self):
        payload = {
            "billingCycleEnd": "4102444800000",
            "planUsage": {
                "totalPercentUsed": 100,
                "autoPercentUsed": 100,
                "apiPercentUsed": 100,
            },
        }
        limits, tier = self.mod.parse_usage_payload(payload)
        self.assertEqual(tier, "")
        self.assertEqual(len(limits), 2)
        self.assertEqual(limits[0]["percent"], 1.0)
        self.assertEqual(limits[1]["percent"], 1.0)
        self.assertTrue(limits[0]["resetsAt"].startswith("2100-01-01T00:00:00"))

    def test_stale_fallback_never_silent_when_unauthenticated(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache_dir = Path(tmp) / "tamlinux" / "agents"
            cache_dir.mkdir(parents=True)
            (cache_dir / "cursor-limits.json").write_text(json.dumps({
                "fetchedAtMs": 1700000000000,
                "limits": [{"label": "Monthly (billing cycle)", "percent": 0.56, "resetsAt": "2099-01-01T00:00:00+00:00"}],
            }), encoding="utf-8")
            with mock.patch.dict(os.environ, {"XDG_CACHE_HOME": tmp}), \
                 mock.patch.object(self.mod, "keyring_read", return_value={}):
                res = self.mod.collect_limits(force=True)
            self.assertTrue(res["limitsStale"])
            self.assertEqual(res["usageStatusText"], "Last known Grok Build limits")
            self.assertIn("--login", res["authHelpText"])
            self.assertNotEqual(res["limitsUpdatedAt"], "")
            self.assertEqual(len(res["limits"]), 1)

    def test_401_triggers_refresh_and_retries_probe(self):
        with tempfile.TemporaryDirectory() as tmp:
            fresh_limits = [{"label": "Monthly (billing cycle)", "percent": 1.0, "resetsAt": "2099-01-01T00:00:00+00:00"}]
            with mock.patch.dict(os.environ, {"XDG_CACHE_HOME": tmp}), \
                 mock.patch.object(self.mod, "keyring_read", return_value={"accessToken": "old", "refreshToken": "ref"}), \
                 mock.patch.object(self.mod, "refresh_access_token", return_value=("new", "ref2")) as m_ref, \
                 mock.patch.object(self.mod, "keyring_write") as m_write, \
                 mock.patch.object(self.mod, "probe_limits", side_effect=[
                     {"ok": False, "status": 401, "helpText": "unauth"},
                     {"ok": True, "limits": fresh_limits, "tierLabel": "pro"},
                 ]):
                res = self.mod.collect_limits(force=True)
            m_ref.assert_called_once_with("ref")
            m_write.assert_called_once_with({"accessToken": "new", "refreshToken": "ref2"})
            self.assertFalse(res["limitsStale"])
            self.assertEqual(res["usageStatusText"], "")
            self.assertEqual(res["tierLabel"], "pro")
            self.assertEqual(res["limits"], fresh_limits)


if __name__ == "__main__":
    unittest.main()
