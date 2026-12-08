--- Argv, parser, and backend checks for the LuaJIT compositor facade.
--- These tests do not run hyprctl or touch a live compositor.
local H = require("harness")

local ROOT = H.ROOT
local DESKTOP = ROOT .. "/src/desktop"
local HOST_DIR = DESKTOP .. "/shell/host"

package.path = HOST_DIR .. "/?.lua;" .. package.path
local commands = require("compositor_commands")
local backend = require("compositor_backend")

local T = H.suite("test_compositor")

local function call(mod, fn, ...)
  local target = mod == "backend" and backend or commands
  local ok, res = pcall(target[fn], ...)
  if ok then
    return { ok = res }
  end
  if type(res) == "table" and res.kind then
    return { error = res.kind, message = res.message }
  end
  return { error = "Error", message = tostring(res) }
end

local function argv(fn, ...)
  local r = call("commands", fn, ...)
  H.is_nil(r.error, fn .. ": " .. (r.message or ""))
  return r.ok
end

local function errclass(fn, ...)
  local r = call("commands", fn, ...)
  H.not_nil(r.error, fn .. " should fail")
  return r
end

T("tam-pane rejects unsupported live monitor rules", function()
  local r = call("backend", "_tam_pane_commands", "monitor-rule", { "DP-1", "disabled" })
  H.eq(r.error, "CompositorCommandError")
end)

T("tam-pane desktop-cycle and move-window map to tam-pane IPC", function()
  local r = call("backend", "_tam_pane_commands", "desktop-cycle", nil)
  H.is_nil(r.error)
  H.eq(r.ok, { "desktop cycle" })
  local argv_r = call("backend", "argv_for", "desktop-state", nil)
  H.is_nil(argv_r.error)
  H.eq(argv_r.ok, { "tam-pane", "msg", "desktop" })
  local mv_stay = call("backend", "_tam_pane_commands", "move-window", { 7, false })
  H.is_nil(mv_stay.error)
  H.eq(mv_stay.ok, { "dispatch tag move 7" })
  local mv_follow = call("backend", "_tam_pane_commands", "move-window", { 3, true })
  H.is_nil(mv_follow.error)
  H.eq(mv_follow.ok, { "dispatch tag move 3", "dispatch tag view 3" })
end)

T("tam-pane monitor readback preserves disabled outputs", function()
  local lines = {
    "monitor\tname=DP-1\tenabled=0\tdpms=0",
    "monitor\tname=DP-2\tenabled=1\tdpms=0",
  }
  local result = call("backend", "_tam_pane_monitors_json", lines)
  H.is_nil(result.error)
  local monitors = H.json_decode(result.ok)
  H.eq(monitors[1].disabled, true)
  H.eq(monitors[2].disabled, false)
  H.eq(monitors[2].dpmsStatus, false)
end)

T("read commands are fixed", function()
  H.eq(argv("binds_argv"), { "/usr/bin/hyprctl", "binds" })
  H.eq(argv("devices_argv"), { "/usr/bin/hyprctl", "-j", "devices" })
  H.eq(argv("monitors_argv"), { "/usr/bin/hyprctl", "-j", "monitors" })
end)

