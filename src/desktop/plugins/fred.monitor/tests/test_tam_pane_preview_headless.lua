-- Lua port (partial) of test_tam_pane_preview_headless.py.
--
-- The Python original stages tam-pane/tam-stem and drives a live headless
-- Wayland compositor. This port exercises the same fred-monitor-layout
-- paths (preview/keep/revert/status/guard, managed-block persistence,
-- reload verification, disconnect reconciliation) against a fake Lua
-- compositor backend and a fake tam-pane-output helper backed by a state
-- file, via H.run/H.spawn against the staged layout helper. The dock
-- shortcut-route case (test_05) needs the real tam-dock build and is
-- skipped with a reason; the 15-second guard case is shortened by giving
-- the crafted transaction a 1-second deadline.
local H = require("harness")

local PLUGIN = H.ROOT .. "/src/desktop/plugins/fred.monitor"
local T = H.suite("fred.monitor.test_tam_pane_preview_headless")

local FAKE_BACKEND = [==[
local op = arg[1]
local state_path = os.getenv("FAKE_STATE")
local function load_state()
  local f = loadfile(state_path)
  if not f then return {} end
  return f()
end
local function monitors_json(state)
  local out = {}
  for i, m in ipairs(state) do
    out[#out + 1] = string.format(
      '{"id":%d,"name":%q,"width":%s,"height":%s,"refreshRate":%s,"x":%s,"y":%s,"scale":%s,"transform":%s,"focused":%s,"dpmsStatus":true,"disabled":%s,"availableModes":["1920x1080@60.00Hz"]}',
      m.id or (i - 1), m.name, tostring(m.width), tostring(m.height), tostring(m.refreshRate),
      tostring(m.x), tostring(m.y), tostring(m.scale), tostring(m.transform),
      i == 1 and "true" or "false", tostring(m.disabled))
  end
  return "[" .. table.concat(out, ",") .. "]"
end
local function fake_mode()
  local runtime = os.getenv("XDG_RUNTIME_DIR") or ""
  local f = io.open(runtime .. "/fake-mode", "r")
  if not f then return "" end
  local v = f:read("*a") or ""; f:close()
  return (v:gsub("^%s*(.-)%s*$", "%1"))
end
if op == "monitors-all" or op == "monitors" then
  print(monitors_json(load_state()))
elseif op == "reload" then
  os.exit(0)
elseif op == "config-errors" then
  if fake_mode() == "badreload" then print("bad config syntax") else print("no errors") end
elseif op == "monitor-rule" then
  io.stderr:write("monitor-rule unsupported on tam-pane\n")
  os.exit(2)
else
  os.exit(2)
end
]==]

