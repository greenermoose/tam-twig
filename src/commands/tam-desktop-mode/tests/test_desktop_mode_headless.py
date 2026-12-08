#!/usr/bin/env python3
"""Headless end-to-end proof for desktop modes and tam-desktop-mode on tam-pane.

Stages tam-desktop-mode via its Makefile into a temporary prefix and runs
against a real headless tam-pane compositor from a separate working directory.
Covers:
  - Native tam-pane Set/Mirror/Omarchy modes, single-output '-' mode, cycling,
    selection, occupancy bitmasks, and window title previews.
  - tam-desktop-mode commands: status, indicator, preferences, toggle,
    tamlinux, mac, windows, switch, move, move-silent, realign, reconcile,
    monitors, dpms-off, dpms-on.
  - Dynamic monitor sets (1/2/3 outputs, disable/enable), mixed scales,
    canonical tam-pane/monitors.lua, endpoint overrides, split-set recovery,
    and unused-output idle blanking.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import unittest


STEM_ROOT = Path(__file__).resolve().parents[4]
CMD_DIR = STEM_ROOT / "src" / "commands" / "tam-desktop-mode"
PANE_ROOT = Path(os.environ.get("TAM_PANE_REPO", str(STEM_ROOT.parent / "tam-pane")))


def wait_until(pred, timeout: float = 5.0, interval: float = 0.05):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        val = pred()
        if val:
            return val
        time.sleep(interval)
    return None


def parse_tags(text: str) -> dict[str, dict[str, int]]:
    result: dict[str, dict[str, int]] = {}
    for line in text.splitlines():
        if not line.startswith("tag\t"):
            continue
        fields = {}
        for part in line.split("\t")[1:]:
            if "=" in part:
                k, _, v = part.partition("=")
                fields[k] = v
        mon = fields.get("monitor")
        if mon:
            result[mon] = {
                "view": int(fields.get("view", "0")),
                "occupied": int(fields.get("occupied", "0")),
                "focused": int(fields.get("focused", "0")),
            }
    return result


def parse_monitors(text: str) -> dict[str, dict[str, str]]:
    result: dict[str, dict[str, str]] = {}
    for line in text.splitlines():
        if not line.startswith("monitor\t"):
            continue
        fields = {}
        for part in line.split("\t")[1:]:
            if "=" in part:
                k, _, v = part.partition("=")
                fields[k] = v
        name = fields.get("name")
        if name:
            result[name] = fields
    return result


def parse_desktop(text: str) -> dict:
    lines = [ln for ln in text.splitlines() if ln]
    header = lines[0].split("\t")
    assert header[0] == "desktop", f"unexpected desktop header: {lines}"
    outputs = []
    windows = []
    for ln in lines[1:]:
        parts = ln.split("\t")
        if parts[0] == "output":
            outputs.append({"name": parts[1], "selection": int(parts[2])})
        elif parts[0] == "window":
            windows.append({"tags": int(parts[1]), "output": parts[2], "title": parts[3]})
    return {
        "mode": header[1],
        "count": int(header[2]),
        "output_count": int(header[3]),
        "occupied": int(header[4]),
        "omitted": int(header[5]),
        "outputs": outputs,
        "windows": windows,
    }


def mask_to_tag(mask: int) -> int:
    for bit in range(1, 10):
        if mask & (1 << (bit - 1)):
            return bit
    return 0


class HeadlessPaneSession:
    def __init__(self, tmp: Path, config_lua: str, outputs: int):
        self.tmp = tmp
        self.runtime = tmp / "runtime"
        self.config_home = tmp / "config"
        self.state_home = tmp / "state"
        self.home = tmp / "home"
        self.work_cwd = tmp / "cwd"
        self.prefix = tmp / "prefix"
        for d in (self.runtime, self.config_home, self.state_home, self.home, self.work_cwd):
            d.mkdir(parents=True, exist_ok=True)
        os.chmod(self.runtime, 0o700)

        # Stage tam-desktop-mode using its Makefile into isolated prefix
        subprocess.run(
            ["make", "-C", str(CMD_DIR), "install", f"PREFIX={self.prefix}"],
            check=True,
            capture_output=True,
            text=True,
        )
        self.pane_bin = PANE_ROOT / "build" / "tam-pane"
        if not self.pane_bin.is_file():
            raise unittest.SkipTest(f"tam-pane binary not found at {self.pane_bin}")

        self.cfg_path = self.tmp / "tam-pane.lua"
        self.cfg_path.write_text(config_lua, encoding="utf-8")

        self.wayland = "wayland-0"
        self.wayland_sock = self.runtime / self.wayland
        self.sock = self.runtime / "tam-pane" / f"{self.wayland}.sock"
        pane_env = {
            "PATH": f"{self.prefix / 'bin'}:/usr/bin:/bin",
            "HOME": str(self.home),
            "XDG_RUNTIME_DIR": str(self.runtime),
            "XDG_CONFIG_HOME": str(self.config_home),
            "XDG_STATE_HOME": str(self.state_home),
            "WLR_BACKENDS": "headless",
            "WLR_RENDERER": "pixman",
            "WLR_HEADLESS_OUTPUTS": str(outputs),
            "WLR_LIBINPUT_NO_DEVICES": "1",
        }
        self.env = {
            **pane_env,
            "TAM_PANE_SOCKET": str(self.sock),
            "WAYLAND_DISPLAY": self.wayland,
        }
        self.procs: list[subprocess.Popen] = []
        self.log_path = self.tmp / "tam-pane.log"
        self.log_file = self.log_path.open("w", encoding="utf-8")
        self.pane_proc = subprocess.Popen(
            [str(self.pane_bin), "-c", str(self.cfg_path)],
            env=pane_env,
            cwd=str(self.work_cwd),
            stdout=self.log_file,
            stderr=subprocess.STDOUT,
        )
        self.procs.append(self.pane_proc)

        ready = wait_until(
            lambda: self.wayland_sock.exists()
            and self.sock.exists()
            and len(parse_monitors(self.pane_msg("monitors").stdout)) >= outputs,
            timeout=6.0,
        )
        if not ready:
            self.close()
            log = self.log_path.read_text(encoding="utf-8", errors="replace")
            raise RuntimeError(f"headless tam-pane did not start with expected outputs:\n{log}")

    def pane_msg(self, *args: str, check: bool = False) -> subprocess.CompletedProcess[str]:
        res = subprocess.run(
            [str(self.pane_bin), "msg", "-S", str(self.sock), *args],
            env=self.env,
            cwd=str(self.work_cwd),
            capture_output=True,
            text=True,
            timeout=5.0,
        )
        if check and res.returncode != 0:
            raise AssertionError(f"tam-pane msg {args} failed: {res.stderr}\n{res.stdout}")
        return res

    def dm(self, *args: str, extra_env: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
        env = dict(self.env)
        if extra_env:
            env.update(extra_env)
        return subprocess.run(
            [str(self.prefix / "bin" / "tam-desktop-mode"), *args],
            env=env,
            cwd=str(self.work_cwd),
            capture_output=True,
            text=True,
            timeout=10.0,
        )

    def spawn_window(self, title: str) -> subprocess.Popen:
        foot = shutil.which("foot")
        if not foot:
            raise unittest.SkipTest("foot terminal not installed for Wayland client test")
        proc = subprocess.Popen(
            [foot, "--title", title, "-e", "sleep", "30"],
            env=self.env,
            cwd=str(self.work_cwd),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        self.procs.append(proc)
        found = wait_until(
            lambda: any(w["title"] == title for w in parse_desktop(self.pane_msg("desktop", check=True).stdout)["windows"]),
            timeout=5.0,
        )
        if not found:
            raise AssertionError(f"window {title!r} did not appear in tam-pane desktop snapshot")
        return proc

    def close(self) -> None:
        for proc in reversed(self.procs):
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3.0)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=2.0)
        if getattr(self, "log_file", None) is not None:
            self.log_file.close()
            self.log_file = None


class DesktopModeHeadlessTests(unittest.TestCase):
    def test_single_output_native_and_commands(self):
        with tempfile.TemporaryDirectory(prefix="dm-1out-") as td:
            sess = HeadlessPaneSession(
                Path(td),
                'tp.monitor{ output = "HEADLESS-1", mode = "1280x720@60", position = "0x0", scale = 1.25 }\n',
                outputs=1,
            )
            try:
                snap = parse_desktop(sess.pane_msg("desktop", check=True).stdout)
                self.assertEqual(snap["mode"], "-")
                self.assertEqual(snap["count"], 9)
                self.assertEqual(snap["output_count"], 1)

                # Cycling on 1 output is rejected by tam-pane
                cyc = sess.pane_msg("desktop", "cycle")
                self.assertNotEqual(cyc.returncode, 0)

                # tam-desktop-mode status/indicator/preferences/monitors
                self.assertEqual(sess.dm("status").stdout.strip(), "mac")
                self.assertEqual(sess.dm("indicator").stdout.strip(), "M")
                prefs = json.loads(sess.dm("preferences").stdout)
                self.assertEqual(prefs["unusedMonitorTimeout"], 300)

                # Override unused_monitor_timeout via config and env
                conf = sess.config_home / "tamlinux" / "desktop-mode.conf"
                conf.parent.mkdir(parents=True, exist_ok=True)
                conf.write_text("unused_monitor_timeout=45\n", encoding="utf-8")
                self.assertEqual(json.loads(sess.dm("preferences").stdout)["unusedMonitorTimeout"], 45)
                self.assertEqual(
                    json.loads(sess.dm("preferences", extra_env={"TAMLINUX_DESKTOP_UNUSED_MONITOR_TIMEOUT": "12"}).stdout)[
                        "unusedMonitorTimeout"
                    ],
                    12,
                )

                mons = sess.dm("monitors")
                self.assertEqual(mons.returncode, 0, mons.stderr)
                self.assertIn("Monitor set (1): HEADLESS-1", mons.stdout)

                # Single-output switch works
                sw = sess.dm("switch", "3")
                self.assertEqual(sw.returncode, 0, sw.stderr)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-1"]["view"]), 3)
            finally:
                sess.close()

    def test_native_set_mirror_omarchy_and_previews(self):
        cfg = (
            'tp.monitor{ output = "HEADLESS-1", mode = "1280x720@60", position = "0x0", scale = 1.0 }\n'
            'tp.monitor{ output = "HEADLESS-2", mode = "1600x900@60", position = "1280x0", scale = 1.25 }\n'
            'tp.monitor{ output = "HEADLESS-3", mode = "1920x1080@60", position = "2560x0", scale = 1.5 }\n'
        )
        with tempfile.TemporaryDirectory(prefix="dm-3out-") as td:
            sess = HeadlessPaneSession(Path(td), cfg, outputs=3)
            try:
                # 3 outputs start in Set mode (S) with 3 sets (1=1,2,3; 2=4,5,6; 3=7,8,9)
                snap = parse_desktop(sess.pane_msg("desktop", check=True).stdout)
                self.assertEqual(snap["mode"], "S")
                self.assertEqual(snap["count"], 3)
                self.assertEqual([o["name"] for o in snap["outputs"]], ["HEADLESS-1", "HEADLESS-2", "HEADLESS-3"])

                # Select Set 2 -> tags 4, 5, 6
                sess.pane_msg("desktop", "select", "2", "HEADLESS-1", check=True)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-1"]["view"]), 4)
                self.assertEqual(mask_to_tag(tags["HEADLESS-2"]["view"]), 5)
                self.assertEqual(mask_to_tag(tags["HEADLESS-3"]["view"]), 6)

                # Spawn a real window and verify occupancy and title preview
                sess.spawn_window("PreviewAlpha")
                snap = parse_desktop(sess.pane_msg("desktop", check=True).stdout)
                self.assertNotEqual(snap["occupied"], 0)
                self.assertTrue(any(w["title"] == "PreviewAlpha" for w in snap["windows"]))

                # Cycle S -> M (Mirror, 9 tags) -> O (Omarchy, 9 tags) -> S
                sess.pane_msg("desktop", "cycle", check=True)
                snap_m = parse_desktop(sess.pane_msg("desktop", check=True).stdout)
                self.assertEqual(snap_m["mode"], "M")
                self.assertEqual(snap_m["count"], 9)
                sess.pane_msg("desktop", "select", "3", "HEADLESS-1", check=True)
                tags_m = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags_m["HEADLESS-1"]["view"]), 3)
                self.assertEqual(mask_to_tag(tags_m["HEADLESS-2"]["view"]), 3)
                self.assertEqual(mask_to_tag(tags_m["HEADLESS-3"]["view"]), 3)

                sess.pane_msg("desktop", "cycle", check=True)
                snap_o = parse_desktop(sess.pane_msg("desktop", check=True).stdout)
                self.assertEqual(snap_o["mode"], "O")
                self.assertEqual(snap_o["count"], 9)
                sess.pane_msg("desktop", "select", "7", "HEADLESS-2", check=True)
                tags_o = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags_o["HEADLESS-2"]["view"]), 7)
                self.assertNotEqual(mask_to_tag(tags_o["HEADLESS-1"]["view"]), 7)

                sess.pane_msg("desktop", "cycle", check=True)
                self.assertEqual(parse_desktop(sess.pane_msg("desktop", check=True).stdout)["mode"], "S")
            finally:
                sess.close()

    def test_tam_desktop_mode_commands_overrides_split_set_and_dpms(self):
        cfg = (
            'tp.monitor{ output = "HEADLESS-1", mode = "1280x720@60", position = "0x0", scale = 1.0 }\n'
            'tp.monitor{ output = "HEADLESS-2", mode = "1600x900@60", position = "1280x0", scale = 1.25 }\n'
            'tp.monitor{ output = "HEADLESS-3", mode = "1920x1080@60", position = "2560x0", scale = 1.5 }\n'
        )
        with tempfile.TemporaryDirectory(prefix="dm-full-") as td:
            sess = HeadlessPaneSession(Path(td), cfg, outputs=3)
            try:
                # Write canonical tam-pane/monitors.lua to prove load_monitors_lua() parses tp.monitor
                mon_lua = sess.config_home / "tamlinux" / "tam-pane" / "monitors.lua"
                mon_lua.parent.mkdir(parents=True, exist_ok=True)
                mon_lua.write_text(cfg, encoding="utf-8")

                # Endpoint overrides via desktop-mode.conf (Mac mode left=HEADLESS-2, right=HEADLESS-3)
                conf = sess.config_home / "tamlinux" / "desktop-mode.conf"
                conf.write_text('left_monitor="HEADLESS-2"\nright_monitor="HEADLESS-3"\n', encoding="utf-8")

                mons = sess.dm("monitors")
                self.assertEqual(mons.returncode, 0, mons.stderr)
                self.assertIn("Monitor set (3): HEADLESS-1, HEADLESS-2, HEADLESS-3", mons.stdout)
                self.assertIn("Topology size: 3", mons.stdout)
                self.assertIn("Left endpoint:  HEADLESS-2", mons.stdout)
                self.assertIn("Right endpoint: HEADLESS-3", mons.stdout)

                # Toggle cycles mac -> windows -> tamlinux -> mac
                self.assertEqual(sess.dm("status").stdout.strip(), "mac")
                self.assertEqual(sess.dm("toggle").returncode, 0)
                self.assertEqual(sess.dm("status").stdout.strip(), "windows")
                self.assertEqual(sess.dm("toggle").returncode, 0)
                self.assertEqual(sess.dm("status").stdout.strip(), "tamlinux")
                self.assertEqual(sess.dm("toggle").returncode, 0)
                self.assertEqual(sess.dm("status").stdout.strip(), "mac")

                # Mac mode: odd -> left endpoint (HEADLESS-2), even -> right endpoint (HEADLESS-3)
                self.assertEqual(sess.dm("switch", "3").returncode, 0)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-2"]["view"]), 3)
                self.assertEqual(sess.dm("switch", "4").returncode, 0)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-2"]["view"]), 3)
                self.assertEqual(mask_to_tag(tags["HEADLESS-3"]["view"]), 4)

                # Windows mode: synchronized 3-monitor sets (Desktop 2 -> tags 4, 5, 6)
                self.assertEqual(sess.dm("windows").returncode, 0)
                sw2 = sess.dm("switch", "2")
                self.assertEqual(sw2.returncode, 0, sw2.stderr)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-1"]["view"]), 4)
                self.assertEqual(mask_to_tag(tags["HEADLESS-2"]["view"]), 5)
                self.assertEqual(mask_to_tag(tags["HEADLESS-3"]["view"]), 6)

                # Split-set: displace HEADLESS-2 to tag 9, then realign brings ONLY HEADLESS-2 back to tag 5
                sess.pane_msg("dispatch", "tag", "view", "9", "HEADLESS-2", check=True)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-2"]["view"]), 9)
                realign = sess.dm("realign", "HEADLESS-2", "2")
                self.assertEqual(realign.returncode, 0, realign.stderr)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-1"]["view"]), 4)
                self.assertEqual(mask_to_tag(tags["HEADLESS-2"]["view"]), 5)
                self.assertEqual(mask_to_tag(tags["HEADLESS-3"]["view"]), 6)

                # Move and move-silent with a real Wayland window
                sess.pane_msg("dispatch", "monitor", "focus", "HEADLESS-1", check=True)
                sess.spawn_window("MoveProbe")
                # Currently on Desktop 2 (HEADLESS-1 on tag 4); move-silent to Desktop 3 (slot 0 -> tag 7)
                ms = sess.dm("move-silent", "3")
                self.assertEqual(ms.returncode, 0, ms.stderr)
                snap = parse_desktop(sess.pane_msg("desktop", check=True).stdout)
                probe = next(w for w in snap["windows"] if w["title"] == "MoveProbe")
                self.assertEqual(mask_to_tag(probe["tags"]), 7)
                # View stayed on Desktop 2 (tag 4)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-1"]["view"]), 4)

                # Switch to Desktop 3 so MoveProbe is focused, then `move 1` moves it to tag 1 and follows
                self.assertEqual(sess.dm("switch", "3").returncode, 0)
                mv = sess.dm("move", "1")
                self.assertEqual(mv.returncode, 0, mv.stderr)
                snap = parse_desktop(sess.pane_msg("desktop", check=True).stdout)
                probe = next(w for w in snap["windows"] if w["title"] == "MoveProbe")
                self.assertEqual(mask_to_tag(probe["tags"]), 1)
                tags = parse_tags(sess.pane_msg("tags", check=True).stdout)
                self.assertEqual(mask_to_tag(tags["HEADLESS-1"]["view"]), 1)
                self.assertEqual(mask_to_tag(tags["HEADLESS-2"]["view"]), 2)
                self.assertEqual(mask_to_tag(tags["HEADLESS-3"]["view"]), 3)

                # Dynamic monitor set: disable HEADLESS-2, reconcile does not crash and preserves slots 0 and 2
                sess.pane_msg("dispatch", "monitor", "disable", "HEADLESS-2", check=True)
                rec = sess.dm("reconcile")
                self.assertEqual(rec.returncode, 0, rec.stderr + rec.stdout)
                mons_deg = sess.dm("monitors")
                self.assertIn("Monitor set (2): HEADLESS-1, HEADLESS-3", mons_deg.stdout)
                self.assertIn('"HEADLESS-1": 0', mons_deg.stdout)
                self.assertIn('"HEADLESS-3": 2', mons_deg.stdout)

                # Re-enable HEADLESS-2
                sess.pane_msg("dispatch", "monitor", "enable", "HEADLESS-2", check=True)
                self.assertEqual(sess.dm("reconcile").returncode, 0)

                # Unused-output idle blanking: dpms-off HEADLESS-3 leaves HEADLESS-1/2 on, dpms-on wakes it
                off = sess.dm("dpms-off", "HEADLESS-3")
                self.assertEqual(off.returncode, 0, off.stderr)
                mstate = parse_monitors(sess.pane_msg("monitors", check=True).stdout)
                self.assertEqual(mstate["HEADLESS-3"].get("dpms"), "0")
                self.assertNotEqual(mstate["HEADLESS-1"].get("dpms"), "0")

                on = sess.dm("dpms-on", "HEADLESS-3")
                self.assertEqual(on.returncode, 0, on.stderr)
                mstate = parse_monitors(sess.pane_msg("monitors", check=True).stdout)
                self.assertEqual(mstate["HEADLESS-3"].get("dpms"), "1")

                # Reconcile defers when all outputs are DPMS off
                for name in ("HEADLESS-1", "HEADLESS-2", "HEADLESS-3"):
                    self.assertEqual(sess.dm("dpms-off", name).returncode, 0)
                rec_dark = sess.dm("reconcile")
                self.assertEqual(rec_dark.returncode, 0, rec_dark.stderr)
                self.assertIn("deferred: dpms off", rec_dark.stdout)
            finally:
                sess.close()


if __name__ == "__main__":
    unittest.main()
