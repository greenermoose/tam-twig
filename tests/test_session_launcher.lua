--- Exercise the delivered launcher, gate and watchdog with isolated providers.
local H = require("harness")
local P = require("pydriver")

local ROOT = H.ROOT
local SOURCE = ROOT .. "/src/desktop/session"

local T = H.suite("test_session_launcher")

local PRE = [==[
import importlib.util, json, os, sys
from pathlib import Path
from unittest.mock import patch
def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module
gate = load("wait_stopped", "GATEDIR/wait-stopped.py")
owner = load("session_owner", "GATEDIR/session-owner.py")
]==]
local function with_dirs(s)
  return (s:gsub("GATEDIR", SOURCE):gsub("HOSTDIR", ROOT .. "/src/desktop/shell/host"))
end
PRE = with_dirs(PRE)

local function run(py, args)
  args = args or {}
  return P.eval(PRE .. "prog = " .. H.json_encode(args) .. "\n" .. py,
    { cwd = ROOT })
end

T("ready exports sockets before starting services", function()
  local out = run([==[
import os as _os
saved = dict(_os.environ)
try:
    _os.environ.clear()
    _os.environ.update({"WAYLAND_DISPLAY": "wayland-9", "TAM_PANE_SOCKET": "/tmp/pane"})
    with patch.object(owner.subprocess, "run") as run_mock:
        run_mock.return_value.returncode = 0
        owner.ready()
        calls = [[str(x) for x in c.args[0]] for c in run_mock.call_args_list]
    emit({"calls": calls})
finally:
    _os.environ.clear()
    _os.environ.update(saved)
]==])
  local function has(value)
    for _, v in ipairs(out.calls[1]) do
      if v == value then return true end
    end
    return false
  end
  H.ok(has("WAYLAND_DISPLAY=wayland-9"))
  H.ok(has("TAM_PANE_SOCKET=/tmp/pane"))
  H.eq(out.calls[2][3], "stop")
  local has_portal = false
  for _, v in ipairs(out.calls[3]) do
    if v == "org.freedesktop.impl.portal.desktop.tamlinux" then has_portal = true end
  end
  H.ok(has_portal)
  H.eq(out.calls[4], { "/usr/bin/systemctl", "--user", "start", "tam-pane-session.target" })
end)