local FAKE_PANE_OUTPUT = [==[#!/usr/bin/lua
local runtime = os.getenv("XDG_RUNTIME_DIR") or "/tmp"
local state_path = runtime .. "/fake-state.lua"
local mode_path = runtime .. "/fake-mode"
local function read_mode()
  local f = io.open(mode_path, "r")
  if not f then return "" end
  local v = f:read("*a") or ""; f:close()
  return (v:gsub("^%s*(.-)%s*$", "%1"))
end
local mode = read_mode()
if mode == "fail" then os.exit(1) end
local corrupt = false
if mode == "corrupt-once" then
  corrupt = true
  local f = assert(io.open(mode_path, "w")); f:write(""); f:close()
end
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
    m.x = tonumber(x) + (corrupt and 5 or 0)
    m.y = tonumber(y)
    m.scale = tonumber(scale); m.transform = tonumber(tr)
  end
end
local parts = { "return {" }
for _, m in ipairs(state) do
  parts[#parts + 1] = string.format(
    '{id=%s,name=%q,width=%s,height=%s,refreshRate=%s,x=%s,y=%s,scale=%s,transform=%s,dpms=true,disabled=%s},',
    tostring(m.id or 0), m.name, tostring(m.width), tostring(m.height), tostring(m.refreshRate),
    tostring(m.x), tostring(m.y), tostring(m.scale), tostring(m.transform),
    tostring(m.disabled))
end
parts[#parts + 1] = "}"
local fh = assert(io.open(state_path, "w"))
fh:write(table.concat(parts, "\n"))
fh:close()
]==]

local BASELINE = {
  { id = 0, name = "HEADLESS-1", width = 1920, height = 1080, refreshRate = 60,
    x = 0, y = 0, scale = 1, transform = 0, dpms = true, disabled = false },
  { id = 1, name = "HEADLESS-2", width = 1920, height = 1080, refreshRate = 60,
    x = 1920, y = 0, scale = 1, transform = 0, dpms = true, disabled = false },
}

local function state_literal(monitors)
  local parts = { "return {" }
  for _, m in ipairs(monitors) do
    parts[#parts + 1] = string.format(
      '{id=%s,name=%q,width=%s,height=%s,refreshRate=%s,x=%s,y=%s,scale=%s,transform=%s,dpms=true,disabled=%s},',
      tostring(m.id or 0), m.name, tostring(m.width), tostring(m.height), tostring(m.refreshRate),
      tostring(m.x), tostring(m.y), tostring(m.scale), tostring(m.transform), tostring(m.disabled))
  end
  parts[#parts + 1] = "}"
  return table.concat(parts, "\n")
end

local function setup()
  local root = H.tmpdir("preview-headless")
  local s = {
    root = root,
    stage = root .. "/stage",
    cwd = root .. "/cwd",
    run = root .. "/run",
    home = root .. "/home",
    config_home = root .. "/home/.config",
    state_home = root .. "/home/.local/state",
  }
  s.bin = s.stage .. "/bin"
  s.plugin = s.stage .. "/share/tamlinux/plugins/fred.monitor"
  s.host = s.stage .. "/share/tamlinux/shell/host"
  for _, d in ipairs({ s.stage, s.cwd, s.run, s.home, s.config_home, s.state_home, s.bin, s.plugin, s.host }) do
    H.mkdirp(d)
  end
  H.chmod("700", s.run)
  local real_home = os.getenv("HOME")
  if real_home and real_home ~= "" and H.exists(real_home .. "/.local/lib/lua/5.5") then
    H.mkdirp(s.home .. "/.local/lib/lua")
    H.run({ "ln", "-sfn", real_home .. "/.local/lib/lua/5.5", s.home .. "/.local/lib/lua/5.5" })
  end
  H.write(s.plugin .. "/fred-monitor-layout", H.read(PLUGIN .. "/fred-monitor-layout"))
  H.chmod("755", s.plugin .. "/fred-monitor-layout")
  H.write(s.host .. "/compositor_commands.lua", "return {}\n")
  H.write(s.host .. "/compositor_backend.lua", FAKE_BACKEND)
  H.write(s.bin .. "/tam-pane-output", FAKE_PANE_OUTPUT)
  H.chmod("755", s.bin .. "/tam-pane-output")
  s.layout_helper = s.plugin .. "/fred-monitor-layout"
  s.tx_file = s.run .. "/tamlinux/monitor/layout-transaction.json"
  s.monitors_lua = s.config_home .. "/tamlinux/tam-pane/monitors.lua"
  s.profiles = s.state_home .. "/tamlinux/monitor/profiles.json"
  return s
end

local function reset_world_impl(s)
  H.write(s.run .. "/fake-state.lua", state_literal(BASELINE))
  H.write(s.run .. "/fake-mode", "")
  if H.exists(s.tx_file) then H.unlink(s.tx_file) end
end
-- reset_world attached in setup below (function defined after setup for clarity)
function setup_with_reset()
  local s = setup()
  s.reset_world = function() reset_world_impl(s) end
  s.reset_world()
  return s
end

local function env_for(s)
  return {
    HOME = s.home, PATH = "/usr/bin",
    XDG_RUNTIME_DIR = s.run, XDG_CONFIG_HOME = s.config_home,
    XDG_STATE_HOME = s.state_home, WAYLAND_DISPLAY = "wayland-0",
    TAM_PANE_SOCKET = s.run .. "/tam-pane/wayland-0.sock",
    TAMLINUX_COMPOSITOR_COMMANDS = s.host,
    TAMLINUX_COMPOSITOR_LIVE_ACTIONS = "1",
    TAMLINUX_BIN = s.bin,
    FAKE_STATE = s.run .. "/fake-state.lua",
  }
end

local function run_layout(s, args, payload)
  local opts = { env = env_for(s), cwd = s.cwd, timeout = 20 }
  if payload ~= nil then opts.input = H.json_encode(payload) end
  return H.run({ s.layout_helper, table.unpack(args) }, opts)
end

local function fake_monitors()
  -- via backend subprocess would need env; tests use state file directly
  return nil
end

local function read_fake_state(s)
  local fn = assert(loadfile(s.run .. "/fake-state.lua"))
  return fn()
end
local function by_name(state)
  local out = {}
  for _, m in ipairs(state) do out[m.name] = m end
  return out
end

local function proposed_layout()
  return {
    H.json_decode(H.json_encode(BASELINE[1])),
    H.json_decode(H.json_encode(BASELINE[2])),
  }
end

T("multi-output mode position scale rotation and enablement", function()
  local s = setup_with_reset()
  local proposed = proposed_layout()
  proposed[1].width = 1280; proposed[1].height = 720; proposed[1].refreshRate = 60
  proposed[1].x = 100; proposed[1].y = 50; proposed[1].scale = 1.25; proposed[1].transform = 1
  proposed[2].enabled = false; proposed[2].width = 0; proposed[2].height = 0; proposed[2].refreshRate = 0
  local res = run_layout(s, { "preview" }, proposed)
  H.eq(res.code, 0, res.out .. res.err)
  local doc = H.json_decode(res.out)
  H.eq(doc.ok, true)
  H.eq(doc.action, "preview")
  H.ok(doc.token ~= nil and doc.token ~= "")
  H.eq(H.exists(s.tx_file), true)
  local st = by_name(read_fake_state(s))
  H.eq(st["HEADLESS-1"].width, 1280)
  H.eq(st["HEADLESS-1"].x, 100)
  H.eq(st["HEADLESS-1"].scale, 1.25)
  H.eq(st["HEADLESS-1"].transform, 1)
  H.eq(st["HEADLESS-2"].disabled, true)
  local status = run_layout(s, { "status" })
  local sdoc = H.json_decode(status.out)
  H.eq(sdoc.ok, true)
  H.eq(sdoc.pending, true)
  H.eq(sdoc.token, doc.token)
end)

T("unknown stale and rejected configurations", function()
  local s = setup_with_reset()
  local status0 = H.json_decode(run_layout(s, { "status" }).out)
  H.eq(status0.pending, false)
  local bad = run_layout(s, { "revert", "bogus-token" })
  H.ok(bad.code ~= 0)
  H.contains(bad.out, "preview transaction not found")
  local badkeep = run_layout(s, { "keep", "bogus-token" })
  H.ok(badkeep.code ~= 0)
  H.contains(badkeep.out, "preview transaction not found")
  local invalid = run_layout(s, { "preview" }, { { name = 'bad"name', enabled = true } })
  H.ok(invalid.code ~= 0)
  H.eq(H.json_decode(invalid.out).ok, false)
end)

T("readback mismatch restores and emits no success", function()
  local s = setup_with_reset()
  H.write(s.run .. "/fake-mode", "corrupt-once")
  local proposed = proposed_layout()
  proposed[1].x = 300
  local res = run_layout(s, { "preview" }, proposed)
  H.ok(res.code ~= 0)
  H.contains(res.out, "readback")
  H.eq(H.json_decode(res.out).ok, false)
  local st = by_name(read_fake_state(s))
  H.eq(st["HEADLESS-1"].x, 0)
  H.eq(H.exists(s.tx_file), false)
end)

T("restoration failure preserves recovery state", function()
  local s = setup_with_reset()
  H.write(s.run .. "/fake-mode", "fail")
  local proposed = proposed_layout()
  proposed[1].x = 300
  local res = run_layout(s, { "preview" }, proposed)
  H.ok(res.code ~= 0)
  H.contains(res.out, "recovery state preserved")
  H.eq(H.exists(s.tx_file), true)
end)

T("shortcut route opens monitors panel", function()
  H.skip("needs staged tam-dock/tam-pane shortcut route; see test_monitor_actions_staged.lua")
end)

T("explicit revert restores layout and clears transaction", function()
  local s = setup_with_reset()
  local proposed = proposed_layout()
  proposed[1].x = 300; proposed[1].scale = 1.5
  local pres = H.json_decode(run_layout(s, { "preview" }, proposed).out)
  H.eq(by_name(read_fake_state(s))["HEADLESS-1"].x, 300)
  local res = run_layout(s, { "revert", pres.token })
  H.eq(res.code, 0, res.out .. res.err)
  H.eq(H.json_decode(res.out).action, "revert")
  H.eq(by_name(read_fake_state(s))["HEADLESS-1"].x, 0)
  H.eq(by_name(read_fake_state(s))["HEADLESS-1"].scale, 1)
  H.eq(H.exists(s.tx_file), false)
end)

T("guard timeout reverts layout", function()
  local s = setup_with_reset()
  -- Craft a transaction expiring in 1s (the real guard uses a 15s deadline;
  -- the mechanism is identical).
  local dir = s.run .. "/tamlinux/monitor"
  H.mkdirp(dir)
  H.chmod("700", dir)
  local tx = {
    token = "guard-tok",
    before = proposed_layout(),
    proposed = proposed_layout(),
    deadline = os.time() + 1,
  }
  tx.proposed[1].x = 300
  H.write(s.tx_file, H.json_encode(tx))
  H.chmod("600", s.tx_file)
  -- Move the live output away from the baseline the guard must restore.
  local moved = proposed_layout(); moved[1].x = 300
  H.write(s.run .. "/fake-state.lua", state_literal(moved))
  local handle = H.spawn({ s.layout_helper, "_guard", "guard-tok" },
    { env = env_for(s), cwd = s.cwd })
  local deadline = H.now() + 8
  local done = false
  while H.now() < deadline do
    if not H.exists(s.tx_file) and by_name(read_fake_state(s))["HEADLESS-1"].x == 0 then
      done = true; break
    end
    H.sleep(0.1)
  end
  handle:cleanup()
  H.eq(done, true, "guard did not revert within deadline")
end)

T("keep persists managed block reloads and preserves surroundings and profiles", function()
  local s = setup_with_reset()
  H.mkdirp(s.config_home .. "/tamlinux/tam-pane")
  H.write(s.monitors_lua, "before\n-- BEGIN fred.monitor managed displays\nold\n-- END fred.monitor managed displays\nafter\n")
  local proposed = proposed_layout()
  proposed[1].x = 300
  local pres = H.json_decode(run_layout(s, { "preview" }, proposed).out)
  local res = run_layout(s, { "keep", pres.token })
  H.eq(res.code, 0, res.out .. res.err)
  local doc = H.json_decode(res.out)
  H.eq(doc.action, "keep")
  H.ok(doc.backup ~= nil and doc.backup ~= "")
  H.eq(H.exists(s.tx_file), false)
  local text = H.read(s.monitors_lua)
  H.eq(text:sub(1, 7), "before\n")
  H.ok(text:sub(-6) == "after\n")
  H.not_contains(text, "\nold\n")
  H.contains(text, 'output = "HEADLESS-1"')
  H.eq(by_name(read_fake_state(s))["HEADLESS-1"].x, 300)
  local profiles = H.json_decode(H.read(s.profiles))
  H.ok(profiles.automatic.previous ~= nil)
  H.ok(profiles.automatic.lastSaved ~= nil)
  H.eq(profiles.automatic.lastSaved[1].x, 300)
end)

T("persistence failure rollback and retry after failure", function()
  local s = setup_with_reset()
  H.mkdirp(s.config_home .. "/tamlinux/tam-pane")
  local original = "before\nno managed block here\nafter\n"
  H.write(s.monitors_lua, original)
  local proposed = proposed_layout()
  proposed[1].x = 300
  local pres = H.json_decode(run_layout(s, { "preview" }, proposed).out)
  local res = run_layout(s, { "keep", pres.token })
  H.ok(res.code ~= 0)
  H.contains(res.out, "restored previous layout")
  H.eq(H.read(s.monitors_lua), original)
  H.eq(by_name(read_fake_state(s))["HEADLESS-1"].x, 0)
  H.eq(H.exists(s.tx_file), false)
end)

T("reload failure restores config and live layout", function()
  local s = setup_with_reset()
  H.mkdirp(s.config_home .. "/tamlinux/tam-pane")
  local original = "before\n-- BEGIN fred.monitor managed displays\nold\n-- END fred.monitor managed displays\nafter\n"
  H.write(s.monitors_lua, original)
  local proposed = proposed_layout()
  proposed[1].x = 300
  local pres = H.json_decode(run_layout(s, { "preview" }, proposed).out)
  H.write(s.run .. "/fake-mode", "badreload")
  local res = run_layout(s, { "keep", pres.token })
  H.ok(res.code ~= 0)
  H.contains(res.out, "save verification failed")
  H.eq(H.read(s.monitors_lua), original)
  H.eq(by_name(read_fake_state(s))["HEADLESS-1"].x, 0)
  H.eq(H.exists(s.tx_file), false)
end)

T("output disconnect during preview revert and keep", function()
  local s = setup_with_reset()
  local proposed = proposed_layout()
  proposed[1].x = 300
  local pres = H.json_decode(run_layout(s, { "preview" }, proposed).out)
  -- HEADLESS-2 disconnects: only HEADLESS-1 remains, at proposed geometry.
  local remaining = { proposed_layout()[1] }
  remaining[1].x = 300
  H.write(s.run .. "/fake-state.lua", state_literal(remaining))
  local res = run_layout(s, { "revert", pres.token })
  H.eq(res.code, 0, res.out .. res.err)
  local st = by_name(read_fake_state(s))
  H.eq(st["HEADLESS-1"].x, 0)
  H.is_nil(st["HEADLESS-2"])
  H.eq(H.exists(s.tx_file), false)
  -- Keep over a disconnect: restored surviving displays, transaction cleared.
  s.reset_world()
  local pres2 = H.json_decode(run_layout(s, { "preview" }, proposed).out)
  H.write(s.run .. "/fake-state.lua", state_literal(remaining))
  local kres = run_layout(s, { "keep", pres2.token })
  H.ok(kres.code ~= 0)
  H.contains(kres.out, "connected outputs changed")
  H.eq(by_name(read_fake_state(s))["HEADLESS-1"].x, 0)
  H.eq(H.exists(s.tx_file), false)
end)

return T
