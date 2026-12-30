-- Shared Lua helpers for tam-shell test suites (port of the Python
-- DesktopHelpers scaffolding): installs commands into a cached prefix,
-- recorder stubs are Lua scripts logging calls as NUL-separated fields
-- name, cwd, display, args...
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. package.path
local P = require("tam_test.process")
local M = {}
M.P = P
M.here = here
local function realpath(p)
  local r = P.run({ "realpath", p })
  return (r.stdout:gsub("\n+$", ""))
end
M.realpath = realpath
M.twig_commands = realpath(here .. "/../..")
M.stem_commands = os.getenv("TAM_STEM_DIR") and (os.getenv("TAM_STEM_DIR") .. "/src/commands") or realpath(M.twig_commands .. "/../../../tam-stem/src/commands")
function M.command_dir(name)
  local own = M.twig_commands .. "/" .. name
  if P.run({ "test", "-d", own }).code == 0 then return own end
  return M.stem_commands .. "/" .. name
end

-- Minimal JSON for tests (decode mostly; encode for string dicts).
local json = {}
json.null = setmetatable({}, { __tostring = function() return "null" end })
local function utf8_cp(cp)
  if cp < 0x80 then return string.char(cp) end
  if cp < 0x800 then return string.char(0xc0 + math.floor(cp / 64), 0x80 + (cp % 64)) end
  if cp < 0x10000 then return string.char(0xe0 + math.floor(cp / 4096), 0x80 + (math.floor(cp / 64) % 64), 0x80 + (cp % 64)) end
  return string.char(0xf0 + math.floor(cp / 262144), 0x80 + (math.floor(cp / 4096) % 64), 0x80 + (math.floor(cp / 64) % 64), 0x80 + (cp % 64))
