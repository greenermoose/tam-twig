-- Lua port (partial) of test_monitor_actions_staged.py.
--
-- The Python original builds tam-pane, tam-dock and tam-stem into a staging
-- prefix and drives a live headless Wayland session. This port stages the
-- fred.monitor helpers into the same installed layout (<stage>/share/
-- tamlinux/plugins/fred.monitor, <stage>/bin, shell/host) and exercises them
-- against a fake Lua compositor backend plus fake tam-pane-output /
-- tam-brightness-display helpers. The dock open/close and nightlight cases
-- need the real tam-dock/tam-pane builds and are skipped with a reason.
local H = require("harness")

local PLUGIN = H.ROOT .. "/src/desktop/plugins/fred.monitor"
local T = H.suite("fred.monitor.test_monitor_actions_staged")

local FAKE_BACKEND = [==[
local op = arg[1]
local state_path = os.getenv("FAKE_STATE")
local function load_state()
  local f = loadfile(state_path)
  if not f then return {} end
  return f()
end
local function save_state(t)
  local parts = { "return {" }
  for _, m in ipairs(t) do
    parts[#parts + 1] = string.format(
      '{name=%q,width=%s,height=%s,refreshRate=%s,x=%s,y=%s,scale=%s,transform=%s,dpms=%s,disabled=%s},',
      m.name, tostring(m.width), tostring(m.height), tostring(m.refreshRate),
      tostring(m.x), tostring(m.y), tostring(m.scale), tostring(m.transform),
      tostring(m.dpms), tostring(m.disabled))
  end
  parts[#parts + 1] = "}"
  local fh = assert(io.open(state_path, "w"))
  fh:write(table.concat(parts, "\n"))
  fh:close()
end
local function enc(v)
  local t = type(v)
  if t == "table" then
    local p = {}
    for _, x in ipairs(v) do p[#p + 1] = enc(x) end
    return "[" .. table.concat(p, ",") .. "]"
  elseif t == "string" then return string.format("%q", v)
  elseif t == "boolean" then return tostring(v)
  else return tostring(v) end
end
local function monitors_json(state)
  local out = {}
  for _, m in ipairs(state) do
    out[#out + 1] = string.format(
      '{"id":%d,"name":%q,"width":%s,"height":%s,"refreshRate":%s,"x":%s,"y":%s,"scale":%s,"transform":%s,"focused":%s,"dpmsStatus":%s,"disabled":%s,"availableModes":["1920x1080@60.00Hz","1920x1080@59.94Hz"]}',
      m.id or 0, m.name, tostring(m.width), tostring(m.height), tostring(m.refreshRate),
      tostring(m.x), tostring(m.y), tostring(m.scale), tostring(m.transform),
      m.id == 0 and "true" or "false", tostring(m.dpms), tostring(m.disabled))
  end
  return "[" .. table.concat(out, ",") .. "]"
end
if op == "monitors-all" or op == "monitors" then
  print(monitors_json(load_state()))
elseif op == "dpms" then
  local state = load_state()
  local found = nil
  for _, m in ipairs(state) do if m.name == arg[2] then found = m end end
  if not found then os.exit(1) end
  found.dpms = arg[3] == "on"
  save_state(state)
elseif op == "monitor-rule" then
  local log = os.getenv("FAKE_LOG")
  if log then local f = assert(io.open(log, "a")); f:write(table.concat(arg, " ", 2) .. "\n"); f:close() end
elseif op == "reload" then
  os.exit(0)
elseif op == "config-errors" then
  print("no errors")
else
  os.exit(2)
end
]==]

local FAKE_PANE_OUTPUT = [==[#!/usr/bin/lua
local runtime = os.getenv("XDG_RUNTIME_DIR") or "/tmp"
local state_path = runtime .. "/fake-state.lua"
local f = loadfile(state_path)
local state = f and f() or {}
local by_name = {}
for _, m in ipairs(state) do by_name[m.name] = m end
for i = 1, #arg do
  local name, en, w, h, mhz, x, y, scale, tr = arg[i]:match("^([^,]+),(%d+),(%d+),(%d+),(%d+),(%-?%d+),(%-?%d+),([%d.]+),(%d+)$")
  local m = name and by_name[name]
  if m then
    m.disabled = en == "0"
    m.width = tonumber(w); m.height = tonumber(h)
    m.refreshRate = tonumber(mhz) / 1000
    m.x = tonumber(x); m.y = tonumber(y)
    m.scale = tonumber(scale); m.transform = tonumber(tr)
  end
end
local parts = { "return {" }
for _, m in ipairs(state) do
  parts[#parts + 1] = string.format(
    '{name=%q,width=%s,height=%s,refreshRate=%s,x=%s,y=%s,scale=%s,transform=%s,dpms=%s,disabled=%s},',
    m.name, tostring(m.width), tostring(m.height), tostring(m.refreshRate),
    tostring(m.x), tostring(m.y), tostring(m.scale), tostring(m.transform),
    tostring(m.dpms), tostring(m.disabled))
end
parts[#parts + 1] = "}"
local fh = assert(io.open(state_path, "w"))
fh:write(table.concat(parts, "\n"))
fh:close()
]==]

local function stage()
  local root = H.tmpdir("monitor-staged")
  local s = {
    root = root,
    stage = root .. "/stage",
    cwd = root .. "/cwd",
    run = root .. "/run",
    home = root .. "/home",
    state_home = root .. "/home/.local/state",
    config_home = root .. "/home/.config",
  }
  s.plugin = s.stage .. "/share/tamlinux/plugins/fred.monitor"
  s.host = s.stage .. "/share/tamlinux/shell/host"
  s.bin = s.stage .. "/bin"
  for _, d in ipairs({ s.stage, s.cwd, s.run, s.home, s.state_home, s.config_home, s.plugin, s.host, s.bin }) do
    H.mkdirp(d)
  end
  H.chmod("700", s.run)
  for _, name in ipairs({ "fred-monitor-state", "fred-monitor-layout", "fred-monitor-reset" }) do
    H.write(s.plugin .. "/" .. name, H.read(PLUGIN .. "/" .. name))
    H.chmod("755", s.plugin .. "/" .. name)
  end
  H.write(s.host .. "/compositor_commands.lua", "return {}\n")
  H.write(s.host .. "/compositor_backend.lua", FAKE_BACKEND)
  H.write(s.bin .. "/tam-pane-output", FAKE_PANE_OUTPUT)
  H.chmod("755", s.bin .. "/tam-pane-output")
  H.write(s.run .. "/fake-state.lua", [==[
return {
 {id=0,name="HEADLESS-1",width=1920,height=1080,refreshRate=60,x=0,y=0,scale=1,transform=0,dpms=true,disabled=false},
 {id=1,name="HEADLESS-2",width=1920,height=1080,refreshRate=60,x=1920,y=0,scale=1,transform=0,dpms=true,disabled=false},
}
]==])
  -- fake brightness helper: HEADLESS-1 answers 70, others fail
  H.write(s.bin .. "/tam-brightness-display", "#!/bin/sh\n"
    .. "mon=''\nval=''\n"
    .. "while [ $# -gt 0 ]; do\n"
    .. "  case \"$1\" in\n"
    .. "    --no-osd) shift ;;\n"
    .. "    --monitor) mon=\"$2\"; shift 2 ;;\n"
    .. "    *) val=\"$1\"; shift ;;\n"
    .. "  esac\n"
    .. "done\n"
    .. "if [ \"$mon\" = 'HEADLESS-1' ]; then\n"
    .. "  if [ -z \"$val\" ]; then echo 70; fi\n"
    .. "  exit 0\n"
    .. "fi\n"
    .. "exit 1\n")
  H.chmod("755", s.bin .. "/tam-brightness-display")
  s.state_helper = s.plugin .. "/fred-monitor-state"
  s.layout_helper = s.plugin .. "/fred-monitor-layout"
  s.reset_helper = s.plugin .. "/fred-monitor-reset"
  local real_home = os.getenv("HOME")
  if real_home and real_home ~= "" and H.exists(real_home .. "/.local/lib/lua/5.5") then
    H.mkdirp(s.home .. "/.local/lib/lua")
    H.run({ "ln", "-sfn", real_home .. "/.local/lib/lua/5.5", s.home .. "/.local/lib/lua/5.5" })
  end
  return s
end

local function installed_env(s, with_compositor)
  local env = {
    HOME = s.home, PATH = "/usr/bin",
    XDG_RUNTIME_DIR = s.run, XDG_CONFIG_HOME = s.config_home,
    XDG_STATE_HOME = s.state_home, WAYLAND_DISPLAY = "wayland-0",
    TAM_PANE_SOCKET = s.run .. "/tam-pane/wayland-0.sock",
    FAKE_STATE = s.run .. "/fake-state.lua",
  }
  if with_compositor then
    env.TAMLINUX_COMPOSITOR_COMMANDS = s.host
    env.TAMLINUX_COMPOSITOR_LIVE_ACTIONS = "1"
  end
  return env
end

T("staged layout seeds profiles with headless outputs", function()
  local s = stage()
  local env = installed_env(s, true)
  -- Deliberately omit TAMLINUX_BIN: staged layout must resolve <stage>/bin
  -- tam-pane-output from its installed share path (used by profile capture
  -- only indirectly; profile-list reads via the backend).
  local res = H.run({ s.layout_helper, "profile-list" }, { env = env, cwd = s.cwd, timeout = 15 })
  H.eq(res.code, 0, res.out .. res.err)
  local profiles_path = s.state_home .. "/tamlinux/monitor/profiles.json"
  H.ok(H.exists(profiles_path), "profiles.json was not seeded; staged layout did not run")
  local profiles = H.json_decode(H.read(profiles_path))
  local names = {}
  for _, item in ipairs(profiles.user[1].layout) do names[item.name] = true end
  H.eq(names["HEADLESS-1"], true)
  H.eq(names["HEADLESS-2"], true)
end)

T("dpms off wake and unknown output on fake backend", function()
  local s = stage()
  local env = installed_env(s, true)
  local function backend_dpms(name, action)
    return H.run({ "/usr/bin/lua", "-E", s.host .. "/compositor_backend.lua", "dpms", name, action },
      { env = env, cwd = s.cwd, timeout = 5 })
  end
  local function monitors()
    local r = H.run({ "/usr/bin/lua", "-E", s.host .. "/compositor_backend.lua", "monitors-all" },
      { env = env, cwd = s.cwd, timeout = 5 })
    H.eq(r.code, 0, r.out .. r.err)
    local by = {}
    for _, m in ipairs(H.json_decode(r.out)) do by[m.name] = m end
    return by
  end
  H.eq(backend_dpms("HEADLESS-2", "off").code, 0)
  H.eq(monitors()["HEADLESS-1"].dpmsStatus, true)
  H.eq(monitors()["HEADLESS-2"].dpmsStatus, false)
  H.eq(backend_dpms("HEADLESS-2", "on").code, 0)
  H.eq(monitors()["HEADLESS-2"].dpmsStatus, true)
  H.ok(backend_dpms("NONEXISTENT", "off").code ~= 0)
end)

T("link retrain power cycle and unavailable output", function()
  local s = stage()
  local env = installed_env(s, true)
  local ok = H.run({ s.reset_helper, "HEADLESS-2" }, { env = env, cwd = s.cwd, timeout = 15 })
  H.eq(ok.code, 0, ok.out .. ok.err)
  H.contains(ok.out, "Power cycle completed on HEADLESS-2")
  local missing = H.run({ s.reset_helper, "NONEXISTENT" }, { env = env, cwd = s.cwd, timeout = 15 })
  H.ok(missing.code ~= 0)
  H.contains(missing.err, "not connected")
end)

T("ddc brightness available and unavailable fixtures (staged)", function()
  local s = stage()
  local env = installed_env(s, true)
  env.TAMLINUX_BIN = s.bin
  local probe = H.run({ s.state_helper }, { env = env, cwd = s.cwd, timeout = 15 })
  H.eq(probe.code, 0, probe.out .. probe.err)
  local by = {}
  for _, d in ipairs(H.json_decode(probe.out).displays) do by[d.name] = d end
  H.eq(by["HEADLESS-1"].brightnessAvailable, true)
  H.eq(by["HEADLESS-1"].brightness, 70)
  H.eq(by["HEADLESS-2"].brightnessAvailable, false)
  H.eq(by["HEADLESS-2"].brightness, 0)
  local set_ok = H.run({ s.state_helper, "--set-brightness", "HEADLESS-1", "85" },
    { env = env, cwd = s.cwd, timeout = 15 })
  H.eq(set_ok.code, 0, set_ok.out .. set_ok.err)
  H.eq((set_ok.out:gsub("%s+$", "")), "85")
  local set_fail = H.run({ s.state_helper, "--set-brightness", "HEADLESS-2", "50" },
    { env = env, cwd = s.cwd, timeout = 15 })
  H.ok(set_fail.code ~= 0)
end)

T("staged dock panel open close", function()
  H.skip("needs real tam-dock and headless tam-pane builds; dock-side behaviour is covered by tam-twig widget headless tests")
end)

T("display nightlight toggle with installed paths", function()
  H.skip("needs staged tam-toggle-nightlight and live tam-pane; nightlight helper itself is a tam-stem command outside this port")
end)

return T
