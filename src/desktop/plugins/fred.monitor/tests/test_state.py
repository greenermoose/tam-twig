import importlib.machinery
import importlib.util
import json
import os
import pathlib
import stat
import subprocess
import tempfile
import unittest


PLUGIN = pathlib.Path(__file__).resolve().parents[1]
LOADER = importlib.machinery.SourceFileLoader("fred_monitor_state", str(PLUGIN / "fred-monitor-state"))
SPEC = importlib.util.spec_from_loader(LOADER.name, LOADER)
STATE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(STATE)


class StateCacheTests(unittest.TestCase):
    def test_runtime_cache_is_private_atomic_and_does_not_follow_symlinks(self):
        with tempfile.TemporaryDirectory() as temp:
            previous = os.environ.get("XDG_RUNTIME_DIR")
            os.environ["XDG_RUNTIME_DIR"] = temp
            try:
                dir_fd = STATE.private_runtime_dir()
                self.assertIsNotNone(dir_fd)
                runtime = pathlib.Path(temp) / "tamlinux" / "monitor"
                self.assertEqual(stat.S_IMODE(runtime.stat().st_mode), 0o700)

                filename = STATE.cache_name("DP-1")
                STATE.write_cache(dir_fd, filename, {"percent": 75, "available": True, "timestamp": 1})
                self.assertEqual(stat.S_IMODE((runtime / filename).stat().st_mode), 0o600)
                self.assertEqual(STATE.read_cache(dir_fd, filename)["percent"], 75)

                victim = pathlib.Path(temp) / "victim.json"
                victim.write_text(json.dumps({"untouched": True}))
                (runtime / filename).unlink()
                (runtime / filename).symlink_to(victim)
                self.assertIsNone(STATE.read_cache(dir_fd, filename))
                STATE.write_cache(dir_fd, filename, {"percent": 80})
                self.assertEqual(json.loads(victim.read_text()), {"untouched": True})
                self.assertFalse((runtime / filename).is_symlink())
                os.close(dir_fd)
            finally:
                if previous is None:
                    os.environ.pop("XDG_RUNTIME_DIR", None)
                else:
                    os.environ["XDG_RUNTIME_DIR"] = previous

    def test_transient_probe_failure_preserves_last_known_brightness_support(self):
        with tempfile.TemporaryDirectory() as temp:
            previous_runtime = os.environ.get("XDG_RUNTIME_DIR")
            original_command = STATE.command_output
            os.environ["XDG_RUNTIME_DIR"] = temp
            try:
                dir_fd = STATE.private_runtime_dir()
                filename = STATE.cache_name("HDMI-A-1")
                STATE.write_cache(dir_fd, filename, {
                    "percent": 90,
                    "available": True,
                    "lastSuccess": True,
                    "timestamp": 1,
                })
                STATE.command_output = lambda *_args, **_kwargs: (_ for _ in ()).throw(
                    subprocess.TimeoutExpired("ddc", 3)
                )
                percent, available = STATE.get_brightness("HDMI-A-1", dir_fd)
                self.assertEqual(percent, 90)
                self.assertTrue(available)
                self.assertTrue(STATE.read_cache(dir_fd, filename)["stale"])
                os.close(dir_fd)
            finally:
                STATE.command_output = original_command
                if previous_runtime is None:
                    os.environ.pop("XDG_RUNTIME_DIR", None)
                else:
                    os.environ["XDG_RUNTIME_DIR"] = previous_runtime

    def test_brightness_runs_the_owned_helper_from_tamlinux_bin(self):
        calls = []
        original_command = STATE.command_output
        saved = {name: os.environ.get(name) for name in ("XDG_RUNTIME_DIR", "TAMLINUX_BIN", "HOME")}
        with tempfile.TemporaryDirectory() as temp:
            try:
                os.environ["XDG_RUNTIME_DIR"] = temp
                STATE.command_output = lambda argv, _timeout: calls.append(argv) or ""
                os.environ["TAMLINUX_BIN"] = "/opt/tamlinux/bin"
                STATE.set_brightness("HDMI-A-1", "90")
                os.environ.pop("TAMLINUX_BIN")
                os.environ["HOME"] = "/home/someone"
                STATE.set_brightness("HDMI-A-1", "80")
            finally:
                STATE.command_output = original_command
                for name, value in saved.items():
                    if value is None:
                        os.environ.pop(name, None)
                    else:
                        os.environ[name] = value
        self.assertEqual(calls[0], [
            "/opt/tamlinux/bin/tam-brightness-display", "--no-osd", "--monitor", "HDMI-A-1", "90%",
        ])
        self.assertEqual(calls[1][1:], ["--no-osd", "--monitor", "HDMI-A-1", "80%"])
        self.assertIn(calls[1][0], {
            "/usr/bin/tamlinux/tam-brightness-display",
            "/usr/lib/tamlinux/current/bin/tam-brightness-display",
            "/usr/bin/tam-brightness-display",
            "/home/someone/.local/bin/tam-brightness-display",
        })

    def test_set_brightness_accepts_silent_success_and_updates_cache(self):
        with tempfile.TemporaryDirectory() as temp:
            previous_runtime = os.environ.get("XDG_RUNTIME_DIR")
            original_command = STATE.command_output
            os.environ["XDG_RUNTIME_DIR"] = temp
            try:
                STATE.command_output = lambda *_args, **_kwargs: ""
                STATE.set_brightness("HDMI-A-1", "90")

                dir_fd = STATE.private_runtime_dir()
                entry = STATE.read_cache(dir_fd, STATE.cache_name("HDMI-A-1"))
                self.assertEqual(entry["percent"], 90)
                self.assertTrue(entry["available"])
                self.assertTrue(entry["lastSuccess"])
                os.close(dir_fd)
            finally:
                STATE.command_output = original_command
                if previous_runtime is None:
                    os.environ.pop("XDG_RUNTIME_DIR", None)
                else:
                    os.environ["XDG_RUNTIME_DIR"] = previous_runtime

    def test_available_and_unavailable_ddc_fixtures_and_staged_prefix(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            stage = root / "stage"
            stage_bin = stage / "bin"
            stage_plugin = stage / "share" / "tamlinux" / "plugins" / "fred.monitor"
            stage_host = stage / "share" / "tamlinux" / "shell" / "host"
            run_dir = root / "run"
            cwd = root / "cwd"
            for d in (stage_bin, stage_plugin, stage_host, run_dir, cwd):
                d.mkdir(parents=True, exist_ok=True)
            run_dir.chmod(0o700)

            staged_state = stage_plugin / "fred-monitor-state"
            staged_state.write_text((PLUGIN / "fred-monitor-state").read_text(encoding="utf-8"), encoding="utf-8")
            staged_state.chmod(0o755)

            (stage_host / "compositor_commands.lua").write_text("return {}\n", encoding="utf-8")
            (stage_host / "compositor_backend.lua").write_text(
                'print(\'['
                '{"id":0,"name":"DP-1","description":"Dell","width":2560,"height":1440,'
                '"refreshRate":60.0,"x":0,"y":0,"scale":1.0,"transform":0,'
                '"focused":true,"dpmsStatus":true,"disabled":false,"availableModes":[]},'
                '{"id":1,"name":"DP-2","description":"NoDDC","width":1920,"height":1080,'
                '"refreshRate":60.0,"x":2560,"y":0,"scale":1.0,"transform":0,'
                '"focused":false,"dpmsStatus":true,"disabled":false,"availableModes":[]}'
                ']\')\n',
                encoding="utf-8",
            )

            log_file = root / "brightness.log"
            fake_bright = stage_bin / "tam-brightness-display"
            fake_bright.write_text(
                "#!/bin/sh\n"
                f"echo \"$*\" >> '{log_file}'\n"
                "mon=''\n"
                "val=''\n"
                "while [ $# -gt 0 ]; do\n"
                "  case \"$1\" in\n"
                "    --no-osd) shift ;;\n"
                "    --monitor) mon=\"$2\"; shift 2 ;;\n"
                "    *) val=\"$1\"; shift ;;\n"
                "  esac\n"
                "done\n"
                "if [ \"$mon\" = 'DP-1' ]; then\n"
                "  if [ -z \"$val\" ]; then echo 68; fi\n"
                "  exit 0\n"
                "fi\n"
                "exit 1\n",
                encoding="utf-8",
            )
            fake_bright.chmod(0o755)

            # Run WITHOUT TAMLINUX_BIN from a separate cwd: must resolve <stage>/bin/tam-brightness-display.
            env = {
                "HOME": str(root / "home"),
                "PATH": "/usr/bin",
                "XDG_RUNTIME_DIR": str(run_dir),
                "TAMLINUX_COMPOSITOR_COMMANDS": str(stage_host),
            }
            res = subprocess.run(
                [str(staged_state)],
                cwd=str(cwd),
                env=env,
                capture_output=True,
                text=True,
                timeout=10,
                check=False,
            )
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            doc = json.loads(res.stdout)
            by_name = {d["name"]: d for d in doc["displays"]}
            self.assertTrue(by_name["DP-1"]["brightnessAvailable"])
            self.assertEqual(by_name["DP-1"]["brightness"], 68)
            self.assertFalse(by_name["DP-2"]["brightnessAvailable"])
            self.assertEqual(by_name["DP-2"]["brightness"], 0)

            # Set brightness on available monitor succeeds and updates cache.
            set_ok = subprocess.run(
                [str(staged_state), "--set-brightness", "DP-1", "82"],
                cwd=str(cwd),
                env=env,
                capture_output=True,
                text=True,
                timeout=10,
                check=False,
            )
            self.assertEqual(set_ok.returncode, 0, set_ok.stdout + set_ok.stderr)
            self.assertEqual(set_ok.stdout.strip(), "82")

            # Set brightness on unavailable monitor fails cleanly.
            set_fail = subprocess.run(
                [str(staged_state), "--set-brightness", "DP-2", "50"],
                cwd=str(cwd),
                env=env,
                capture_output=True,
                text=True,
                timeout=10,
                check=False,
            )
            self.assertNotEqual(set_fail.returncode, 0)


if __name__ == "__main__":
    unittest.main()