T("focus and dpms commands", function()
  H.eq(argv("focus_workspace_argv", 4),
    { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.focus({ workspace = "4" })' })
  H.eq(argv("focus_output_argv", "DP-1"),
    { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.focus({ monitor = "DP-1" })' })
  H.eq(argv("set_dpms_argv", "HDMI-A-1", false),
    { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.dpms({ action = "off", monitor = "HDMI-A-1" })' })
  H.eq(argv("set_dpms_argv", "eDP-1", "on")[3],
    'hl.dsp.dpms({ action = "on", monitor = "eDP-1" })')
  H.eq(argv("set_dpms_fallback_argv", "DP-1", false),
    { "/usr/bin/hyprctl", "dispatch", "dpms", "off", "DP-1" })
end)

T("focus window by address", function()
  for _, address in ipairs({ "55d1c2a0", "0x55D1C2A0" }) do
    H.eq(argv("focus_window_argv", address),
      { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.focus({ window = "address:0x55d1c2a0" })' },
      address)
  end
  for _, address in ipairs({ "", "0x", "zz", "0x" .. string.rep("f", 17), "1;rm" }) do
    H.eq(errclass("focus_window_argv", address).error, "CompositorCommandError", address)
  end
  H.eq(errclass("focus_window_argv", 12).error, "CompositorCommandError")
  H.eq(errclass("focus_window_argv", nil).error, "CompositorCommandError")
  for _, name in ipairs({ "Slack", "Google Chrome", "org.gnome.Nautilus", "c++-app" }) do
    H.eq(argv("require_app_name", name), name, name)
  end
  for _, name in ipairs({ "", " lead", '"x"', "a(b)", string.rep("a", 65), "x\n" }) do
    H.eq(errclass("require_app_name", name).error, "CompositorCommandError", name)
  end
  H.eq(errclass("require_app_name", nil).error, "CompositorCommandError")
end)

T("rejects bad names and workspaces", function()
  for _, name in ipairs({ "", "DP-1;rm", "../x", "DP 1", string.rep("a", 65), "DP-1\n" }) do
    H.eq(errclass("focus_output_argv", name).error, "CompositorCommandError", name)
    H.eq(errclass("set_dpms_argv", name, true).error, "CompositorCommandError", name)
  end
  for _, ws in ipairs({ true, false, 0, 11, -1, "1", 1.5 }) do
    H.eq(errclass("focus_workspace_argv", ws).error, "CompositorCommandError", H.fmt(ws))
  end
  H.eq(errclass("set_dpms_argv", "DP-1", "disable").error, "CompositorCommandError")
end)

T("keymap and monitor snapshot", function()
  local payload = { keyboards = {
    { name = "extra", active_keymap = "German" },
    { name = "main", main = true, active_keymap = "English (US)" },
  } }
  H.eq(argv("active_keymap", payload), "English (US)")
  H.eq(argv("active_keymap", '{"keyboards": []}'), "")
  H.eq(argv("active_keymap", string.rep("x", commands.DEVICES_LIMIT + 1)), "")
end)

T("keyboards from devices", function()
  local payload = { keyboards = {
    { name = "power-button", layout = "us,de", active_keymap = "English (US)", active_layout_index = 0 },
    { name = "kbd", main = true, layout = "us,de", active_keymap = "German", active_layout_index = 1 },
    { name = "bad name", active_keymap = "x" },
    { name = "nl", active_keymap = "a\nb", active_layout_index = true },
    "not a board",
  } }
  H.eq(argv("keyboards_from", payload), {
    { name = "power-button", layout = "us,de", activeKeymap = "English (US)", activeLayoutIndex = 0, main = false },
    { name = "kbd", layout = "us,de", activeKeymap = "German", activeLayoutIndex = 1, main = true },
    { name = "nl", layout = nil, activeKeymap = "", activeLayoutIndex = 0, main = false },
  })
  local many = { keyboards = {} }
  for i = 1, commands.KEYBOARD_LIMIT + 4 do many.keyboards[i] = { name = "k" .. i } end
  H.eq(#argv("keyboards_from", many), commands.KEYBOARD_LIMIT)
  H.eq(argv("keyboards_from", "not json"), {})
  H.eq(argv("keyboards_from", '{"keyboards": {}}'), {})
  H.eq(argv("keyboards_from", string.rep("x", commands.DEVICES_LIMIT + 1)), {})
end)

T("switch keyboard layout", function()
  H.eq(argv("switch_keyboard_layout_argv", "at-translated-set-2-keyboard"),
    { "/usr/bin/hyprctl", "switchxkblayout", "at-translated-set-2-keyboard", "next" })
  for _, bad in ipairs({ "", "a b", "x;rm", string.rep("a", 65) }) do
    H.eq(errclass("switch_keyboard_layout_argv", bad).error, "CompositorCommandError", bad)
  end
  H.eq(errclass("switch_keyboard_layout_argv", nil).error, "CompositorCommandError")
  H.eq(argv("bounded_description", "HP\n22cwa"), "HP 22cwa")
  H.eq(argv("bounded_description", nil), "")
  H.eq(#argv("bounded_description", string.rep("d", 200)), commands.DESCRIPTION_LIMIT)
  H.eq(argv("snapshot_from_monitors", {
    { name = "HDMI-A-1", focused = false, activeWorkspace = { id = 3 }, dpmsStatus = true },
    { name = "DP-1", focused = true, activeWorkspace = { id = 1 }, dpmsStatus = false },
    { name = "bad name", focused = false, activeWorkspace = { id = 9 } },
    { name = "DP-2", focused = false, activeWorkspace = { id = true } },
  }), { names = { "DP-1", "DP-2", "HDMI-A-1" }, focused = "DP-1", workspaces = { 1, 3 } })
end)

T("module does not launch processes", function()
  local text = H.read(HOST_DIR .. "/compositor_commands.lua")
  H.not_contains(text, "os.execute")
  H.not_contains(text, "io.popen")
  H.not_contains(text, "execve")
end)

T("helper reads and dispatch commands", function()
  H.eq(argv("monitors_all_argv"), { "/usr/bin/hyprctl", "monitors", "all", "-j" })
  H.eq(argv("active_workspace_argv"), { "/usr/bin/hyprctl", "activeworkspace", "-j" })
  H.eq(argv("reload_argv"), { "/usr/bin/hyprctl", "reload" })
  H.eq(argv("config_errors_argv"), { "/usr/bin/hyprctl", "configerrors" })
  H.eq(argv("rollinglog_argv"), { "/usr/bin/hyprctl", "rollinglog" })
  H.eq(argv("dispatch_focus_workspace_argv", 28),
    { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.focus({ workspace = "28" })' })
  H.eq(argv("focus_workspace_fallback_argv", 4),
    { "/usr/bin/hyprctl", "dispatch", "workspace", "4" })
  H.eq(argv("move_window_argv", 6, false),
    { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.window.move({ workspace = "6", follow = false })' })
  H.eq(argv("move_window_fallback_argv", 6, true),
    { "/usr/bin/hyprctl", "dispatch", "movetoworkspace", "6" })
  H.eq(argv("move_workspace_argv", "DP-1"),
    { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.workspace.move({ monitor = "DP-1" })' })
  H.eq(argv("move_workspace_fallback_argv", 4, "HDMI-A-1"),
    { "/usr/bin/hyprctl", "dispatch", "moveworkspacetomonitor", "4", "HDMI-A-1" })
  H.eq(argv("focus_output_fallback_argv", "DP-2"),
    { "/usr/bin/hyprctl", "dispatch", "focusmonitor", "DP-2" })
end)

T("output workspace action is bounded and has no focus fallback", function()
  H.eq(argv("select_output_workspace_argv", 160, "DP-1"),
    { "/usr/bin/hyprctl", "dispatch",
      'hl.dsp.workspace.select({ workspace = "160", monitor = "DP-1" })' })
  for _, ws in ipairs({ 0, 161, true, "special:1", "2; exit" }) do
    H.eq(errclass("select_output_workspace_argv", ws, "DP-1").error,
      "CompositorCommandError", H.fmt(ws))
  end
  H.eq(errclass("select_output_workspace_argv", 5, 'DP-1";exit').error,
    "CompositorCommandError")
  H.eq(argv("batch_argv", { { "select-output-workspace", { 6, "HDMI-A-1" } } }),
    { "/usr/bin/hyprctl", "--batch",
      'dispatch hl.dsp.workspace.select({ workspace = "6", monitor = "HDMI-A-1" })' })
end)

T("batch is built from named steps", function()
  H.eq(argv("batch_argv", {
    { "focus-output", "DP-2" },
    { "focus-workspace", 4 },
    { "move-workspace", "DP-1" },
  }), { "/usr/bin/hyprctl", "--batch",
    'dispatch hl.dsp.focus({ monitor = "DP-2" }); '
    .. 'dispatch hl.dsp.focus({ workspace = "4" }); '
    .. 'dispatch hl.dsp.workspace.move({ monitor = "DP-1" })' })
  H.eq(errclass("batch_argv", {}).error, "CompositorCommandError")
  H.eq(errclass("batch_argv", { { "dispatch", "workspace" } }).error, "CompositorCommandError")
  local steps = {}
  for i = 1, commands.BATCH_LIMIT + 1 do
    steps[i] = { "focus-workspace", 4 }
  end
  H.eq(errclass("batch_argv", steps).error, "CompositorCommandError")
  H.eq(errclass("focus_workspace_argv", 11).error, "CompositorCommandError")
  H.eq(errclass("dispatch_focus_workspace_argv", commands.DISPATCH_WORKSPACE_MAX + 1).error,
    "CompositorCommandError")
end)

T("named workspace move does not depend on focus", function()
  H.eq(argv("move_named_workspace_argv", 5, "DP-1"),
    { "/usr/bin/hyprctl", "dispatch", 'hl.dsp.workspace.move({ workspace = "5", monitor = "DP-1" })' })
  H.eq(argv("batch_argv", {
    { "move-workspace-to", { 2, "DP-1" } },
    { "move-workspace-to", { "3", "HDMI-A-1" } },
  }), { "/usr/bin/hyprctl", "--batch",
    'dispatch hl.dsp.workspace.move({ workspace = "2", monitor = "DP-1" }); '
    .. 'dispatch hl.dsp.workspace.move({ workspace = "3", monitor = "HDMI-A-1" })' })
  for _, bad in ipairs({
    { 0, "DP-1" }, { 99999, "DP-1" },
    { true, "DP-1" }, { 2, 'DP-1" })' },
    { 2 }, "2,DP-1",
  }) do
    H.eq(errclass("batch_argv", { { "move-workspace-to", bad } }).error,
      "CompositorCommandError", H.fmt(bad))
  end
  H.eq(errclass("batch_argv", { { "move-workspace-to", nil } }).error,
    "CompositorCommandError")
end)

T("monitor rule fields are bounded", function()
  H.eq(argv("monitor_rule_text", "DP-1",
    { disabled = false, mode = "2560x1440@59.951", position = "1280x0", scale = 1, transform = 0 }),
    'hl.monitor({ output = "DP-1", mode = "2560x1440@59.951", '
    .. 'position = "1280x0", scale = 1, transform = 0, disabled = false })')
  H.eq(argv("monitor_rule_argv", "HDMI-A-1", { disabled = true }),
    { "/usr/bin/hyprctl", "eval", 'hl.monitor({ output = "HDMI-A-1", disabled = true })' })
  for _, mode in ipairs({ "1920x1080@60", "preferred", "1920x1080@60Hz" }) do
    argv("require_mode", mode)
  end
  for _, bad in ipairs({ "preferred;rm", "1920x1080", "auto", "1920x1080@60 Hz", "" }) do
    H.eq(errclass("require_mode", bad).error, "CompositorCommandError", bad)
  end
  H.eq(errclass("monitor_rule_text", "DP-1",
    { disabled = false, mode = "preferred", position = "1 0", scale = 1 }).error,
    "CompositorCommandError")
end)

local function brun(action, payload, opts)
  opts = opts or {}
  local calls = {}
  local responses = opts.responses or {}
  local idx = 0
  backend._env_override = opts.env or {}
  backend._exec_fn = function(a, env_tbl, timeout)
    idx = idx + 1
    calls[#calls + 1] = { args = a, env = env_tbl, timeout = timeout }
    local resp = responses[idx] or { returncode = 0, stdout = "", stderr = "" }
    return { args = a, returncode = resp.returncode, stdout = resp.stdout, stderr = resp.stderr }
  end
  local ok, res = pcall(backend.run, action, payload, opts.timeout and { timeout = opts.timeout } or nil)
  backend._env_override = nil
  backend._exec_fn = nil
  if ok then
    return { ok = true, result = res, calls = calls }
  end
  return { ok = false, error = type(res) == "table" and res.kind or "Error", calls = calls }
end

T("output targeted action records without touching a compositor", function()
  local r = brun("select-output-workspace", { 5, "DP-1" })
  H.eq(r.ok, true)
  H.eq(r.result.stdout, "recorded\n")
  H.eq(r.calls, {})
  H.eq(call("backend", "argv_for", "select-output-workspace", { 5, "DP-1" }).ok,
    argv("select_output_workspace_argv", 5, "DP-1"))
  H.eq(call("backend", "argv_for", "select-output-workspace", { true, "DP-1" }).error,
    "CompositorCommandError")
end)

T("reads run and mutations record", function()
  local recorded = { returncode = 0, stdout = "{}\n", stderr = "" }
  local r = brun("workspaces", nil, { responses = { recorded } })
  H.eq(r.calls[1].args, { "/usr/bin/hyprctl", "-j", "workspaces" })
  r = brun("monitors", nil, { responses = { recorded } })
  H.eq(r.calls[1].args, { "/usr/bin/hyprctl", "-j", "monitors" })
  H.eq(r.calls[1].env.PATH, "/usr/bin")
  H.is_nil(r.calls[1].env.HOME)
  local dpms_argv = argv("set_dpms_argv", "DP-1", "off")
  r = brun("dpms", { "DP-1", "off" }, { responses = { recorded } })
  H.eq(r.calls, {})
  H.eq(r.result.returncode, 0)
  H.eq(r.result.stdout, "recorded\n")
  H.eq(r.result.args, dpms_argv)
end)

T("live mutation uses the fixed argv", function()
  local r = brun("reload", nil, {
    env = { TAMLINUX_COMPOSITOR_LIVE_ACTIONS = "1" },
    responses = { { returncode = 0, stdout = "ok\n", stderr = "" } },
  })
  H.eq(#r.calls, 1)
  H.eq(r.calls[1].args, argv("reload_argv"))
end)

T("placement remaining budget can shorten but not extend backend timeout", function()
  local r = brun("monitors", nil, {
    timeout = 0.25,
    responses = { { returncode = 0, stdout = "[]", stderr = "" } },
  })
  H.eq(r.calls[1].timeout, 0.25)
  r = brun("monitors", nil, {
    timeout = 90.0,
    responses = { { returncode = 0, stdout = "[]", stderr = "" } },
  })
  H.eq(r.calls[1].timeout, 2.0)
end)

T("backend rejects unknown operations", function()
  local r = brun("dispatch", { "workspace", "1" })
  H.eq(r.error, "CompositorCommandError")
end)