end
function json.decode(str)
  local pos, len = 1, #str
  local function skip()
    while pos <= len do local b = str:byte(pos); if b == 32 or b == 9 or b == 10 or b == 13 then pos = pos + 1 else break end end
  end
  local parse
  local function pstring()
    pos = pos + 1
    local out = {}
    while pos <= len do
      local c = str:sub(pos, pos)
      if c == '"' then pos = pos + 1; return table.concat(out) end
      if c == "\\" then
        local e = str:sub(pos + 1, pos + 1); pos = pos + 2
        if e == '"' then out[#out+1] = '"'
        elseif e == "\\" then out[#out+1] = "\\"
        elseif e == "/" then out[#out+1] = "/"
        elseif e == "b" then out[#out+1] = "\b"
        elseif e == "f" then out[#out+1] = "\f"
        elseif e == "n" then out[#out+1] = "\n"
        elseif e == "r" then out[#out+1] = "\r"
        elseif e == "t" then out[#out+1] = "\t"
        elseif e == "u" then
          local cp = tonumber(str:sub(pos, pos+3), 16) or 0; pos = pos + 4
          if cp >= 0xd800 and cp <= 0xdbff and str:sub(pos, pos+1) == "\\u" then
            local lo = tonumber(str:sub(pos+2, pos+5), 16) or 0
            if lo >= 0xdc00 and lo <= 0xdfff then cp = 0x10000 + (cp - 0xd800) * 0x400 + (lo - 0xdc00); pos = pos + 6 end
          end
          out[#out+1] = utf8_cp(cp)
        else error("bad escape") end
      else out[#out+1] = c; pos = pos + 1 end
    end
    error("unterminated string")
  end
  parse = function()
    skip()
    local c = str:sub(pos, pos)
    if c == "{" then
      pos = pos + 1; local o = {}
      skip(); if str:sub(pos,pos) == "}" then pos = pos + 1; return o end
      while true do
        skip(); local k = pstring(); skip(); pos = pos + 1
        o[k] = parse(); skip()
        local ch = str:sub(pos, pos)
        if ch == "," then pos = pos + 1 elseif ch == "}" then pos = pos + 1; return o end
      end
    elseif c == "[" then
      pos = pos + 1; local a = {}
      skip(); if str:sub(pos,pos) == "]" then pos = pos + 1; return a end
      while true do
        a[#a+1] = parse(); skip()
        local ch = str:sub(pos, pos)
        if ch == "," then pos = pos + 1 elseif ch == "]" then pos = pos + 1; return a end
      end
    elseif c == '"' then return pstring()
    elseif str:sub(pos, pos+3) == "true" then pos = pos + 4; return true
    elseif str:sub(pos, pos+4) == "false" then pos = pos + 5; return false
    elseif str:sub(pos, pos+3) == "null" then pos = pos + 4; return json.null
    else
      local s = str:match("^%-?%d+%.?%d*[eE][%+%-]?%d+", pos) or str:match("^%-?%d+%.?%d*", pos)
      if not s then error("bad json value") end
      pos = pos + #s; return tonumber(s)
    end
  end
  return parse()
end
function json.encode(v)
  local tv = type(v)
  if v == nil or v == json.null then return "null" end
  if tv == "boolean" then return v and "true" or "false" end
  if tv == "number" then
    if math.floor(v) == v and math.abs(v) < 2^53 then return string.format("%.0f", v) end
    return tostring(v)
  end
  if tv == "string" then
    local out = { '"' }
    for i = 1, #v do
      local c = v:sub(i, i); local b = v:byte(i)
      if c == '"' then out[#out+1] = '\\"'
      elseif c == "\\" then out[#out+1] = "\\\\"
      elseif c == "\n" then out[#out+1] = "\\n"
      elseif c == "\r" then out[#out+1] = "\\r"
      elseif c == "\t" then out[#out+1] = "\\t"
      elseif c == "\b" then out[#out+1] = "\\b"
      elseif c == "\f" then out[#out+1] = "\\f"
      elseif b < 0x20 then out[#out+1] = string.format("\\u%04x", b)
      else out[#out+1] = c end
    end
    out[#out+1] = '"'
    return table.concat(out)
  end
  if tv == "table" then
    local n = #v
    local isarr = n > 0
    if isarr then
      local c = 0
      for k in pairs(v) do if type(k) ~= "number" then isarr = false; break end; c = c + 1 end
      if c ~= n then isarr = false end
    end
    if isarr then
      local parts = {}
      for i = 1, n do parts[i] = json.encode(v[i]) end
      return "[" .. table.concat(parts, ",") .. "]"
    end
    local parts = {}
    for k, val in pairs(v) do parts[#parts + 1] = json.encode(tostring(k)) .. ":" .. json.encode(val) end
    return "{" .. table.concat(parts, ",") .. "}"
  end
  error("json encode unsupported")
end
M.json = json

local STUB_HEAD = [=[
#!/usr/bin/lua5.5
local ffi = require("ffi")
ffi.cdef[[int execvp(const char *path, char *const argv[]); int fork(void); int waitpid(int pid, int *status, int options); void _exit(int status); char *getcwd(char *buf, size_t size);]]
local name = (arg[0] or ""):match("[^/]*$")
local args = {}
for i = 1, #arg do args[i] = arg[i] end
local buf = ffi.new("char[4096]")
local cwd = ffi.C.getcwd(buf, 4096) ~= nil and ffi.string(buf) or ""
local function esc(s)
  s = tostring(s):gsub("\\", "\\\\")
  s = s:gsub("\n", "\\n"):gsub("\r", "\\r")
  return s
end
do
  local f = io.open(os.getenv("TEST_LOG") or "", "ab")
  if f then
    f:write(esc(name) .. "\0" .. esc(cwd) .. "\0" .. esc(os.getenv("WAYLAND_DISPLAY") or ""))
    for _, a in ipairs(args) do f:write("\0" .. esc(a)) end
    f:write("\n"); f:close()
  end
end
local function envget(k, default)
  local v = os.getenv(k)
  if v == nil then return default end
  return v
end
local function joined() return table.concat(args, " ") end
local function exec_wait(argv)
  local cargv = ffi.new("char *[?]", #argv + 1)
  for i, v in ipairs(argv) do cargv[i-1] = ffi.cast("char *", v) end
  local pid = ffi.C.fork()
  if pid == 0 then ffi.C.execvp(argv[1], cargv); ffi.C._exit(127) end
  local st = ffi.new("int[1]")
  ffi.C.waitpid(pid, st, 0)
  if st[0] >= 256 then os.exit(math.floor(st[0] / 256)) end
  os.exit(1)
end
local function jdecode(str)
  local pos, len = 1, #str
  local function skip()
    while pos <= len do local b = str:byte(pos); if b == 32 or b == 9 or b == 10 or b == 13 then pos = pos + 1 else break end end
  end
  local parse
  local function pstring()
    pos = pos + 1
    local out = {}
    while pos <= len do
      local c = str:sub(pos, pos)
      if c == '"' then pos = pos + 1; return table.concat(out) end
      if c == "\\" then
        local e = str:sub(pos + 1, pos + 1); pos = pos + 2
        if e == "n" then out[#out+1] = "\n"
        elseif e == "t" then out[#out+1] = "\t"
        elseif e == "r" then out[#out+1] = "\r"
        elseif e == "b" then out[#out+1] = "\b"
        elseif e == "f" then out[#out+1] = "\f"
        elseif e == "u" then
          local cp = tonumber(str:sub(pos, pos+3), 16) or 0; pos = pos + 4
          if cp < 0x80 then out[#out+1] = string.char(cp)
          elseif cp < 0x800 then out[#out+1] = string.char(0xc0 + math.floor(cp/64), 0x80 + (cp % 64))
          elseif cp < 0x10000 then out[#out+1] = string.char(0xe0 + math.floor(cp/4096), 0x80 + (math.floor(cp/64) % 64), 0x80 + (cp % 64))
          else out[#out+1] = string.char(0xf0 + math.floor(cp/262144), 0x80 + (math.floor(cp/4096) % 64), 0x80 + (math.floor(cp/64) % 64), 0x80 + (cp % 64)) end
        else out[#out+1] = e end
      else out[#out+1] = c; pos = pos + 1 end
    end
    return table.concat(out)
  end
  parse = function()
    skip()
    local c = str:sub(pos, pos)
    if c == "{" then
      pos = pos + 1; local o = {}
      skip(); if str:sub(pos,pos) == "}" then pos = pos + 1; return o end
      while true do
        skip(); local k = pstring(); skip(); pos = pos + 1
        o[k] = parse(); skip()
        local ch = str:sub(pos, pos)
        if ch == "," then pos = pos + 1 elseif ch == "}" then pos = pos + 1; return o end
      end
    elseif c == "[" then
      pos = pos + 1; local a = {}
      skip(); if str:sub(pos,pos) == "]" then pos = pos + 1; return a end
      while true do
        a[#a+1] = parse(); skip()
        local ch = str:sub(pos, pos)
        if ch == "," then pos = pos + 1 elseif ch == "]" then pos = pos + 1; return a end
      end
    elseif c == '"' then return pstring()
    elseif str:sub(pos, pos+3) == "true" then pos = pos + 4; return true
    elseif str:sub(pos, pos+4) == "false" then pos = pos + 5; return false
    elseif str:sub(pos, pos+3) == "null" then pos = pos + 4; return nil
    else
      local s = str:match("^%-?%d+%.?%d*[eE][%+%-]?%d+", pos) or str:match("^%-?%d+%.?%d*", pos)
      pos = pos + #s; return tonumber(s)
    end
  end
  return parse()
end
]=]

local DESKTOP_STUB = STUB_HEAD .. [=[
if name == "tam-dock" then
  local status = tonumber(os.getenv("TEST_DOCK_STATUS") or "0") or 0
  if status ~= 0 then os.exit(status) end
  if args[1] == "menu" and args[2] == "open" then
    local ok, payload = pcall(jdecode, args[3] or "{}")
    if ok and type(payload) == "table" then
      if not os.getenv("TEST_MENU_CANCEL") then
        local f = io.open(payload.selectionFile, "wb")
        if f then f:write(os.getenv("TEST_MENU_SELECTION") or "UTC"); f:close() end
      end
      local df = io.open(payload.doneFile, "wb"); if df then df:close() end
    end
  else
    print(os.getenv("TEST_DOCK_OUTPUT") or "pong")
  end
elseif name == "tam-timezone" then
  if #args == 1 and args[1] == "list-timezones" then print("UTC\nAmerica/New_York")
  else os.exit(tonumber(os.getenv("TEST_TIMEZONE_STATUS") or "0") or 0) end
elseif name == "busctl" then
  print("u 42")
elseif name == "mise" then
  local key = args[1] == "where" and "TEST_MISE_WHERE_STATUS" or "TEST_MISE_USE_STATUS"
  os.exit(tonumber(os.getenv(key) or "0") or 0)
elseif name == "wpctl" then
  os.exit(tonumber(os.getenv("TEST_AUDIO_STATUS") or "0") or 0)
elseif name == "pactl" then
  if #args == 3 and args[1] == "list" and args[2] == "short" and args[3] == "source-outputs" then
    print(os.getenv("TEST_SOURCE_OUTPUTS") or "")
  else
    local ok, responses = pcall(jdecode, os.getenv("TEST_AUDIO_RESPONSES") or "{}")
    local response = nil
    if ok and type(responses) == "table" then response = responses[joined()] end
    if response ~= nil then print(response) end
    os.exit(tonumber(os.getenv("TEST_AUDIO_STATUS") or "0") or 0)
  end
elseif name == "systemctl" then
  if args[2] == "is-active" or args[2] == "is-enabled" then
    local unit = args[#args]
    local active = {}
    for w in (os.getenv("TEST_ACTIVE_UNITS") or ""):gmatch("[^,]+") do active[w] = true end
    local quiet = false
    for _, a in ipairs(args) do if a == "--quiet" then quiet = true end end
    if args[2] == "is-active" and active[unit] then
      if not quiet then print("active") end
      os.exit(0)
    end
    if not quiet then print(args[2] == "is-active" and "inactive" or "disabled") end
    os.exit(1)
  end
elseif name == "pgrep" then
  os.exit(1)
elseif name == "match-machine" then
  -- no-op
elseif name == "ls" then
  if #args == 1 and args[1] == "/usr/lib/lv2/lsp-plugins.lv2/limiter_stereo.ttl" then
    os.exit(tonumber(os.getenv("TEST_LV2_STATUS") or "0") or 0)
  end
elseif name == "sleep" then
  -- no-op
elseif name == "setsid" then
  exec_wait(args)
elseif name == "tam-app" then
  local rest = args
  if args[1] == "-t" and args[2] == "service" then
    rest = {}
    for i = 3, #args do rest[#rest + 1] = args[i] end
  end
  assert(rest[1] == "--")
  local argv = {}
  for i = 2, #rest do argv[#argv + 1] = rest[i] end
  exec_wait(argv)
end
]=]
M.DESKTOP_STUB = DESKTOP_STUB

-- Control stub: desktop stub with systemctl condition changed, then the
-- appended branches from test_control_helpers.py.
local CONTROL_APPEND = [=[
elseif name == "nmcli" then
  local ok, responses = pcall(jdecode, os.getenv("TEST_NM_RESPONSES") or "{}")
  local response = ""
  if ok and type(responses) == "table" then response = responses[joined()] or "" end
  if response ~= "" then io.write(response .. "\n") end
  if args[1] == "connection" and args[2] == "up" and os.getenv("TEST_REASSOC_FAIL") then os.exit(1) end
  if os.getenv("TEST_NM_FAIL") then
    local key = joined()
    if key == "-t -f UUID,TYPE connection show" or key == "-t -e no -f UUID,TYPE connection show" then os.exit(1) end
  end
elseif name == "iw" then
  print(os.getenv("TEST_IW_LINK") or "SSID: Fixture\nfreq: 5180")
elseif name == "ip" then
  print(os.getenv("TEST_ROUTE") or "")
elseif name == "qrencode" then
  local data = io.stdin:read("*a") or ""
  local f = assert(io.open(os.getenv("TEST_QR_PAYLOAD"), "wb")); f:write(data); f:close()
  print("  ##  \n##  ##")
elseif name == "powerprofilesctl" then
  if os.getenv("TEST_POWER_UNAVAILABLE") then os.exit(1) end
  if #args == 1 and args[1] == "list" then print("  performance:\n* balanced:\n  power-saver:")
  elseif #args == 1 and args[1] == "get" then print("balanced")
  else os.exit(tonumber(os.getenv("TEST_POWER_SET_STATUS") or "0") or 0) end
elseif name == "gsettings" then
  local state_path = os.getenv("TEST_GTK_STATE")
  if args[1] == "get" then
    if args[3] == "font-name" then print("'Sans 11'")
    else
      local f = io.open(state_path, "rb")
      if f then local c = f:read("*a"); f:close(); print(c)
      else print("1.0") end
    end
  else
    local status = tonumber(os.getenv("TEST_GTK_STATUS") or "0") or 0
    if status == 0 and not os.getenv("TEST_GTK_LOST_WRITE") then
      local f = assert(io.open(state_path, "wb"))
      f:write(args[1] == "set" and (args[4] or "") or "1.0"); f:close()
    end
    os.exit(status)
  end
elseif name == "dconf" then
  print(os.getenv("TEST_DCONF_VALUE") or "")
elseif name == "pkill" then
  -- no-op
elseif name == "rfkill" then
  os.exit(tonumber(os.getenv("TEST_RFKILL_STATUS") or "0") or 0)
elseif name == "bluetoothctl" then
  if #args == 1 and args[1] == "list" then print("Controller AA:BB:CC:DD:EE:FF Fixture")
  elseif args[1] == "show" then print("Powered: yes") end
elseif name == "hyprctl" then
  print(os.getenv("TEST_TEMPERATURE") or "4000")
elseif name == "tam-pane" then
  if args[1] == "msg" and args[2] == "gamma" then
    print("gamma\ttemperature=" .. (os.getenv("TEST_TEMPERATURE") or "4000"))
  end
elseif name == "upower" then
  if args[1] == "-e" then print("/org/freedesktop/UPower/devices/battery_BAT0")
  else print("native-path: BAT0\npercentage: 80%\nenergy-full: 50 Wh\nenergy-rate: 0.1 W\nstate: pending-charge") end
elseif name == "curl" then
  print(os.getenv("TEST_CURL_OUTPUT") or "Fixture City, Country")
elseif name == "systemctl" then
  if args[1] == "is-active" then print("active") end
elseif name == "cp" then
  if os.getenv("TEST_COPY_FAIL") then os.exit(1) end
  local argv = { os.getenv("TEST_REAL_CP") }
  for _, a in ipairs(args) do argv[#argv + 1] = a end
  exec_wait(argv)
]=]
local control_src = DESKTOP_STUB:gsub('elseif name == "systemctl" then', 'elseif name == "systemctl" and args[1] ~= "is-active" then', 1)
local tail_pos = control_src:match("^.*()\nend\n$")
assert(tail_pos, "desktop stub tail not found")
local CONTROL_STUB = control_src:sub(1, tail_pos - 1) .. "\n" .. CONTROL_APPEND .. "end\n"
M.CONTROL_STUB = CONTROL_STUB

local DISPLAY_STUB = STUB_HEAD .. [=[
if name == "tam-pane" then
  if args[1] == "msg" and args[2] == "monitors" then
    local ok, monitors = pcall(jdecode, os.getenv("TEST_MONITORS") or "[]")
    if ok and type(monitors) == "table" then
      for _, m in ipairs(monitors) do
        local en = m.disabled and 0 or 1
        local dpms = (m.dpmsStatus == nil or m.dpmsStatus) and 1 or 0
        local foc = m.focused and 1 or 0
        print(string.format("monitor\tname=%s\tenabled=%d\tdpms=%d\tfocused=%d\tscale=%s", m.name, en, dpms, foc, m.scale or 1))
      end
    end
  elseif args[1] == "msg" and args[2] == "lock" then
    os.exit(tonumber(os.getenv("TEST_LOCK_STATUS") or "0") or 0)
  elseif args[1] == "msg" and args[2] == "lock_state" then
    if os.getenv("TEST_LOCKED") then print("lock\tlocked=1\tactive=1\tlocker_running=1\tsurfaces=1\toutputs=1")
    else print("lock\tlocked=0\tactive=0\tlocker_running=0\tsurfaces=0\toutputs=1") end
  elseif args[1] == "msg" and args[2] == "dispatch" then
    os.exit(tonumber(os.getenv("TEST_PANE_STATUS") or "0") or 0)
  end
elseif name == "hyprctl" then
  if args[1] == "monitors" then print(os.getenv("TEST_MONITORS") or "")
  elseif args[1] == "activewindow" then print('{"class":"fixture"}')
  else os.exit(tonumber(os.getenv("TEST_HYPR_STATUS") or "0") or 0) end
elseif name == "brightnessctl" then
  if args[#args] == "max" then print(os.getenv("TEST_MAX") or "100")
  elseif args[#args] == "get" then print("40")
  elseif args[#args] == "-m" then print("fixture,backlight,40," .. (os.getenv("TEST_BRIGHTNESS") or "40") .. "%,100")
  else os.exit(tonumber(os.getenv("TEST_BRIGHTNESS_STATUS") or "0") or 0) end
elseif name == "ddcutil" then
  local has_detect, has_getvcp = false, false
  for _, a in ipairs(args) do if a == "detect" then has_detect = true end; if a == "getvcp" then has_getvcp = true end end
  if has_detect then print("I2C bus: /dev/i2c-7\nDRM connector: card0-DP-2")
  elseif has_getvcp then print("VCP 10 C 40 100")
  else os.exit(tonumber(os.getenv("TEST_DDC_STATUS") or "0") or 0) end
elseif name == "pidof" then
  os.exit(os.getenv("TEST_LOCKED") and 0 or 1)
elseif name == "pgrep" then
  local has_t = false
  for _, a in ipairs(args) do if a == "-t" then has_t = true end end
  os.exit((os.getenv("TEST_EFFECT_RUNNING") and has_t) and 0 or 1)
elseif name == "pidwait" then
  os.exit(1)
elseif name == "pkill" then
  -- no-op
elseif name == "setsid" then
  -- no-op in display stub, but still exec when given a command like python pass? python: pass (returns)
elseif name == "busctl" then
  if args[1] == "get-property" then print('s ""')
  elseif joined():find("CanSuspendThenHibernate", 1, true) then print(os.getenv("TEST_CAN_HIBERNATE") or 's "yes"')
  else print("t 5000000") end
elseif name == "systemctl" then
  -- no-op
elseif name == "logger" then
  io.stdin:read("*a")
elseif name == "xdg-terminal-exec" then
  print("foot.desktop")
end
]=]
M.DISPLAY_STUB = DISPLAY_STUB

M.DESKTOP_NAMES = { "tam-shell", "tam-menu-select", "tam-menu-timezone", "tam-agent",
  "tam-default-agent", "tam-launch-floating-terminal-with-presentation",
  "tam-audio-input-set-default", "tam-audio-output-set-default",
  "tam-audio-output-sink", "tam-audio-sink-availability", "tam-audio-tuning",
  "tam-hw-match", "tam-restart-audio", "tam-osd",
  "tam-audio-output-volume", "tam-audio-output-switch",
  "tam-cmd-present", "tam-launch-tui", "tam-notification-send",
  "tam-restart-shell" }
M.DISPLAY_NAMES = { "tam-brightness-display", "tam-brightness-display-ddc", "tam-brightness-display-apple",
  "tam-brightness-keyboard", "tam-brightness-keyboard-mute", "tam-hw-display",
  "tam-monitor-focused", "tam-monitor-focused-apple", "tam-system-lock",
  "tam-system-sleep-lock", "tam-system-wake", "tam-suspend-unless-stay-awake",
  "tam-monitor-clamshell", "tam-monitor-laptop", "tam-monitor-internal",
  "tam-monitor-external-active",
  "tam-hw-clamshell", "tam-toggle", "tam-toggle-enabled", "tam-hw-laptop-closed",
  "tam-hw-external-monitors", "tam-toggle-idle", "tam-settings-preserve" }

local installed_prefix = nil
local installed_names = {}
function M.install_prefix(names)
  if not installed_prefix then
    installed_prefix = P.tmpdir("tam-shell-install")
    -- tam-stem commands load libtam's shared Lua modules, which Grow stages.
    local lua_dir = installed_prefix .. "/usr/share/tamlinux/lua"
    assert(P.run({ "mkdir", "-p", lua_dir }).code == 0)
    local copied = P.run({ "cp", "-r", realpath(M.twig_commands .. "/../../../libtam/lua/tam"), lua_dir })
    assert(copied.code == 0, "stage libtam lua failed: " .. (copied.stderr or ""))
  end
  local prefix = installed_prefix .. "/usr"
  for _, name in ipairs(names or {}) do
    if not installed_names[name] then
      local r = P.run({ "make", "install", "PREFIX=" .. prefix }, { cwd = M.command_dir(name), timeout = 60 })
      assert(r.code == 0, "install " .. name .. " failed: " .. (r.stderr or ""))
      installed_names[name] = true
    end
  end
  -- tam-menu installed from product desktop/menu (desktop suite setupClass)
  local menu_src = root .. "/src/desktop/menu/tam-menu"
  if not installed_names["tam-menu"] and P.run({ "test", "-f", menu_src }).code == 0 then
    P.run({ "mkdir", "-p", prefix .. "/bin" })
    P.run({ "cp", menu_src, prefix .. "/bin/tam-menu" })
    P.run({ "chmod", "755", prefix .. "/bin/tam-menu" })
    installed_names["tam-menu"] = true
  end
  return prefix
end
local COREUTILS = { "readlink", "ls", "grep", "head", "timeout", "mktemp",
  "rm", "cat", "sleep", "perl", "basename", "jq", "date", "cp",
  "touch", "cmp", "install", "sed", "rmdir", "id",
  "find", "sha1sum", "cut", "dirname", "mkdir", "mv", "awk" }
-- Program paths do not change during a run: resolve each name once.
local resolved = {}
local function resolve(progs)
  local missing = {}
  for _, prog in ipairs(progs) do
    if not resolved[prog] then missing[#missing + 1] = prog end
  end
  if #missing > 0 then
    local argv = { "sh", "-c", 'for p; do command -v "$p" || echo "!$p"; done', "sh" }
    for _, prog in ipairs(missing) do argv[#argv + 1] = prog end
    local lines = P.run(argv).stdout
    local i = 0
    for line in lines:gmatch("[^\n]+") do
      i = i + 1
      assert(line:sub(1, 1) ~= "!", "Helper tests require " .. missing[i])
      resolved[missing[i]] = line
    end
    assert(i == #missing, "Helper tests could not resolve " .. table.concat(missing, " "))
  end
end
-- One ln call links every program into bin; command -v returns a path
-- whose basename is the program name, so each link keeps its name.
local function link_programs(progs, bin)
  resolve(progs)
  local argv = { "ln", "-sf", "--" }
  for _, prog in ipairs(progs) do argv[#argv + 1] = resolved[prog] end
  argv[#argv + 1] = bin .. "/"
  local r = P.run(argv)
  assert(r.code == 0, "linking helper programs failed: " .. r.stderr)
end
function M.make_ctx(root_dir, opts)
  opts = opts or {}
  local prefix = M.install_prefix(opts.install_names or M.DESKTOP_NAMES)
  local bin = root_dir .. "/bin"
  local home = root_dir .. "/home"
  local config = root_dir .. "/config"
  -- immutable shell fixture (managed_shell symlink under share)
  local real_shell = root_dir .. "/immutable-shell"
  P.run({ "mkdir", "-p", bin, home, root_dir .. "/runtime", real_shell, root_dir .. "/share/tamlinux" })
  local real_home = os.getenv("HOME")
  if real_home and real_home ~= "" and P.run({ "test", "-d", real_home .. "/.local/lib/lua/5.5" }).code == 0 then
    P.run({ "mkdir", "-p", home .. "/.local/lib/lua" })
    P.run({ "ln", "-sfn", real_home .. "/.local/lib/lua/5.5", home .. "/.local/lib/lua/5.5" })
  end
  P.write(real_shell .. "/shell.qml", "")
  P.run({ "ln", "-sfn", real_shell, root_dir .. "/share/tamlinux/shell" })
  local progs = {}
  for _, prog in ipairs(COREUTILS) do progs[#progs + 1] = prog end
  for _, prog in ipairs(opts.extra_coreutils or {}) do progs[#progs + 1] = prog end
  link_programs(progs, bin)
  local env = {
    HOME = home, XDG_CONFIG_HOME = config,
    XDG_DATA_HOME = root_dir .. "/share",
    XDG_RUNTIME_DIR = root_dir .. "/runtime",
    XDG_CACHE_HOME = root_dir .. "/cache",
    TMPDIR = root_dir, WAYLAND_DISPLAY = "wayland-test",
    PATH = prefix .. "/bin:" .. bin,
    TEST_LOG = root_dir .. "/calls",
    LUA_CPATH_5_5 = os.getenv("LUA_CPATH_5_5"),
  }
  if opts.env then for k, v in pairs(opts.env) do env[k] = v end end
  local ctx = { root = root_dir, temp = root_dir, bin = bin, home = home, config = config, prefix = prefix, env = env }
  function ctx.write_stub(name, source)
    os.remove(bin .. "/" .. name)
    P.write(bin .. "/" .. name, source)
    P.run({ "chmod", "755", bin .. "/" .. name })
  end
  if opts.stub then
    for _, n in ipairs(opts.stub_names or {}) do ctx.write_stub(n, opts.stub) end
  end
  function ctx.calls(name)
    local out = {}
    local f = io.open(root_dir .. "/calls", "rb")
    if not f then return out end
    local data = f:read("*a"); f:close()
    local function unesc(s)
      return (s:gsub("\\(.)", function(c)
        if c == "n" then return "\n" elseif c == "r" then return "\r" else return c end
      end))
    end
    for line in (data .. "\n"):gmatch("(.-)\n") do
      if line ~= "" then
        local fields = {}
        for field in (line .. "\0"):gmatch("(.-)%z") do fields[#fields + 1] = unesc(field) end
        if fields[1] == name then
          local entry = { cwd = fields[2], display = fields[3], args = {} }
          for i = 4, #fields do entry.args[#entry.args + 1] = fields[i] end
          out[#out + 1] = entry
        end
      end
    end
    return out
  end
  function ctx.calls_args(name)
    local out = {}
    for _, e in ipairs(ctx.calls(name)) do out[#out + 1] = e.args end
    return out
  end
  function ctx.run(cmd_name, args, extra_env)
    local argv = { prefix .. "/bin/" .. cmd_name }
    for _, a in ipairs(args or {}) do argv[#argv + 1] = a end
    local e = {}
    for k, v in pairs(env) do e[k] = v end
    if extra_env then for k, v in pairs(extra_env) do e[k] = v end end
    return P.run(argv, { env = e, clear_env = true, cwd = home, timeout = 15 })
  end
  function ctx.run_ok(cmd_name, args, extra_env)
    local r = ctx.run(cmd_name, args, extra_env)
    assert(r.code == 0, cmd_name .. " failed: " .. (r.stderr or "") .. "\n" .. (r.stdout or ""))
    return r
  end
  function ctx.choose_agent(value)
    P.run({ "mkdir", "-p", config .. "/tamlinux/defaults" })
    P.write(config .. "/tamlinux/defaults/agent", value .. "\n")
  end
  function ctx.audio_env(responses)
    return { TEST_AUDIO_RESPONSES = json.encode(responses) }
  end
  return ctx
end
function M.trim(s) return (tostring(s):gsub("^%s+", ""):gsub("%s+$", "")) end
return M
