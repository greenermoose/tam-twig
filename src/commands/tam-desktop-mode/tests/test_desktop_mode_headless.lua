-- LuaJIT port of test_desktop_mode_headless.py (headless tam-pane proof).
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local stem_root = here .. "/../../../.."
local cmd_dir = stem_root .. "/src/commands/tam-desktop-mode"
local root = stem_root
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local helper = dofile(cmd_dir .. "/tam-desktop-mode-helper")
local json = helper.json
local pane_root = os.getenv("TAM_PANE_REPO") or (stem_root .. "/../tam-pane")
do
  local r = P.run({ "realpath", pane_root })
  if r.code == 0 then pane_root = (r.stdout:gsub("\n+$", "")) end
  local r2 = P.run({ "realpath", cmd_dir })
  if r2.code == 0 then cmd_dir = (r2.stdout:gsub("\n+$", "")) end
end

local function realpath(p)
  local r = P.run({ "realpath", p })
  return (r.stdout:gsub("\n+$", ""))
end
local function wait_until(pred, timeout)
  timeout = timeout or 5.0
  local deadline = P.now() + timeout
  while P.now() < deadline do
    local v = pred()
    if v then return v end
    P.sleep(0.05)
  end
  return nil
end
local function parse_fields(text, prefix)
  local out = {}
  for line in (text .. "\n"):gmatch("(.-)\n") do
    if line:sub(1, #prefix + 1) == prefix .. "\t" then
      local fields = {}
      for part in line:sub(#prefix + 2):gmatch("[^\t]+") do
        local k, v = part:match("^([^=]*)=(.*)$")
        if k then fields[k] = v end
      end
      out[#out + 1] = fields
    end
  end
  return out
end
local function parse_tags(text)
  local result = {}
  for _, f in ipairs(parse_fields(text, "tag")) do
    if f.monitor then
      result[f.monitor] = {
        view = tonumber(f.view or "0"),
        occupied = tonumber(f.occupied or "0"),
        focused = tonumber(f.focused or "0"),
      }
    end
  end
  return result
end
local function parse_monitors(text)
  local result = {}
  for _, f in ipairs(parse_fields(text, "monitor")) do
    if f.name then result[f.name] = f end
  end
  return result
end
local function parse_desktop(text)
  local lines = {}
  for line in (text .. "\n"):gmatch("(.-)\n") do if line ~= "" then lines[#lines + 1] = line end end
  local header = {}
  for p in (lines[1] .. "\t"):gmatch("(.-)\t") do header[#header + 1] = p end
  assert(header[1] == "desktop", "unexpected desktop header: " .. text)
  local outputs, windows = {}, {}
  for i = 2, #lines do
    local parts = {}
    for p in (lines[i] .. "\t"):gmatch("(.-)\t") do parts[#parts + 1] = p end
    if parts[1] == "output" then outputs[#outputs + 1] = { name = parts[2], selection = tonumber(parts[3]) }
    elseif parts[1] == "window" then windows[#windows + 1] = { tags = tonumber(parts[1 + 1]), output = parts[3], title = parts[4] } end
  end
  return {
    mode = header[2], count = tonumber(header[3]), output_count = tonumber(header[4]),
    occupied = tonumber(header[5]), omitted = tonumber(header[6]),
    outputs = outputs, windows = windows,
  }
end
local function trim_dm(result)
  return (result.stdout or ""):gsub("^%s+", ""):gsub("%s+$", "")
end
local function mask_to_tag(mask)
  for bitpos = 1, 9 do
    if ((mask or 0) & (1 << (bitpos - 1))) ~= 0 then return bitpos end
  end
  return 0
end

local Session = {}
function Session.new(tmp, config_lua, outputs)
  local self = setmetatable({}, { __index = Session })
  self.tmp = tmp
  self.runtime = tmp .. "/runtime"
  self.config_home = tmp .. "/config"
  self.state_home = tmp .. "/state"
  self.home = tmp .. "/home"
  self.work_cwd = tmp .. "/cwd"
  self.prefix = tmp .. "/prefix"
  for _, d in ipairs({ self.runtime, self.config_home, self.state_home, self.home, self.work_cwd }) do
    local r = P.run({ "mkdir", "-p", d })
    assert(r.code == 0)
  end
  P.run({ "chmod", "700", self.runtime })
  local real_home = os.getenv("HOME")
  if real_home and real_home ~= "" and P.run({ "test", "-d", real_home .. "/.local/lib/lua/5.5" }).code == 0 then
    P.run({ "mkdir", "-p", self.home .. "/.local/lib/lua" })
    P.run({ "ln", "-s", real_home .. "/.local/lib/lua/5.5", self.home .. "/.local/lib/lua/5.5" })
  end
  local staged = P.run({ "make", "-C", cmd_dir, "install", "PREFIX=" .. self.prefix }, { timeout = 30 })
  assert(staged.code == 0, staged.stderr)
  self.pane_bin = pane_root .. "/build/tam-pane"
  if P.run({ "test", "-f", self.pane_bin }).code ~= 0 then
    T.skip("tam-pane binary not found at " .. self.pane_bin)
  end
  self.cfg_path = tmp .. "/tam-pane.lua"
  P.write(self.cfg_path, config_lua)
  local pane_env = {
    PATH = self.prefix .. "/bin:/usr/bin:/bin",
    HOME = self.home,
    XDG_RUNTIME_DIR = self.runtime,
    XDG_CONFIG_HOME = self.config_home,
    XDG_STATE_HOME = self.state_home,
    WLR_BACKENDS = "headless",
    WLR_RENDERER = "pixman",
    WLR_HEADLESS_OUTPUTS = tostring(outputs),
    WLR_LIBINPUT_NO_DEVICES = "1",
  }
  self.env = {}
  for k, v in pairs(pane_env) do self.env[k] = v end
  self.procs = {}
  self.pane_proc = P.spawn({ self.pane_bin, "-c", self.cfg_path }, { env = pane_env, clear_env = true, cwd = self.work_cwd })
  self.procs[#self.procs + 1] = self.pane_proc
  local ready = wait_until(function()
    -- The compositor picks the name: libwayland starts at wayland-0, the
    -- native tam-pane server at wayland-1. The runtime directory is private.
    if not self.wayland then
      local name = (P.run({ "ls", self.runtime }).stdout or ""):match("(wayland%-%d+)")
      if not name then return nil end
      self.wayland = name
      self.wayland_sock = self.runtime .. "/" .. name
      self.sock = self.runtime .. "/tam-pane/" .. name .. ".sock"
      self.env.TAM_PANE_SOCKET = self.sock
      self.env.WAYLAND_DISPLAY = name
    end
    if P.run({ "test", "-e", self.wayland_sock }).code ~= 0 then return nil end
    if P.run({ "test", "-e", self.sock }).code ~= 0 then return nil end
    local res = self:pane_msg("monitors")
    local n = 0
    for _ in pairs(parse_monitors(res.stdout or "")) do n = n + 1 end
    if n >= outputs then return true end
    return nil
  end, 6.0)
  if not ready then
    local log = ""
    pcall(function() log = P.read(self.pane_proc.out_path) .. P.read(self.pane_proc.err_path) end)
    self:close()
    error("headless tam-pane did not start with expected outputs:\n" .. log, 0)
  end
  return self
end
function Session:pane_msg(...)
  local argv = { self.pane_bin, "msg", "-S", self.sock }
  for i = 1, select("#", ...) do argv[#argv + 1] = select(i, ...) end
  return P.run(argv, { env = self.env, clear_env = true, cwd = self.work_cwd, timeout = 5 })
end
function Session:pane_checked(...)
  local r = self:pane_msg(...)
  assert(r.code == 0, "tam-pane msg failed: " .. (r.stderr or "") .. "\n" .. (r.stdout or ""))
  return r
end
function Session:dm(...)
  local argv = { self.prefix .. "/bin/tam-desktop-mode" }
  local extra = nil
  for i = 1, select("#", ...) do
    local a = select(i, ...)
    if type(a) == "table" then
      extra = a
    else argv[#argv + 1] = a end
  end
  local env = {}
  for k, v in pairs(self.env) do env[k] = v end
  if extra and extra.env then for k, v in pairs(extra.env) do env[k] = v end end
  return P.run(argv, { env = env, clear_env = true, cwd = self.work_cwd, timeout = 10 })
end
function Session:spawn_window(title)
  -- A missing terminal fails the test: a skip here once hid lost coverage.
  local terminal = P.run({ "sh", "-c", "command -v tam-last" }).stdout:match("^([^\n]+)")
  if not terminal then error("tam-last is required for the window tests but is not in PATH", 0) end
  -- tam-last has no title option, so the child sets the title with OSC 2.
  local proc = P.spawn({ terminal, "-e", "/bin/sh", "-c",
    [[printf '\033]2;%s\007' "$1"; exec sleep 30]], "sh", title },
    { env = self.env, clear_env = true, cwd = self.work_cwd })
  self.procs[#self.procs + 1] = proc
  local found = wait_until(function()
    local snap = parse_desktop(self:pane_checked("desktop").stdout)
    for _, w in ipairs(snap.windows) do if w.title == title then return true end end
    return nil
  end, 5.0)
  if not found then error("window " .. title .. " did not appear in tam-pane desktop snapshot", 0) end
  return proc
end
function Session:close()
  if self._closed then return end
  self._closed = true
  for i = #self.procs, 1, -1 do
    local p = self.procs[i]
    if p:poll() == nil then p:signal(15) end
  end
  for i = #self.procs, 1, -1 do pcall(function() self.procs[i]:finish() end) end
end

local S = T.suite("tam-desktop-mode-headless")

S.test("single output native and commands", function()
  T.with_tempdir(function(td)
    local sess = Session.new(td, 'tp.monitor{ output = "HEADLESS-1", mode = "1280x720@60", position = "0x0", scale = 1.25 }\n', 1)
    local ok, err = pcall(function()
      local snap = parse_desktop(sess:pane_checked("desktop").stdout)
      T.eq(snap.mode, "-"); T.eq(snap.count, 9); T.eq(snap.output_count, 1)
      local cyc = sess:pane_msg("desktop", "cycle")
      T.neq(cyc.code, 0)
      T.eq(trim_dm(sess:dm("status")), "mac")
      T.eq(trim_dm(sess:dm("indicator")), "M")
      T.eq(json.loads(sess:dm("preferences").stdout).unusedMonitorTimeout, 300)
      local confdir = sess.config_home .. "/tamlinux"
      P.run({ "mkdir", "-p", confdir })
      P.write(confdir .. "/desktop-mode.conf", "unused_monitor_timeout=45\n")
      T.eq(json.loads(sess:dm("preferences").stdout).unusedMonitorTimeout, 45)
      T.eq(json.loads(sess:dm("preferences", { env = { TAMLINUX_DESKTOP_UNUSED_MONITOR_TIMEOUT = "12" } }).stdout).unusedMonitorTimeout, 12)
      local mons = sess:dm("monitors")
      T.eq(mons.code, 0, mons.stderr)
      T.contains(mons.stdout, "Monitor set (1): HEADLESS-1")
      local sw = sess:dm("switch", "3")
      T.eq(sw.code, 0, sw.stderr)
      local tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-1"].view), 3)
    end)
    sess:close()
    if not ok then error(err, 0) end
  end)
end)

local CFG3 = table.concat({
  'tp.monitor{ output = "HEADLESS-1", mode = "1280x720@60", position = "0x0", scale = 1.0 }',
  'tp.monitor{ output = "HEADLESS-2", mode = "1600x900@60", position = "1280x0", scale = 1.25 }',
  'tp.monitor{ output = "HEADLESS-3", mode = "1920x1080@60", position = "2560x0", scale = 1.5 }',
}, "\n") .. "\n"

S.test("native set mirror omarchy and previews", function()
  T.with_tempdir(function(td)
    local sess = Session.new(td, CFG3, 3)
    local ok, err = pcall(function()
      local snap = parse_desktop(sess:pane_checked("desktop").stdout)
      T.eq(snap.mode, "S"); T.eq(snap.count, 3)
      local names = {}
      for _, o in ipairs(snap.outputs) do names[#names + 1] = o.name end
      T.eq(names, { "HEADLESS-1", "HEADLESS-2", "HEADLESS-3" })
      sess:pane_checked("desktop", "select", "2", "HEADLESS-1")
      local tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-1"].view), 4)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 5)
      T.eq(mask_to_tag(tags["HEADLESS-3"].view), 6)
      sess:spawn_window("PreviewAlpha")
      snap = parse_desktop(sess:pane_checked("desktop").stdout)
      T.neq(snap.occupied, 0)
      local found = false
      for _, w in ipairs(snap.windows) do if w.title == "PreviewAlpha" then found = true end end
      T.eq(found, true)
      sess:pane_checked("desktop", "cycle")
      local snap_m = parse_desktop(sess:pane_checked("desktop").stdout)
      T.eq(snap_m.mode, "M"); T.eq(snap_m.count, 9)
      sess:pane_checked("desktop", "select", "3", "HEADLESS-1")
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-1"].view), 3)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 3)
      T.eq(mask_to_tag(tags["HEADLESS-3"].view), 3)
      sess:pane_checked("desktop", "cycle")
      local snap_o = parse_desktop(sess:pane_checked("desktop").stdout)
      T.eq(snap_o.mode, "O"); T.eq(snap_o.count, 9)
      sess:pane_checked("desktop", "select", "7", "HEADLESS-2")
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 7)
      T.neq(mask_to_tag(tags["HEADLESS-1"].view), 7)
      sess:pane_checked("desktop", "cycle")
      T.eq(parse_desktop(sess:pane_checked("desktop").stdout).mode, "S")
    end)
    sess:close()
    if not ok then error(err, 0) end
  end)
end)

S.test("tam-desktop-mode commands overrides split set and dpms", function()
  T.with_tempdir(function(td)
    local sess = Session.new(td, CFG3, 3)
    local ok, err = pcall(function()
      local mon_lua_dir = sess.config_home .. "/tamlinux/tam-pane"
      P.run({ "mkdir", "-p", mon_lua_dir })
      P.write(mon_lua_dir .. "/monitors.lua", CFG3)
      local confdir = sess.config_home .. "/tamlinux"
      P.run({ "mkdir", "-p", confdir })
      P.write(confdir .. "/desktop-mode.conf", 'left_monitor="HEADLESS-2"\nright_monitor="HEADLESS-3"\n')
      local mons = sess:dm("monitors")
      T.eq(mons.code, 0, mons.stderr)
      T.contains(mons.stdout, "Monitor set (3): HEADLESS-1, HEADLESS-2, HEADLESS-3")
      T.contains(mons.stdout, "Topology size: 3")
      T.contains(mons.stdout, "Left endpoint:  HEADLESS-2")
      T.contains(mons.stdout, "Right endpoint: HEADLESS-3")
      T.eq(trim_dm(sess:dm("status")), "mac")
      T.eq(sess:dm("toggle").code, 0); T.eq(trim_dm(sess:dm("status")), "windows")
      T.eq(sess:dm("toggle").code, 0); T.eq(trim_dm(sess:dm("status")), "tamlinux")
      T.eq(sess:dm("toggle").code, 0); T.eq(trim_dm(sess:dm("status")), "mac")
      T.eq(sess:dm("switch", "3").code, 0)
      local tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 3)
      T.eq(sess:dm("switch", "4").code, 0)
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 3)
      T.eq(mask_to_tag(tags["HEADLESS-3"].view), 4)
      T.eq(sess:dm("windows").code, 0)
      local sw2 = sess:dm("switch", "2")
      T.eq(sw2.code, 0, sw2.stderr)
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-1"].view), 4)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 5)
      T.eq(mask_to_tag(tags["HEADLESS-3"].view), 6)
      sess:pane_checked("dispatch", "tag", "view", "9", "HEADLESS-2")
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 9)
      local realign = sess:dm("realign", "HEADLESS-2", "2")
      T.eq(realign.code, 0, realign.stderr)
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-1"].view), 4)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 5)
      T.eq(mask_to_tag(tags["HEADLESS-3"].view), 6)
      sess:pane_checked("dispatch", "monitor", "focus", "HEADLESS-1")
      sess:spawn_window("MoveProbe")
      local ms = sess:dm("move-silent", "3")
      T.eq(ms.code, 0, ms.stderr)
      local snap = parse_desktop(sess:pane_checked("desktop").stdout)
      local probe
      for _, w in ipairs(snap.windows) do if w.title == "MoveProbe" then probe = w end end
      T.eq(mask_to_tag(probe.tags), 7)
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-1"].view), 4)
      T.eq(sess:dm("switch", "3").code, 0)
      local mv = sess:dm("move", "1")
      T.eq(mv.code, 0, mv.stderr)
      snap = parse_desktop(sess:pane_checked("desktop").stdout)
      for _, w in ipairs(snap.windows) do if w.title == "MoveProbe" then probe = w end end
      T.eq(mask_to_tag(probe.tags), 1)
      tags = parse_tags(sess:pane_checked("tags").stdout)
      T.eq(mask_to_tag(tags["HEADLESS-1"].view), 1)
      T.eq(mask_to_tag(tags["HEADLESS-2"].view), 2)
      T.eq(mask_to_tag(tags["HEADLESS-3"].view), 3)
      sess:pane_checked("dispatch", "monitor", "disable", "HEADLESS-2")
      local rec = sess:dm("reconcile")
      T.eq(rec.code, 0, rec.stderr .. rec.stdout)
      local mons_deg = sess:dm("monitors")
      T.contains(mons_deg.stdout, "Monitor set (2): HEADLESS-1, HEADLESS-3")
      T.contains(mons_deg.stdout, '"HEADLESS-1": 0')
      T.contains(mons_deg.stdout, '"HEADLESS-3": 2')
      sess:pane_checked("dispatch", "monitor", "enable", "HEADLESS-2")
      T.eq(sess:dm("reconcile").code, 0)
      local off = sess:dm("dpms-off", "HEADLESS-3")
      T.eq(off.code, 0, off.stderr)
      local mstate = parse_monitors(sess:pane_checked("monitors").stdout)
      T.eq(mstate["HEADLESS-3"].dpms, "0")
      T.neq(mstate["HEADLESS-1"].dpms, "0")
      local on = sess:dm("dpms-on", "HEADLESS-3")
      T.eq(on.code, 0, on.stderr)
      mstate = parse_monitors(sess:pane_checked("monitors").stdout)
      T.eq(mstate["HEADLESS-3"].dpms, "1")
      for _, name in ipairs({ "HEADLESS-1", "HEADLESS-2", "HEADLESS-3" }) do
        T.eq(sess:dm("dpms-off", name).code, 0)
      end
      local rec_dark = sess:dm("reconcile")
      T.eq(rec_dark.code, 0, rec_dark.stderr)
      T.contains(rec_dark.stdout, "deferred: dpms off")
    end)
    sess:close()
    if not ok then error(err, 0) end
  end)
end)

return S