T("run sends the compositor's messages to the journal", function()
  local out = run([==[
import os as _os, tempfile
saved = dict(_os.environ)
try:
    _os.environ["XDG_RUNTIME_DIR"] = tempfile.mkdtemp()
    with patch.object(owner.subprocess, "run") as run_mock, \
         patch.object(owner.subprocess, "Popen") as popen_mock, \
         patch.object(owner, "initialize"), patch.object(owner, "clear_environment"):
        run_mock.return_value.returncode = 0
        popen_mock.return_value.poll.return_value = 0
        popen_mock.return_value.returncode = 0
        owner.run(["/usr/bin/tam-pane", "-c", "/cfg/tam-pane.lua"])
        argv = [str(x) for x in popen_mock.call_args.args[0]]
    emit({"argv": argv})
finally:
    _os.environ.clear()
    _os.environ.update(saved)
]==])
  local tail = {}
  local seen = false
  for _, v in ipairs(out.argv) do
    if seen then tail[#tail + 1] = v end
    if v == "--" and not seen then seen = true end
  end
  H.eq(tail, { "/usr/bin/systemd-cat", "--identifier=tam-pane", "--level-prefix=true", "--",
    "/usr/bin/tam-pane", "-c", "/cfg/tam-pane.lua" })
end)

T("ready refuses missing socket without changing user manager", function()
  local out = run([==[
import os as _os
saved = dict(_os.environ)
try:
    _os.environ.clear()
    _os.environ.update({"WAYLAND_DISPLAY": "wayland-9"})
    with patch.object(owner.subprocess, "run") as run_mock:
        try:
            owner.ready()
            emit({"raised": None, "called": run_mock.called})
        except ValueError:
            emit({"raised": "ValueError", "called": run_mock.called})
finally:
    _os.environ.clear()
    _os.environ.update(saved)
]==])
  H.eq(out.raised, "ValueError")
  H.eq(out.called, false)
end)

T("slow stopping session waits and timeout refuses start", function()
  local out = run([==[
now = [0]
def sleep(seconds):
    now[0] += seconds
states = iter([True] * 34 + [False])
gate.wait(lambda: next(states), lambda: now[0], sleep)
first = now[0]
try:
    gate.wait(lambda: True, lambda: now[0], sleep, timeout=2)
    emit({"first": first, "raised": None})
except TimeoutError:
    emit({"first": first, "second": now[0], "raised": "TimeoutError"})
]==])
  H.eq(out.first, 17)
  H.eq(out.raised, "TimeoutError")
  H.eq(out.second, 19)
end)

local function busy(active, pgrep)
  return run([==[
import json as _json, subprocess as _sp
prog_active = prog["active"]
side_effects = [_sp.CompletedProcess([], 0, _json.dumps([{"active": prog_active}]))]
for code in prog.get("pgrep", []):
    side_effects.append(_sp.CompletedProcess([], code, b""))
with patch.object(gate.subprocess, "run", side_effect=side_effects) as run_mock:
    result = gate.busy()
    calls = [[str(x) for x in c.args[0]] for c in run_mock.call_args_list]
emit({"result": result, "calls": calls})
]==], { active = active, pgrep = pgrep })
end

T("deactivating unit and lingering compositor block start", function()
  local cases = {
    { active = "deactivating", pgrep = {}, expected = true },
    { active = "active", pgrep = {}, expected = true },
    { active = "inactive", pgrep = { 0 }, expected = true },
    { active = "inactive", pgrep = { 1, 0 }, expected = true },
    { active = "failed", pgrep = { 1, 1 }, expected = false },
  }
  for i, c in ipairs(cases) do
    local out = busy(c.active, c.pgrep)
    H.eq(out.result, c.expected, "case " .. i)
    if #c.pgrep >= 1 then
      local last = out.calls[2]
      H.eq({ last[#last - 1], last[#last] }, { "-x", "Hyprland" }, "case " .. i)
    end
    if #c.pgrep >= 2 then
      local last = out.calls[3]
      H.eq({ last[#last - 1], last[#last] }, { "-x", "tam-pane" }, "case " .. i)
    end
  end
  local out = run([==[
import json as _json, subprocess as _sp
side_effects = [_sp.CompletedProcess([], 0, _json.dumps([{"active": "inactive"}])),
                _sp.CompletedProcess([], 1, b""),
                _sp.CompletedProcess([], 2, b"")]
with patch.object(gate.subprocess, "run", side_effect=side_effects):
    try:
        gate.busy()
        emit({"raised": None})
    except RuntimeError:
        emit({"raised": "RuntimeError"})
]==])
  H.eq(out.raised, "RuntimeError")
end)

T("provider failure never means stopped", function()
  local out = run([==[
import subprocess as _sp
with patch.object(gate.subprocess, "run", side_effect=_sp.TimeoutExpired("systemctl", 2)):
    try:
        gate.busy()
        emit({"raised": None})
    except _sp.TimeoutExpired:
        emit({"raised": "TimeoutExpired"})
]==])
  H.eq(out.raised, "TimeoutExpired")
end)

T("tam pane session honors path override and falls back to cultivar binary", function()
  local tmp = H.tmpdir("pane launcher ")
  local root = tmp
  local session = root .. "/package/share/tamlinux/session"
  H.mkdirp(session)
  local binary = root .. "/package/bin"
  H.mkdirp(binary)
  local homebin = root .. "/home/.local/bin"
  H.mkdirp(homebin)
  local config = root .. "/config with spaces/tamlinux/session/tam-pane.lua"
  H.mkdirp(root .. "/config with spaces/tamlinux/session")
  H.write(config, "")
  for _, name in ipairs({ "tam-theme-init", "tam-session-init" }) do
    local path = homebin .. "/" .. name
    H.write(path, "#!/bin/sh\nexit 0\n")
    H.chmod("755", path)
  end
  local cultivar_pane = binary .. "/tam-pane"
  H.write(cultivar_pane, "#!/bin/sh\nexit 0\n")
  H.chmod("755", cultivar_pane)
  local local_pane = homebin .. "/tam-pane"
  H.write(local_pane, "#!/bin/sh\nexit 0\n")
  H.chmod("755", local_pane)
  -- The fake owner also reports TAM_PANE_BIN, which session clients use.
  H.write(session .. "/session-owner.py",
    'import json,os,sys\nprint(json.dumps(sys.argv[1:] + [os.environ.get("TAM_PANE_BIN", "")]))\n')
  local start = binary .. "/tam-pane-session"
  H.write(start, H.read(SOURCE .. "/tam-pane-session"))
  H.chmod("755", start)
  local env = { PATH = homebin .. ":/usr/bin:/bin", HOME = root .. "/home",
    XDG_CONFIG_HOME = root .. "/config with spaces" }
  local function make_env(extra)
    local e = {}
    for k, v in pairs(env) do e[k] = v end
    if extra then for k, v in pairs(extra) do e[k] = v end end
    return e
  end
  -- 1. With local development build on PATH, selects local build.
  local r = H.run({ start }, { env = env, timeout = 10 })
  H.eq(r.code, 0, r.err)
  H.eq(H.json_decode(r.out), { "run", local_pane, "-c", config, local_pane })
  -- 2. With TAM_PANE_BIN set, selects explicit override.
  local explicit_pane = root .. "/explicit-tam-pane"
  H.write(explicit_pane, "#!/bin/sh\nexit 0\n")
  H.chmod("755", explicit_pane)
  r = H.run({ start }, { env = make_env({ TAM_PANE_BIN = explicit_pane }),
    timeout = 10 })
  H.eq(r.code, 0, r.err)
  H.eq(H.json_decode(r.out), { "run", explicit_pane, "-c", config, explicit_pane })
  -- 3. After removing local override, falls back to packaged cultivar binary.
  os.remove(local_pane)
  r = H.run({ start }, { env = env, timeout = 10 })
  H.eq(r.code, 0, r.err)
  H.eq(H.json_decode(r.out), { "run", cultivar_pane, "-c", config, cultivar_pane })
  -- 4. If neither local nor cultivar binary is executable, fails closed.
  os.remove(cultivar_pane)
  r = H.run({ start }, { env = env, timeout = 10 })
  H.eq(r.code, 1)
  H.contains(r.err, "Tamlinux tam-pane binary is not installed")
end)

T("systemd user unit contracts for tam pane dock", function()
  local units = ROOT .. "/src/desktop/systemd/user"
  H.ok(not H.exists(units .. "/tamlinux-shell.service"))
  H.ok(not H.exists(units .. "/tamlinux-monitor-watch.service"))
  local dock_unit = H.read(units .. "/tamlinux-dock.service")
  H.contains(dock_unit, "After=graphical-session.target\n")
  H.contains(dock_unit, "PartOf=graphical-session.target\n")
  H.contains(dock_unit, "ConditionEnvironment=WAYLAND_DISPLAY\n")
  H.contains(dock_unit, "Restart=on-failure\n")
  H.contains(dock_unit, "WantedBy=graphical-session.target\n")
end)

T("dock start ignores legacy owner and preserves existing settings", function()
  local tmp = H.tmpdir("dock-start")
  local base = { HOME = tmp, PATH = "/usr/local/bin:/usr/bin" }
  local owner_file = tmp .. "/.config/tamlinux/shell/owner"
  H.mkdirp(tmp .. "/.config/tamlinux/shell")
  H.write(owner_file, "quickshell\n")
  local dock_script = ROOT .. "/src/desktop/shell/host/dock_start.lua"
  local fixture_layout = tmp .. "/fixture-dock-layout.json"
  H.write(fixture_layout, '{"version":1,"left":[],"center":[],"right":[]}\n')
  local luajit = os.getenv("LUAJIT") or "luajit"
  local function dockrun(extra)
    -- Exact environment like the Python suite: no ambient XDG_* leakage.
    local env = { TAMLINUX_DEFAULT_BAR_LAYOUT = fixture_layout }
    for k, v in pairs(base) do env[k] = v end
    for k, v in pairs(extra or {}) do env[k] = v end
    return H.run({ luajit, "-E", dock_script }, { env = env, timeout = 30 })
  end
  -- dock_start rejects relative TAMLINUX_DOCK executables when tam-dock is selected.
  local res_rel = dockrun({ TAMLINUX_SURFACE_OWNER = "tam-dock",
    TAMLINUX_DOCK = "relative/tam-dock" })
  H.eq(res_rel.code, 2, res_rel.err)
  -- dock_start seeds shared layout.json & settings.json and execs --menu-control.
  local fake_dock = tmp .. "/fake-tam-dock"
  local log_file = tmp .. "/dock.log"
  H.write(fake_dock, "#!/bin/sh\n"
    .. "printf '%s\\n' \"$*\" > \"$TEST_DOCK_LOG\"\n"
    .. "printf 'LAYOUT=%s\\n' \"$TAMLINUX_BAR_LAYOUT\" >> \"$TEST_DOCK_LOG\"\n"
    .. "printf 'OMARCHY=%s\\n' \"${OMARCHY_STALE:-unset}\" >> \"$TEST_DOCK_LOG\"\n")
  H.chmod("755", fake_dock)
  local res_run = dockrun({ TAMLINUX_DOCK = fake_dock, TEST_DOCK_LOG = log_file,
    OMARCHY_STALE = "old", TAMLINUX_SURFACE_OWNER = "quickshell" })
  H.eq(res_run.code, 0, res_run.err)
  local logged = H.read(log_file)
  H.contains(logged, "--menu-control\n")
  H.contains(logged, "LAYOUT=" .. tmp .. "/.config/tamlinux/shell/layout.json\n")
  H.contains(logged, "OMARCHY=unset\n")
  local layout = tmp .. "/.config/tamlinux/shell/layout.json"
  local settings = tmp .. "/.config/tamlinux/shell/settings.json"
  H.ok(H.isfile(layout))
  H.ok(H.isfile(settings))
  local preserved = '{"version":1,"entries":{"fred.clock":{}}}\n'
  H.write(settings, preserved)
  local rerun = dockrun({ TAMLINUX_DOCK = fake_dock, TEST_DOCK_LOG = log_file })
  H.eq(rerun.code, 0, rerun.err)
  H.eq(H.read(settings), preserved)
  H.eq(H.read(owner_file), "quickshell\n")
end)
