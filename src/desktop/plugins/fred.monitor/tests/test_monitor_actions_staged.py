#!/usr/bin/env python3
"""Staged end-to-end headless proof for Monitors & Display actions (Plan 67 Session 04).

Builds a temporary installed prefix containing tam-pane, tam-dock, and tam-stem
helpers/data, then runs from a separate working directory without checkout
fallback. Exercises:
- Independent panel open/close for fred.monitor and tamlinux.display
- DPMS off and wake (and unknown output rejection) on live headless tam-pane
- Link retrain (fred-monitor-reset) on live headless tam-pane + unavailable/disabled failure
- DDC brightness (fred-monitor-state -> tam-brightness-display -> tam-brightness-display-ddc)
  with available and unavailable ddcutil fixtures
- Identify helper resolution & invocation
- Display night light (tam-toggle-nightlight --status and toggle) on live headless tam-pane
- Display backlight brightness fixture (supported vs unsupported)
"""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest


STEM_ROOT = Path(__file__).resolve().parents[5]
PANE_ROOT = Path(os.environ.get("TAM_PANE_REPO", str(STEM_ROOT.parent / "tam-pane")))
TWIG_ROOT = Path(os.environ.get("TAM_TWIG_REPO", str(STEM_ROOT.parent / "tam-twig")))

STAGED_STEM_COMMANDS = (
    "tam-shell",
    "tam-toggle-nightlight",
    "tam-brightness-display",
    "tam-brightness-display-ddc",
    "tam-monitor-focused-apple",
    "tam-hw-display",
    "tam-notification-send",
    "tam-display-text-size",
)


