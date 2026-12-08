#!/usr/bin/env python3
"""End-to-end headless proof for fred-monitor-layout on tam-pane.

Stages tam-pane, tam-stem helpers, and tam-shell into a temporary prefix and
runs from a separate working directory without checkout fallback. Requires
Wayland socket binding (run outside restricted sandboxes).
"""

import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import time
import unittest


STEM_ROOT = Path(__file__).resolve().parents[5]
PANE_ROOT = Path(os.environ.get("TAM_PANE_REPO", str(STEM_ROOT.parent / "tam-pane")))
TWIG_ROOT = Path(os.environ.get("TAM_TWIG_REPO", str(STEM_ROOT.parent / "tam-twig")))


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
                "x": int(fields["x"]),
                "y": int(fields["y"]),
                "width": int(fields["phys_w"]),
                "height": int(fields["phys_h"]),
                "refresh": int(fields["refresh"]),
                "transform": int(fields["transform"]),
                "scale": float(fields["scale"]),
                "enabled": fields.get("enabled", "1") == "1",
            }
    return monitors


class TamPanePreviewHeadlessTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="tam-monitor-preview-proof.")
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

        # Build and stage tam-pane + tam-pane-output into cls.stage.
        subprocess.run(
            ["make", "-C", str(PANE_ROOT), "install", f"PREFIX={cls.stage}"],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        # Stage tam-stem data (plugins + shell/host) and tam-shell into cls.stage.
        subprocess.run(
            ["make", "-C", str(STEM_ROOT), "install-data", f"PREFIX={cls.stage}"],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        subprocess.run(
            ["make", "-C", str(STEM_ROOT / "src" / "commands" / "tam-shell"), "install", f"PREFIX={cls.stage}"],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )

        cls.tam_pane = cls.stage / "bin" / "tam-pane"
        cls.tam_pane_output = cls.stage / "bin" / "tam-pane-output"
        cls.tam_shell = cls.stage / "bin" / "tam-shell"
        cls.layout_helper = cls.stage / "share" / "tamlinux" / "plugins" / "fred.monitor" / "fred-monitor-layout"
        cls.host_dir = cls.stage / "share" / "tamlinux" / "shell" / "host"
        cls.plugins_dir = cls.stage / "share" / "tamlinux" / "plugins"

        # Configure tam-pane init.lua to include managed monitors.lua (matching session tam-pane.lua).
        pane_cfg = cls.config_home / "tam-pane"
        pane_cfg.mkdir(parents=True, exist_ok=True)
        (pane_cfg / "init.lua").write_text(
            'if tp.config_dir and tp.config_dir ~= "" then\n'
            '  tp.include(tp.config_dir .. "/tamlinux/tam-pane/monitors.lua", true)\n'
            '  tp.include(tp.config_dir .. "/tam-pane/extra.lua", true)\n'
            'end\n',
            encoding="utf-8",
        )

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
            raise RuntimeError(f"headless tam-pane did not start; log:\n{(cls.root / 'tam-pane.log').read_text()}")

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

    def base_env(self, *, include_tamlinux_bin=True, bin_dir=None):
        env = {
            "HOME": str(self.home),
            "PATH": "/usr/bin",
            "XDG_RUNTIME_DIR": str(self.run_dir),
            "XDG_CONFIG_HOME": str(self.config_home),
            "XDG_STATE_HOME": str(self.state_home),
            "WAYLAND_DISPLAY": "wayland-0",
            "TAM_PANE_SOCKET": str(self.ipc_sock),
            "TAMLINUX_COMPOSITOR_COMMANDS": str(self.host_dir),
            "TAMLINUX_PLUGINS_DIR": str(self.plugins_dir),
            "TAMLINUX_COMPOSITOR_LIVE_ACTIONS": "1",
        }
        if include_tamlinux_bin:
            env["TAMLINUX_BIN"] = str(bin_dir if bin_dir is not None else (self.stage / "bin"))
        return env

    def read_monitors(self, ipc_sock=None):
        sock = ipc_sock if ipc_sock is not None else self.ipc_sock
        res = subprocess.run(
            [str(self.tam_pane), "msg", "-S", str(sock), "monitors"],
            cwd=str(self.cwd),
            capture_output=True,
            text=True,
            check=True,
            timeout=5,
        )
        return parse_tam_pane_monitors(res.stdout)

    def monitors_lua_path(self):
        return self.config_home / "tamlinux" / "tam-pane" / "monitors.lua"

    def extra_lua_path(self):
        return self.config_home / "tam-pane" / "extra.lua"

    def profiles_path(self):
        return self.state_home / "tamlinux" / "monitor" / "profiles.json"

    def reset_extra_lua(self):
        extra = self.extra_lua_path()
        if extra.exists():
            extra.unlink()

    def run_layout(self, args, payload=None, *, env=None):
        return subprocess.run(
            [str(self.layout_helper)] + list(args),
            cwd=str(self.cwd),
            input=json.dumps(payload) if payload is not None else None,
            capture_output=True,
            text=True,
            env=env if env is not None else self.base_env(),
            timeout=20,
            check=False,
        )

    def transaction_file(self):
        return self.run_dir / "tamlinux" / "monitor" / "layout-transaction.json"

    def clear_transaction(self):
        tx = self.transaction_file()
        if tx.exists():
            tx.unlink()

    def test_01_multi_output_mode_position_scale_rotation_and_enablement(self):
        self.clear_transaction()
        proposed = [
            {
                "name": "HEADLESS-1",
                "enabled": True,
                "width": 1280,
                "height": 720,
                "refreshRate": 59.95,
                "x": 0,
                "y": 0,
                "scale": 1.5,
                "transform": 1,
            },
            {
                "name": "HEADLESS-2",
                "enabled": True,
                "width": 1024,
                "height": 768,
                "refreshRate": 60,
                "x": 480,
                "y": 40,
                "scale": 1.25,
                "transform": 2,
            },
        ]
        res = self.run_layout(["preview"], proposed)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        body = json.loads(res.stdout)
        self.assertTrue(body["ok"])
        self.assertEqual(body["action"], "preview")
        self.assertTrue(body["token"])

        mons = self.read_monitors()
        self.assertEqual(set(mons.keys()), {"HEADLESS-1", "HEADLESS-2"})
        self.assertTrue(mons["HEADLESS-1"]["enabled"])
        self.assertEqual((mons["HEADLESS-1"]["width"], mons["HEADLESS-1"]["height"]), (1280, 720))
        self.assertEqual((mons["HEADLESS-1"]["x"], mons["HEADLESS-1"]["y"]), (0, 0))
        self.assertAlmostEqual(mons["HEADLESS-1"]["scale"], 1.5, places=2)
        self.assertEqual(mons["HEADLESS-1"]["transform"], 1)
        self.assertTrue(mons["HEADLESS-2"]["enabled"])
        self.assertEqual((mons["HEADLESS-2"]["width"], mons["HEADLESS-2"]["height"]), (1024, 768))
        self.assertEqual((mons["HEADLESS-2"]["x"], mons["HEADLESS-2"]["y"]), (480, 40))
        self.assertAlmostEqual(mons["HEADLESS-2"]["scale"], 1.25, places=2)
        self.assertEqual(mons["HEADLESS-2"]["transform"], 2)

        # Disable HEADLESS-2 in one transaction, verify readback, then re-enable it.
        disable_second = [
            {
                "name": "HEADLESS-1",
                "enabled": True,
                "width": 1280,
                "height": 720,
                "refreshRate": 60,
                "x": 0,
                "y": 0,
                "scale": 1.0,
                "transform": 0,
            },
            {
                "name": "HEADLESS-2",
                "enabled": False,
                "width": 0,
                "height": 0,
                "refreshRate": 0,
                "x": 0,
                "y": 0,
                "scale": 1.0,
                "transform": 0,
            },
        ]
        res = self.run_layout(["preview"], disable_second)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertTrue(json.loads(res.stdout)["ok"])
        mons = self.read_monitors()
        self.assertTrue(mons["HEADLESS-1"]["enabled"])
        self.assertFalse(mons["HEADLESS-2"]["enabled"])

        # Re-enable HEADLESS-2 using staged helper WITHOUT TAMLINUX_BIN set.
        reenable = [
            {
                "name": "HEADLESS-1",
                "enabled": True,
                "width": 1024,
                "height": 768,
                "refreshRate": 60,
                "x": 0,
                "y": 0,
                "scale": 1.0,
                "transform": 0,
            },
            {
                "name": "HEADLESS-2",
                "enabled": True,
                "width": 1024,
                "height": 768,
                "refreshRate": 60,
                "x": 1024,
                "y": 0,
                "scale": 1.0,
                "transform": 0,
            },
        ]
        res = self.run_layout(["preview"], reenable, env=self.base_env(include_tamlinux_bin=False))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertTrue(json.loads(res.stdout)["ok"])
        mons = self.read_monitors()
        self.assertTrue(mons["HEADLESS-1"]["enabled"])
        self.assertTrue(mons["HEADLESS-2"]["enabled"])
        self.assertEqual((mons["HEADLESS-2"]["x"], mons["HEADLESS-2"]["y"]), (1024, 0))
        self.clear_transaction()

    def test_02_unknown_stale_and_rejected_configurations(self):
        self.clear_transaction()
        baseline = self.read_monitors()

        # Unknown output name.
        unknown = [
            {"name": "HEADLESS-1", "enabled": True, "width": 1024, "height": 768, "refreshRate": 60, "x": 0, "y": 0, "scale": 1.0, "transform": 0},
            {"name": "NONEXISTENT", "enabled": True, "width": 1024, "height": 768, "refreshRate": 60, "x": 1024, "y": 0, "scale": 1.0, "transform": 0},
        ]
        res = self.run_layout(["preview"], unknown)
        self.assertNotEqual(res.returncode, 0)
        body = json.loads(res.stdout)
        self.assertFalse(body["ok"])
        self.assertEqual(self.read_monitors(), baseline)
        self.assertFalse(self.transaction_file().exists())

        # Stale configuration (missing HEADLESS-2).
        stale = [
            {"name": "HEADLESS-1", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 0, "y": 0, "scale": 1.0, "transform": 0},
        ]
        res = self.run_layout(["preview"], stale)
        self.assertNotEqual(res.returncode, 0)
        body = json.loads(res.stdout)
        self.assertFalse(body["ok"])
        self.assertEqual(self.read_monitors(), baseline)
        self.assertFalse(self.transaction_file().exists())

        # Rejected configuration: all outputs disabled.
        all_disabled = [
            {"name": "HEADLESS-1", "enabled": False, "width": 0, "height": 0, "refreshRate": 0, "x": 0, "y": 0, "scale": 1.0, "transform": 0},
            {"name": "HEADLESS-2", "enabled": False, "width": 0, "height": 0, "refreshRate": 0, "x": 0, "y": 0, "scale": 1.0, "transform": 0},
        ]
        res = self.run_layout(["preview"], all_disabled)
        self.assertNotEqual(res.returncode, 0)
        self.assertFalse(json.loads(res.stdout)["ok"])
        self.assertEqual(self.read_monitors(), baseline)

    def test_03_readback_mismatch_restores_and_emits_no_success(self):
        self.clear_transaction()
        baseline = self.read_monitors()

        # Wrapper tam-pane-output: first call (preview) succeeds without changing outputs,
        # second call (restoration) delegates to real staged tam-pane-output.
        wrap_bin = self.root / "wrap-mismatch-bin"
        wrap_bin.mkdir(exist_ok=True)
        counter = self.root / "mismatch-count"
        if counter.exists():
            counter.unlink()
        wrapper = wrap_bin / "tam-pane-output"
        wrapper.write_text(
            f"#!/bin/sh\n"
            f"if [ ! -f '{counter}' ]; then\n"
            f"  echo 1 > '{counter}'\n"
            f"  exit 0\n"
            f"fi\n"
            f"exec '{self.tam_pane_output}' \"$@\"\n",
            encoding="utf-8",
        )
        wrapper.chmod(0o755)

        proposed = [
            {"name": "HEADLESS-1", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 0, "y": 0, "scale": 1.0, "transform": 0},
            {"name": "HEADLESS-2", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 800, "y": 0, "scale": 1.0, "transform": 0},
        ]
        res = self.run_layout(["preview"], proposed, env=self.base_env(bin_dir=wrap_bin))
        self.assertNotEqual(res.returncode, 0)
        lines = [ln for ln in res.stdout.splitlines() if ln.strip()]
        self.assertEqual(len(lines), 1)
        body = json.loads(lines[0])
        self.assertFalse(body["ok"])
        self.assertIn("readback", body["error"])
        self.assertEqual(self.read_monitors(), baseline)
        self.assertFalse(self.transaction_file().exists())

    def test_04_restoration_failure_preserves_recovery_state(self):
        self.clear_transaction()
        wrap_bin = self.root / "wrap-restore-fail-bin"
        wrap_bin.mkdir(exist_ok=True)
        wrapper = wrap_bin / "tam-pane-output"
        wrapper.write_text(
            "#!/bin/sh\n"
            "echo 'output configuration rejected or stale' >&2\n"
            "exit 1\n",
            encoding="utf-8",
        )
        wrapper.chmod(0o755)

        proposed = [
            {"name": "HEADLESS-1", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 0, "y": 0, "scale": 1.0, "transform": 0},
            {"name": "HEADLESS-2", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 800, "y": 0, "scale": 1.0, "transform": 0},
        ]
        res = self.run_layout(["preview"], proposed, env=self.base_env(bin_dir=wrap_bin))
        self.assertNotEqual(res.returncode, 0)
        body = json.loads(res.stdout)
        self.assertFalse(body["ok"])
        self.assertIn("recovery state preserved", body["error"])
        self.assertTrue(self.transaction_file().exists(), "layout-transaction.json must be preserved")
        saved = json.loads(self.transaction_file().read_text(encoding="utf-8"))
        self.assertEqual(len(saved["before"]), 2)
        self.clear_transaction()

    def test_05_shortcut_route_opens_monitors_panel_with_staged_helpers(self):
        dock_src = TWIG_ROOT / "build" / "tam-dock"
        if not dock_src.is_file():
            self.skipTest(f"tam-dock binary not built at {dock_src}")
        staged_dock = self.stage / "bin" / "tam-dock"
        shutil.copy2(dock_src, staged_dock)
        staged_dock.chmod(0o755)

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
        menu_json = self.stage / "share" / "tamlinux" / "menu" / "default.jsonc"
        dock_env = self.base_env()
        dock_env["TAMLINUX_BAR_LAYOUT"] = str(layout_json)
        dock_env["TAMLINUX_DOCK"] = str(staged_dock)

        dock_log = open(self.root / "tam-dock.log", "w", encoding="utf-8")
        dock_proc = subprocess.Popen(
            [str(staged_dock), "--menu", str(menu_json), "--menu-control"],
            cwd=str(self.cwd),
            env=dock_env,
            stdout=dock_log,
            stderr=subprocess.STDOUT,
        )
        try:
            # Wait for tam-dock menu IPC to respond.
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
            self.assertTrue(ready, f"tam-dock did not start:\n{(self.root / 'tam-dock.log').read_text()}")

            # Exercise the Meta+Ctrl+d shortcut target: tam-shell tamlinux-shell toggle fred.monitor
            toggle = subprocess.run(
                [str(self.tam_shell), "tamlinux-shell", "toggle", "fred.monitor"],
                cwd=str(self.cwd),
                env=dock_env,
                capture_output=True,
                text=True,
                timeout=5,
            )
            self.assertEqual(toggle.returncode, 0, toggle.stdout + toggle.stderr)
            self.assertEqual(toggle.stdout.strip(), "ok")

            # Opening fred.monitor invokes staged fred-monitor-layout profile-list,
            # which captures live headless outputs and seeds profiles.json.
            profiles_file = self.state_home / "tamlinux" / "monitor" / "profiles.json"
            self.assertTrue(
                wait_for_path(profiles_file, timeout=5.0),
                f"Monitors panel did not run staged fred-monitor-layout:\n{(self.root / 'tam-dock.log').read_text()}",
            )
            profiles = json.loads(profiles_file.read_text(encoding="utf-8"))
            self.assertEqual(profiles["user"][0]["name"], "Default")
            names = {item["name"] for item in profiles["user"][0]["layout"]}
            self.assertEqual(names, {"HEADLESS-1", "HEADLESS-2"})

            hide = subprocess.run(
                [str(self.tam_shell), "tamlinux-shell", "hide", "fred.monitor"],
                cwd=str(self.cwd),
                env=dock_env,
                capture_output=True,
                text=True,
                timeout=5,
            )
            self.assertEqual(hide.returncode, 0, hide.stdout + hide.stderr)
            self.assertEqual(hide.stdout.strip(), "ok")
        finally:
            dock_proc.terminate()
            try:
                dock_proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                dock_proc.kill()
                dock_proc.wait(timeout=5)
            dock_log.close()

    def test_06_explicit_revert_restores_layout_and_clears_transaction(self):
        self.clear_transaction()
        self.reset_extra_lua()
        baseline = self.read_monitors()
        monitors_lua = self.monitors_lua_path()
        monitors_lua.parent.mkdir(parents=True, exist_ok=True)
        original_lua = (
            "-- user header\n"
            "-- BEGIN fred.monitor managed displays\n"
            "-- END fred.monitor managed displays\n"
            "-- user footer\n"
        )
        monitors_lua.write_text(original_lua, encoding="utf-8")

        proposed = [
            {"name": "HEADLESS-1", "enabled": True, "width": 1280, "height": 720, "refreshRate": 60, "x": 0, "y": 0, "scale": 1.25, "transform": 1},
            {"name": "HEADLESS-2", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 576, "y": 20, "scale": 1.0, "transform": 0},
        ]
        res = self.run_layout(["preview"], proposed)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        preview_body = json.loads(res.stdout)
        self.assertTrue(preview_body["ok"])
        self.assertEqual(preview_body["seconds"], 15)
        token = preview_body["token"]
        self.assertNotEqual(self.read_monitors(), baseline)

        st = self.run_layout(["status"])
        self.assertEqual(st.returncode, 0, st.stdout + st.stderr)
        st_body = json.loads(st.stdout)
        self.assertTrue(st_body["pending"])
        self.assertEqual(st_body["token"], token)

        rev = self.run_layout(["revert", token])
        self.assertEqual(rev.returncode, 0, rev.stdout + rev.stderr)
        rev_body = json.loads(rev.stdout)
        self.assertTrue(rev_body["ok"])
        self.assertEqual(rev_body["action"], "revert")

        self.assertEqual(self.read_monitors(), baseline)
        self.assertFalse(self.transaction_file().exists())
        self.assertEqual(monitors_lua.read_text(encoding="utf-8"), original_lua)
        st_after = json.loads(self.run_layout(["status"]).stdout)
        self.assertFalse(st_after["pending"])

    def test_07_fifteen_second_timeout_automatically_reverts_layout(self):
        self.clear_transaction()
        self.reset_extra_lua()
        baseline = self.read_monitors()

        proposed = [
            {"name": "HEADLESS-1", "enabled": True, "width": 1280, "height": 720, "refreshRate": 60, "x": 0, "y": 0, "scale": 1.5, "transform": 0},
            {"name": "HEADLESS-2", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 853, "y": 0, "scale": 1.0, "transform": 0},
        ]
        started = time.monotonic()
        res = self.run_layout(["preview"], proposed)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        body = json.loads(res.stdout)
        self.assertTrue(body["ok"])
        self.assertEqual(body["seconds"], 15)
        self.assertNotEqual(self.read_monitors(), baseline)

        # Must still be on preview after 2 seconds (guard has not fired prematurely).
        time.sleep(2.0)
        self.assertTrue(self.transaction_file().exists())
        self.assertNotEqual(self.read_monitors(), baseline)

        # Wait for the real 15-second guard timer to revert and clear state.
        deadline = started + 20.0
        reverted = False
        while time.monotonic() < deadline:
            if not self.transaction_file().exists() and self.read_monitors() == baseline:
                reverted = True
                break
            time.sleep(0.25)
        elapsed = time.monotonic() - started
        self.assertTrue(reverted, f"15s guard did not revert within {elapsed:.1f}s; mons={self.read_monitors()}")
        self.assertGreaterEqual(elapsed, 14.0, f"guard reverted too early ({elapsed:.1f}s)")

    def test_08_keep_persists_managed_block_reloads_and_preserves_surroundings_and_profiles(self):
        self.clear_transaction()
        self.reset_extra_lua()
        monitors_lua = self.monitors_lua_path()
        monitors_lua.parent.mkdir(parents=True, exist_ok=True)
        prefix = "-- user prefix comment\nlocal keep_user_var = 42\n"
        suffix = "\n-- user suffix comment\nassert(keep_user_var == 42)\n"
        monitors_lua.write_text(
            prefix
            + "-- BEGIN fred.monitor managed displays\n"
            + "-- old managed rule\n"
            + "-- END fred.monitor managed displays"
            + suffix,
            encoding="utf-8",
        )

        # Save a named user profile before Keep to prove existing saved layouts survive.
        save_prof = self.run_layout(["profile-save", "Desk"])
        self.assertEqual(save_prof.returncode, 0, save_prof.stdout + save_prof.stderr)
        self.assertTrue(json.loads(save_prof.stdout)["ok"])

        proposed = [
            {"name": "HEADLESS-1", "enabled": True, "width": 1280, "height": 720, "refreshRate": 59.95, "x": 0, "y": 0, "scale": 1.25, "transform": 1},
            {"name": "HEADLESS-2", "enabled": True, "width": 1024, "height": 768, "refreshRate": 60, "x": 576, "y": 30, "scale": 1.0, "transform": 0},
        ]
        prev = self.run_layout(["preview"], proposed)
        self.assertEqual(prev.returncode, 0, prev.stdout + prev.stderr)
        token = json.loads(prev.stdout)["token"]

        kept = self.run_layout(["keep", token])
        self.assertEqual(kept.returncode, 0, kept.stdout + kept.stderr)
        kept_body = json.loads(kept.stdout)
        self.assertTrue(kept_body["ok"])
        self.assertEqual(kept_body["action"], "keep")
        self.assertEqual(kept_body["profileWarning"], "")
        backup_path = Path(kept_body["backup"])
        self.assertTrue(backup_path.is_file())
        self.assertEqual(stat.S_IMODE(backup_path.stat().st_mode), 0o600)

        # Verify only the managed block changed and surrounding Lua is preserved byte-for-byte.
        updated = monitors_lua.read_text(encoding="utf-8")
        self.assertTrue(updated.startswith(prefix + "-- BEGIN fred.monitor managed displays\n"))
        self.assertTrue(updated.endswith("-- END fred.monitor managed displays" + suffix))
        self.assertNotIn("-- old managed rule", updated)
        self.assertIn('tp.monitor({ output = "HEADLESS-1", mode = "1280x720@59.95", position = { 0, 0 }, scale = 1.25, transform = 1 })', updated)
        self.assertIn('tp.monitor({ output = "HEADLESS-2", mode = "1024x768@60", position = { 576, 30 }, scale = 1, transform = 0 })', updated)

        # Verify live layout after tam-pane reload matches proposed.
        mons = self.read_monitors()
        self.assertEqual((mons["HEADLESS-1"]["width"], mons["HEADLESS-1"]["height"]), (1280, 720))
        self.assertEqual((mons["HEADLESS-1"]["x"], mons["HEADLESS-1"]["y"]), (0, 0))
        self.assertAlmostEqual(mons["HEADLESS-1"]["scale"], 1.25, places=2)
        self.assertEqual(mons["HEADLESS-1"]["transform"], 1)
        self.assertEqual((mons["HEADLESS-2"]["width"], mons["HEADLESS-2"]["height"]), (1024, 768))
        self.assertEqual((mons["HEADLESS-2"]["x"], mons["HEADLESS-2"]["y"]), (576, 30))

        # Verify transaction cleared and profiles preserved + automatic profiles recorded.
        self.assertFalse(self.transaction_file().exists())
        listing = json.loads(self.run_layout(["profile-list"]).stdout)
        ids = [item["id"] for item in listing["profiles"]]
        self.assertIn("user:Default", ids)
        self.assertIn("user:Desk", ids)
        self.assertIn("automatic:previous", ids)
        self.assertIn("automatic:last-saved", ids)

    def test_09_persistence_and_reload_failure_rollback_and_retry_after_failure(self):
        self.clear_transaction()
        self.reset_extra_lua()
        baseline = self.read_monitors()
        monitors_lua = self.monitors_lua_path()
        monitors_lua.parent.mkdir(parents=True, exist_ok=True)
        profiles_before = self.profiles_path().read_text(encoding="utf-8") if self.profiles_path().exists() else None

        proposed = [
            {"name": "HEADLESS-1", "enabled": True, "width": 1024, "height": 768, "refreshRate": 60, "x": 0, "y": 0, "scale": 1.0, "transform": 0},
            {"name": "HEADLESS-2", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 1024, "y": 0, "scale": 1.0, "transform": 0},
        ]

        # Subcase A: persistence failure (missing managed block markers).
        broken_monitors = "-- no managed block here\n"
        monitors_lua.write_text(broken_monitors, encoding="utf-8")
        prev = self.run_layout(["preview"], proposed)
        self.assertEqual(prev.returncode, 0, prev.stdout + prev.stderr)
        token = json.loads(prev.stdout)["token"]

        fail_persist = self.run_layout(["keep", token])
        self.assertNotEqual(fail_persist.returncode, 0)
        body = json.loads(fail_persist.stdout)
        self.assertFalse(body["ok"])
        self.assertIn("restored previous layout", body["error"])
        self.assertEqual(monitors_lua.read_text(encoding="utf-8"), broken_monitors)
        self.assertEqual(self.read_monitors(), baseline)
        self.assertFalse(self.transaction_file().exists())

        # Subcase B: reload failure (syntax error in included extra.lua) rolls back monitors.lua and live layout.
        good_before = (
            "-- keep me before\n"
            "-- BEGIN fred.monitor managed displays\n"
            "-- previous block\n"
            "-- END fred.monitor managed displays\n"
            "-- keep me after\n"
        )
        monitors_lua.write_text(good_before, encoding="utf-8")
        self.extra_lua_path().write_text("this is invalid lua syntax !!!\n", encoding="utf-8")

        prev2 = self.run_layout(["preview"], proposed)
        self.assertEqual(prev2.returncode, 0, prev2.stdout + prev2.stderr)
        token2 = json.loads(prev2.stdout)["token"]

        fail_reload = self.run_layout(["keep", token2])
        self.assertNotEqual(fail_reload.returncode, 0)
        body2 = json.loads(fail_reload.stdout)
        self.assertFalse(body2["ok"])
        self.assertIn("save verification failed", body2["error"])
        self.assertEqual(monitors_lua.read_text(encoding="utf-8"), good_before)
        self.assertEqual(self.read_monitors(), baseline)
        self.assertFalse(self.transaction_file().exists())
        if profiles_before is not None:
            self.assertEqual(self.profiles_path().read_text(encoding="utf-8"), profiles_before)

        # Subcase C: fix failure condition and retry preview + keep immediately.
        self.reset_extra_lua()
        prev3 = self.run_layout(["preview"], proposed)
        self.assertEqual(prev3.returncode, 0, prev3.stdout + prev3.stderr)
        token3 = json.loads(prev3.stdout)["token"]

        retry_keep = self.run_layout(["keep", token3])
        self.assertEqual(retry_keep.returncode, 0, retry_keep.stdout + retry_keep.stderr)
        self.assertTrue(json.loads(retry_keep.stdout)["ok"])
        updated = monitors_lua.read_text(encoding="utf-8")
        self.assertTrue(updated.startswith("-- keep me before\n-- BEGIN fred.monitor managed displays\n"))
        self.assertTrue(updated.endswith("-- END fred.monitor managed displays\n-- keep me after\n"))
        self.assertIn('output = "HEADLESS-2", mode = "800x600@60", position = { 1024, 0 }', updated)
        mons = self.read_monitors()
        self.assertEqual((mons["HEADLESS-2"]["width"], mons["HEADLESS-2"]["height"]), (800, 600))
        self.assertEqual((mons["HEADLESS-2"]["x"], mons["HEADLESS-2"]["y"]), (1024, 0))
        self.assertFalse(self.transaction_file().exists())

    def _run_disconnect_case(self, action):
        self.clear_transaction()
        self.reset_extra_lua()
        baseline_2 = self.read_monitors()

        monitors_lua = self.monitors_lua_path()
        monitors_lua.parent.mkdir(parents=True, exist_ok=True)
        original_lua = (
            "-- disconnect prefix\n"
            "-- BEGIN fred.monitor managed displays\n"
            "-- END fred.monitor managed displays\n"
            "-- disconnect suffix\n"
        )
        monitors_lua.write_text(original_lua, encoding="utf-8")

        proposed_2 = [
            {"name": "HEADLESS-1", "enabled": True, "width": 1280, "height": 720, "refreshRate": 60, "x": 0, "y": 40, "scale": 1.25, "transform": 1},
            {"name": "HEADLESS-2", "enabled": True, "width": 800, "height": 600, "refreshRate": 60, "x": 576, "y": 0, "scale": 1.0, "transform": 0},
        ]
        prev = self.run_layout(["preview"], proposed_2)
        self.assertEqual(prev.returncode, 0, prev.stdout + prev.stderr)
        token = json.loads(prev.stdout)["token"]

        # Simulate HEADLESS-2 disconnecting mid-preview by pointing the session
        # at a real 1-output headless tam-pane holding HEADLESS-1's preview state.
        existing_sockets = {p.name for p in self.run_dir.glob("wayland-*")}
        disc_log = open(self.root / f"disconnect-tam-pane-{action}.log", "w", encoding="utf-8")
        disc_env = {
            "HOME": str(self.home),
            "PATH": "/usr/bin",
            "XDG_RUNTIME_DIR": str(self.run_dir),
            "XDG_CONFIG_HOME": str(self.config_home),
            "XDG_STATE_HOME": str(self.state_home),
            "WLR_BACKENDS": "headless",
            "WLR_RENDERER": "pixman",
            "WLR_HEADLESS_OUTPUTS": "1",
        }
        disc_proc = subprocess.Popen(
            [str(self.tam_pane)],
            cwd=str(self.cwd),
            env=disc_env,
            stdout=disc_log,
            stderr=subprocess.STDOUT,
        )
        try:
            disc_wl = None
            disc_ipc = None
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline:
                for cand in sorted(self.run_dir.glob("wayland-*")):
                    if cand.name not in existing_sockets and not cand.name.endswith(".lock"):
                        ipc = self.run_dir / "tam-pane" / f"{cand.name}.sock"
                        if ipc.exists():
                            disc_wl = cand.name
                            disc_ipc = ipc
                            break
                if disc_ipc is not None:
                    break
                time.sleep(0.05)
            self.assertIsNotNone(
                disc_ipc,
                f"1-output headless tam-pane did not start; log:\n{(self.root / f'disconnect-tam-pane-{action}.log').read_text()}",
            )

            # Put HEADLESS-1 on the previewed layout in the 1-output compositor.
            set_prev = subprocess.run(
                [str(self.tam_pane_output), "HEADLESS-1,1,1280,720,60000,0,40,1.25,1"],
                cwd=str(self.cwd),
                env={"XDG_RUNTIME_DIR": str(self.run_dir), "WAYLAND_DISPLAY": disc_wl},
                capture_output=True,
                text=True,
                check=True,
                timeout=5,
            )
            self.assertEqual(set_prev.returncode, 0)

            layout_env = self.base_env()
            layout_env["WAYLAND_DISPLAY"] = disc_wl
            layout_env["TAM_PANE_SOCKET"] = str(disc_ipc)

            res = self.run_layout([action, token], env=layout_env)
            body = json.loads(res.stdout)
            if action == "revert":
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertTrue(body["ok"])
                self.assertEqual(body["action"], "revert")
            else:
                self.assertNotEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertFalse(body["ok"])
                self.assertIn("connected outputs changed", body["error"])

            # Surviving HEADLESS-1 must be restored to its exact pre-preview state, config untouched, tx cleared.
            after = self.read_monitors(disc_ipc)
            self.assertEqual(set(after.keys()), {"HEADLESS-1"})
            self.assertEqual(after["HEADLESS-1"]["width"], baseline_2["HEADLESS-1"]["width"])
            self.assertEqual(after["HEADLESS-1"]["height"], baseline_2["HEADLESS-1"]["height"])
            self.assertEqual(after["HEADLESS-1"]["x"], baseline_2["HEADLESS-1"]["x"])
            self.assertEqual(after["HEADLESS-1"]["y"], baseline_2["HEADLESS-1"]["y"])
            self.assertAlmostEqual(after["HEADLESS-1"]["scale"], baseline_2["HEADLESS-1"]["scale"], places=2)
            self.assertEqual(after["HEADLESS-1"]["transform"], baseline_2["HEADLESS-1"]["transform"])
            self.assertEqual(monitors_lua.read_text(encoding="utf-8"), original_lua)
            self.assertFalse(self.transaction_file().exists())
        finally:
            disc_proc.terminate()
            try:
                disc_proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                disc_proc.kill()
                disc_proc.wait(timeout=5)
            disc_log.close()
            # Restore primary 2-output compositor back to baseline for any following test.
            subprocess.run(
                [
                    str(self.tam_pane_output),
                    f"HEADLESS-1,1,{baseline_2['HEADLESS-1']['width']},{baseline_2['HEADLESS-1']['height']},{baseline_2['HEADLESS-1']['refresh'] or 60000},{baseline_2['HEADLESS-1']['x']},{baseline_2['HEADLESS-1']['y']},{baseline_2['HEADLESS-1']['scale']},{baseline_2['HEADLESS-1']['transform']}",
                    f"HEADLESS-2,1,{baseline_2['HEADLESS-2']['width']},{baseline_2['HEADLESS-2']['height']},{baseline_2['HEADLESS-2']['refresh'] or 60000},{baseline_2['HEADLESS-2']['x']},{baseline_2['HEADLESS-2']['y']},{baseline_2['HEADLESS-2']['scale']},{baseline_2['HEADLESS-2']['transform']}",
                ],
                cwd=str(self.cwd),
                env={"XDG_RUNTIME_DIR": str(self.run_dir), "WAYLAND_DISPLAY": "wayland-0"},
                capture_output=True,
                text=True,
                check=False,
                timeout=5,
            )

    def test_10_output_disconnect_during_preview_revert_and_keep(self):
        self._run_disconnect_case("revert")
        self._run_disconnect_case("keep")


if __name__ == "__main__":
    unittest.main(verbosity=2)
