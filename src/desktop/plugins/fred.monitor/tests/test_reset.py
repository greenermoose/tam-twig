import json
import os
import pathlib
import subprocess
import tempfile
import textwrap
import unittest


PLUGIN = pathlib.Path(__file__).resolve().parents[1]
RESET = PLUGIN / "fred-monitor-reset"

# A stand-in for Tamlinux's host directory. Like the real Lua backend, it
# requires its sibling module from its own directory.
COMMANDS = 'return { MODESET = "Modesetting %s with %sHz" }\n'
BACKEND = textwrap.dedent('''
    local dir = arg[0]:match("^(.*)/[^/]+$") or "."
    package.path = dir .. "/?.lua"
    package.cpath = ""
    local compositor_commands = require("compositor_commands")

    local state = os.getenv("FAKE_STATE")
    local op = arg[1]
    if op == "monitors" or op == "monitors-all" then
        print('[{"name":"DP-2","width":1920,"height":1080,"refreshRate":60.0,"x":0,"y":288,"scale":1.25,"dpmsStatus":true,"disabled":false,"availableModes":["1920x1080@60.00Hz","1920x1080@59.94Hz"]}]')
        os.exit(0)
    elseif op == "monitor-rule" then
        local f = assert(io.open(state, "a"))
        f:write(string.format('["%s","%s","%s","%s"]\\n', arg[2], arg[3], arg[4], arg[5]))
        f:close()
        os.exit(0)
    elseif op == "rollinglog" then
        local f = io.open(state, "r")
        if f then
            for line in f:lines() do
                local out, mode = line:match('^%["([^"]+)","([^"]+)"')
                if out and mode then
                    print(string.format(compositor_commands.MODESET, out, mode))
                end
            end
            f:close()
        end
        os.exit(0)
    end
    os.exit(2)
''')


class ResetTests(unittest.TestCase):
    def run_reset(self, host, state):
        env = {
            "PATH": "/usr/bin",
            "HOME": os.environ.get("HOME", "/tmp"),
            "TAMLINUX_COMPOSITOR_COMMANDS": str(host),
            "FAKE_STATE": str(state),
        }
        return subprocess.run(
            ["/usr/bin/bash", str(RESET), "DP-2"],
            env=env,
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )

    def test_reset_imports_the_backend_and_retrains_then_restores(self):
        with tempfile.TemporaryDirectory() as temp:
            host = pathlib.Path(temp) / "host"
            host.mkdir()
            (host / "compositor_commands.lua").write_text(COMMANDS)
            (host / "compositor_backend.lua").write_text(BACKEND)
            state = pathlib.Path(temp) / "rules"
            result = self.run_reset(host, state)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            rules = [json.loads(line) for line in state.read_text().splitlines()]
            self.assertEqual(rules, [
                ["DP-2", "1920x1080@59.94", "0x288", "1.25"],
                ["DP-2", "1920x1080@60.00", "0x288", "1.25"],
            ])

    def test_backend_failure_is_not_reported_as_a_disconnected_monitor(self):
        with tempfile.TemporaryDirectory() as temp:
            host = pathlib.Path(temp) / "host"
            host.mkdir()
            (host / "compositor_commands.lua").write_text('error("broken")\n')
            (host / "compositor_backend.lua").write_text(BACKEND)
            result = self.run_reset(host, pathlib.Path(temp) / "rules")
            self.assertEqual(result.returncode, 1)
            self.assertIn("cannot read monitors", result.stderr)
            self.assertNotIn("not connected", result.stderr)

    def _make_tam_pane_backend(self, host, mode="ok"):
        (host / "compositor_commands.lua").write_text("return {}\n", encoding="utf-8")
        (host / "compositor_backend.lua").write_text(textwrap.dedent(f'''
            local MODE = {mode!r}
            local state_file = os.getenv("FAKE_STATE")
            local log_file = os.getenv("FAKE_LOG")
            local op = arg[1]

            local function load_dpms()
                local f = io.open(state_file, "r")
                if not f then return true end
                local v = (f:read("*a") or ""):match("^%s*(.-)%s*$")
                f:close()
                return v == "on"
            end

            if op == "monitors" or op == "monitors-all" then
                if MODE == "disconnected" then
                    print("[]")
                else
                    local dpms = load_dpms() and "true" or "false"
                    local disabled = (MODE == "disabled") and "true" or "false"
                    print(string.format(
                        '[{{"name":"DP-2","width":1920,"height":1080,"refreshRate":60.0,"x":0,"y":0,"scale":1.0,"dpmsStatus":%s,"disabled":%s,"availableModes":["1920x1080@60.00Hz","1920x1080@59.94Hz"]}}]',
                        dpms, disabled
                    ))
                end
                os.exit(0)
            elseif op == "dpms" then
                local action = arg[3]
                local lf = assert(io.open(log_file, "a"))
                lf:write(string.format("dpms %s %s\\n", arg[2], action))
                lf:close()
                if MODE == "fail-off" and action == "off" then os.exit(1) end
                if MODE == "fail-on" and action == "on" then os.exit(1) end
                if MODE == "stuck-off" and action == "on" then os.exit(0) end
                local sf = assert(io.open(state_file, "w"))
                sf:write(action)
                sf:close()
                os.exit(0)
            elseif op == "monitor-rule" then
                io.stderr:write("monitor-rule unsupported on tam-pane\\n")
                os.exit(2)
            end
            os.exit(2)
        '''), encoding="utf-8")

    def _run_tam_pane_reset(self, host, state, log):
        env = {
            "PATH": "/usr/bin",
            "HOME": os.environ.get("HOME", "/tmp"),
            "TAMLINUX_COMPOSITOR_COMMANDS": str(host),
            "TAM_PANE_SOCKET": "/tmp/fake-tam-pane.sock",
            "FAKE_STATE": str(state),
            "FAKE_LOG": str(log),
        }
        return subprocess.run(
            ["/usr/bin/bash", str(RESET), "DP-2"],
            env=env,
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )

    def test_tam_pane_retrain_uses_verified_dpms_power_cycle(self):
        with tempfile.TemporaryDirectory() as temp:
            host = pathlib.Path(temp) / "host"
            host.mkdir()
            self._make_tam_pane_backend(host, mode="ok")
            state = pathlib.Path(temp) / "dpms.state"
            log = pathlib.Path(temp) / "dpms.log"
            result = self._run_tam_pane_reset(host, state, log)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(log.read_text().splitlines(), ["dpms DP-2 off", "dpms DP-2 on"])
            self.assertEqual(state.read_text().strip(), "on")

    def test_tam_pane_retrain_rejects_unavailable_and_failing_hardware(self):
        for mode, expected_err in (
            ("disabled", "disabled"),
            ("disconnected", "not connected"),
            ("fail-off", "DPMS off failed"),
            ("fail-on", "DPMS wake failed"),
            ("stuck-off", "did not wake"),
        ):
            with self.subTest(mode=mode):
                with tempfile.TemporaryDirectory() as temp:
                    host = pathlib.Path(temp) / "host"
                    host.mkdir()
                    self._make_tam_pane_backend(host, mode=mode)
                    state = pathlib.Path(temp) / "dpms.state"
                    log = pathlib.Path(temp) / "dpms.log"
                    result = self._run_tam_pane_reset(host, state, log)
                    self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                    self.assertIn(expected_err, result.stderr)


if __name__ == "__main__":
    unittest.main()