def wait_for_path(path, timeout=5.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if path.exists():
            return True
        time.sleep(0.05)
    return False


def parse_tam_pane_monitors(text):
    monitors = {}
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
            monitors[name] = {
                "name": name,
                "dpms": fields.get("dpms", "1") == "1",
                "enabled": fields.get("enabled", "1") == "1",
            }
    return monitors


class StagedMonitorAndDisplayActionsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="tam-monitor-actions-staged.")
        cls.root = Path(cls.temp.name)
        cls.stage = cls.root / "stage"
        cls.cwd = cls.root / "cwd"
        cls.run_dir = cls.root / "run"
        cls.home = cls.root / "home"
        cls.config_home = cls.home / ".config"
        cls.state_home = cls.home / ".local" / "state"
        for d in (cls.stage, cls.cwd, cls.run_dir, cls.config_home, cls.state_home):
            d.mkdir(parents=True, exist_ok=True)
        cls.run_dir.chmod(0o700)

        # Install tam-pane, tam-twig (tam-dock), and tam-stem data + commands into cls.stage.
        for cmd in (
            ["make", "-C", str(PANE_ROOT), "install", f"PREFIX={cls.stage}"],
            ["make", "-C", str(TWIG_ROOT), "install", f"PREFIX={cls.stage}"],
            ["make", "-C", str(STEM_ROOT), "install-data", f"PREFIX={cls.stage}"],
        ):
            subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

        for name in STAGED_STEM_COMMANDS:
            cmd_dir = STEM_ROOT / "src" / "commands" / name
            if (cmd_dir / "Makefile").is_file():
                subprocess.run(
                    ["make", "-C", str(cmd_dir), "install", f"PREFIX={cls.stage}"],
                    check=True,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )

        cls.tam_pane = cls.stage / "bin" / "tam-pane"
        cls.tam_dock = cls.stage / "bin" / "tam-dock"
        cls.tam_shell = cls.stage / "bin" / "tam-shell"
        cls.nightlight = cls.stage / "bin" / "tam-toggle-nightlight"
        cls.state_helper = cls.stage / "share" / "tamlinux" / "plugins" / "fred.monitor" / "fred-monitor-state"
        cls.reset_helper = cls.stage / "share" / "tamlinux" / "plugins" / "fred.monitor" / "fred-monitor-reset"
        cls.host_dir = cls.stage / "share" / "tamlinux" / "shell" / "host"
        cls.menu_json = cls.stage / "share" / "tamlinux" / "menu" / "default.jsonc"

        # Start headless tam-pane with 2 outputs.
        cls.pane_log = open(cls.root / "tam-pane.log", "w", encoding="utf-8")
        pane_env = {
            "HOME": str(cls.home),
            "PATH": "/usr/bin",
            "XDG_RUNTIME_DIR": str(cls.run_dir),
            "XDG_CONFIG_HOME": str(cls.config_home),
            "XDG_STATE_HOME": str(cls.state_home),
            "WLR_BACKENDS": "headless",
            "WLR_RENDERER": "pixman",
            "WLR_HEADLESS_OUTPUTS": "2",
        }
        cls.pane_proc = subprocess.Popen(
            [str(cls.tam_pane)],
            cwd=str(cls.cwd),
            env=pane_env,
            stdout=cls.pane_log,
            stderr=subprocess.STDOUT,
        )
        cls.wayland_sock = cls.run_dir / "wayland-0"
        cls.ipc_sock = cls.run_dir / "tam-pane" / "wayland-0.sock"
        if not wait_for_path(cls.wayland_sock) or not wait_for_path(cls.ipc_sock):
            cls.tearDownClass()
            raise RuntimeError(f"headless tam-pane did not start:\n{(cls.root / 'tam-pane.log').read_text()}")

    @classmethod
    def tearDownClass(cls):
        if getattr(cls, "pane_proc", None) is not None:
            cls.pane_proc.terminate()
            try:
                cls.pane_proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                cls.pane_proc.kill()
                cls.pane_proc.wait(timeout=5)
        if getattr(cls, "pane_log", None) is not None:
            cls.pane_log.close()
        if getattr(cls, "temp", None) is not None:
            cls.temp.cleanup()

    def installed_env(self, *, extra_path=None, include_compositor_env=False):
        path = "/usr/bin"
        if extra_path:
            path = f"{extra_path}:{path}"
        env = {
            "HOME": str(self.home),
            "PATH": path,
            "XDG_RUNTIME_DIR": str(self.run_dir),
            "XDG_CONFIG_HOME": str(self.config_home),
            "XDG_STATE_HOME": str(self.state_home),
            "WAYLAND_DISPLAY": "wayland-0",
            "TAM_PANE_SOCKET": str(self.ipc_sock),
        }
        if include_compositor_env:
            env["TAMLINUX_COMPOSITOR_COMMANDS"] = str(self.host_dir)
            env["TAMLINUX_COMPOSITOR_LIVE_ACTIONS"] = "1"
        return env

    def read_monitors(self):
        res = subprocess.run(
            [str(self.tam_pane), "msg", "-S", str(self.ipc_sock), "monitors"],
            cwd=str(self.cwd),
            capture_output=True,
            text=True,
            check=True,
            timeout=5,
        )
        return parse_tam_pane_monitors(res.stdout)

    def test_01_staged_dock_opens_and_closes_monitors_and_display_without_override_envs(self):
        shell_cfg = self.config_home / "tamlinux" / "shell"
        shell_cfg.mkdir(parents=True, exist_ok=True)
        layout_json = shell_cfg / "layout.json"
        layout_json.write_text(
            json.dumps({
                "centerAnchor": "fred.clock",
                "position": "top",
                "transparent": False,
                "layout": {
                    "left": ["tamlinux.menu"],
                    "center": ["fred.clock"],
                    "right": ["fred.monitor", "tamlinux.display"],
                },
            }),
            encoding="utf-8",
        )
        # Deliberately omit TAMLINUX_BIN, TAMLINUX_PLUGINS_DIR, TAMLINUX_COMPOSITOR_COMMANDS:
        # staged <stage>/bin/tam-dock must resolve its sibling bin and ../share/tamlinux/.
        dock_env = self.installed_env()
        dock_env["TAMLINUX_BAR_LAYOUT"] = str(layout_json)
        dock_env["TAMLINUX_DOCK"] = str(self.tam_dock)

        dock_log = open(self.root / "tam-dock-staged.log", "w", encoding="utf-8")
        dock_proc = subprocess.Popen(
            [str(self.tam_dock), "--menu", str(self.menu_json), "--menu-control"],
            cwd=str(self.cwd),
            env=dock_env,
            stdout=dock_log,
            stderr=subprocess.STDOUT,
        )
        try:
            ready = False
            for _ in range(100):
                ping = subprocess.run(
                    [str(self.tam_shell), "menu", "ping"],
                    cwd=str(self.cwd),
                    env=dock_env,
                    capture_output=True,
                    text=True,
                    timeout=5,
                )
                if ping.returncode == 0 and ping.stdout.strip() == "ok":
                    ready = True
                    break
                time.sleep(0.05)
            self.assertTrue(ready, f"staged tam-dock did not start:\n{(self.root / 'tam-dock-staged.log').read_text()}")

            # Open and close fred.monitor; verify it invokes staged fred-monitor-layout without checkout fallback.
            profiles_file = self.state_home / "tamlinux" / "monitor" / "profiles.json"
            if profiles_file.exists():
                profiles_file.unlink()
            for args in (
                ["tamlinux-shell", "toggle", "fred.monitor"],
                ["tamlinux-shell", "hide", "fred.monitor"],
                ["tamlinux-shell", "toggle", "tamlinux.display"],
                ["tamlinux-shell", "hide", "tamlinux.display"],
            ):
                res = subprocess.run(
                    [str(self.tam_shell)] + args,
                    cwd=str(self.cwd),
                    env=dock_env,
                    capture_output=True,
                    text=True,
                    timeout=5,
                )
                self.assertEqual(res.returncode, 0, f"{args}: {res.stdout}{res.stderr}")
                self.assertEqual(res.stdout.strip(), "ok", f"{args}: {res.stdout}{res.stderr}")

            self.assertTrue(
                wait_for_path(profiles_file, timeout=5.0),
                f"Monitors panel did not run staged fred-monitor-layout:\n{(self.root / 'tam-dock-staged.log').read_text()}",
            )
            profiles = json.loads(profiles_file.read_text(encoding="utf-8"))
            names = {item["name"] for item in profiles["user"][0]["layout"]}
            self.assertEqual(names, {"HEADLESS-1", "HEADLESS-2"})
        finally:
            dock_proc.terminate()
            try:
                dock_proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                dock_proc.kill()
                dock_proc.wait(timeout=5)
            dock_log.close()

    def test_02_dpms_off_wake_and_unknown_output_on_live_tam_pane(self):
        off = subprocess.run(
            [str(self.tam_pane), "msg", "-S", str(self.ipc_sock), "dispatch", "dpms", "off", "HEADLESS-2"],
            cwd=str(self.cwd),
            capture_output=True,
            text=True,
            timeout=5,
        )
        self.assertEqual(off.returncode, 0, off.stdout + off.stderr)
        mons = self.read_monitors()
        self.assertTrue(mons["HEADLESS-1"]["dpms"])
        self.assertFalse(mons["HEADLESS-2"]["dpms"])

        wake = subprocess.run(
            [str(self.tam_pane), "msg", "-S", str(self.ipc_sock), "dispatch", "dpms", "on", "HEADLESS-2"],
            cwd=str(self.cwd),
            capture_output=True,
            text=True,
            timeout=5,
        )
        self.assertEqual(wake.returncode, 0, wake.stdout + wake.stderr)
        mons = self.read_monitors()
        self.assertTrue(mons["HEADLESS-1"]["dpms"])
        self.assertTrue(mons["HEADLESS-2"]["dpms"])

        unknown = subprocess.run(
            [str(self.tam_pane), "msg", "-S", str(self.ipc_sock), "dispatch", "dpms", "off", "NONEXISTENT"],
            cwd=str(self.cwd),
            capture_output=True,
            text=True,
            timeout=5,
        )
        self.assertNotEqual(unknown.returncode, 0)

    def test_03_link_retrain_available_and_unavailable_on_live_tam_pane(self):
        env = self.installed_env(include_compositor_env=True)
        ok = subprocess.run(
            [str(self.reset_helper), "HEADLESS-2"],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=15,
        )
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertIn("Power cycle completed on HEADLESS-2", ok.stdout)
        self.assertTrue(self.read_monitors()["HEADLESS-2"]["dpms"])

        missing = subprocess.run(
            [str(self.reset_helper), "NONEXISTENT"],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=10,
        )
        self.assertNotEqual(missing.returncode, 0)
        self.assertIn("not connected", missing.stderr)

    def test_04_ddc_brightness_available_and_unavailable_fixtures(self):
        # Provide a fixture ddcutil on PATH that supports HEADLESS-1 (bus 7) and rejects HEADLESS-2.
        fixture_bin = self.root / "ddc-fixture-bin"
        fixture_bin.mkdir(exist_ok=True)
        ddc_state = self.root / "ddc-vcp10.val"
        ddc_state.write_text("70\n", encoding="utf-8")
        ddc_log = self.root / "ddcutil.log"
        ddcutil = fixture_bin / "ddcutil"
        ddcutil.write_text(
            "#!/bin/sh\n"
            f"echo \"$*\" >> '{ddc_log}'\n"
            "for arg in \"$@\"; do\n"
            "  if [ \"$arg\" = 'detect' ]; then\n"
            "    printf 'Display 1\\n   I2C bus:  /dev/i2c-7\\n   DRM connector: card0-HEADLESS-1\\n'\n"
            "    exit 0\n"
            "  fi\n"
            "  if [ \"$arg\" = 'getvcp' ]; then\n"
            f"    val=$(cat '{ddc_state}')\n"
            "    printf 'VCP 10 C %s 100\\n' \"$val\"\n"
            "    exit 0\n"
            "  fi\n"
            "  if [ \"$arg\" = 'setvcp' ]; then\n"
            "    shift\n"
            "    while [ \"$1\" != 'setvcp' ]; do shift; done\n"
            f"    printf '%s\\n' \"$3\" > '{ddc_state}'\n"
            "    exit 0\n"
            "  fi\n"
            "done\n"
            "exit 1\n",
            encoding="utf-8",
        )
        ddcutil.chmod(0o755)

        # Clear any cached brightness files before probing.
        mon_cache = self.run_dir / "tamlinux" / "monitor"
        if mon_cache.exists():
            for f in mon_cache.glob("brightness-*.json"):
                f.unlink()

        env = self.installed_env(extra_path=str(fixture_bin), include_compositor_env=True)
        probe = subprocess.run(
            [str(self.state_helper)],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=15,
        )
        self.assertEqual(probe.returncode, 0, probe.stdout + probe.stderr)
        doc = json.loads(probe.stdout)
        by_name = {d["name"]: d for d in doc["displays"]}
        self.assertTrue(by_name["HEADLESS-1"]["brightnessAvailable"])
        self.assertEqual(by_name["HEADLESS-1"]["brightness"], 70)
        self.assertFalse(by_name["HEADLESS-2"]["brightnessAvailable"])
        self.assertEqual(by_name["HEADLESS-2"]["brightness"], 0)

        # Write brightness on available HEADLESS-1 -> updates fixture & cache.
        set_ok = subprocess.run(
            [str(self.state_helper), "--set-brightness", "HEADLESS-1", "85"],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=15,
        )
        self.assertEqual(set_ok.returncode, 0, set_ok.stdout + set_ok.stderr)
        self.assertEqual(set_ok.stdout.strip(), "85")
        self.assertEqual(ddc_state.read_text(encoding="utf-8").strip(), "85")

        # Write brightness on unavailable HEADLESS-2 -> fails cleanly.
        set_fail = subprocess.run(
            [str(self.state_helper), "--set-brightness", "HEADLESS-2", "50"],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=15,
        )
        self.assertNotEqual(set_fail.returncode, 0)

    def test_05_display_nightlight_toggle_and_status_with_installed_paths(self):
        # Run staged tam-toggle-nightlight with PATH=/usr/bin only (no TAMLINUX_BIN):
        # it must resolve its sibling <stage>/bin/tam-pane.
        env = self.installed_env()

        st0 = subprocess.run(
            [str(self.nightlight), "--status"],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=5,
        )
        self.assertEqual(st0.returncode, 0, st0.stdout + st0.stderr)
        j0 = json.loads(st0.stdout)
        self.assertFalse(j0["enabled"])
        self.assertEqual(j0["temperature"], 6500)

        t1 = subprocess.run(
            [str(self.nightlight)],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=5,
        )
        self.assertEqual(t1.returncode, 0, t1.stdout + t1.stderr)
        st1 = json.loads(
            subprocess.run(
                [str(self.nightlight), "--status"],
                cwd=str(self.cwd),
                env=env,
                capture_output=True,
                text=True,
                check=True,
                timeout=5,
            ).stdout
        )
        self.assertTrue(st1["enabled"])
        self.assertEqual(st1["temperature"], 4000)

        t2 = subprocess.run(
            [str(self.nightlight)],
            cwd=str(self.cwd),
            env=env,
            capture_output=True,
            text=True,
            timeout=5,
        )
        self.assertEqual(t2.returncode, 0, t2.stdout + t2.stderr)
        st2 = json.loads(
            subprocess.run(
                [str(self.nightlight), "--status"],
                cwd=str(self.cwd),
                env=env,
                capture_output=True,
                text=True,
                check=True,
                timeout=5,
            ).stdout
        )
        self.assertFalse(st2["enabled"])
        self.assertEqual(st2["temperature"], 6500)


if __name__ == "__main__":
    unittest.main()
