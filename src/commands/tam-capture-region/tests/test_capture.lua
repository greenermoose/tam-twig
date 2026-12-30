-- Lua port of test_capture.py. Recorder stubs are Lua scripts; helpers under
-- test are the real bash capture commands from tam-twig and tam-stem.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local S = T.suite("tam-capture")

local STUB = [=[
#!/usr/bin/env lua5.5
local ffi = require("ffi")
ffi.cdef[[int nanosleep(const struct timespec *req, struct timespec *rem); struct timespec { long tv_sec; long tv_nsec; };]]
local function sleep(s)
  local t = ffi.new("struct timespec", { math.floor(s), math.floor((s - math.floor(s)) * 1e9) })
  ffi.C.nanosleep(t, nil)
end
-- minimal JSON decoder (objects/arrays/strings/numbers/bools/null)
local function decode(str)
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
          else out[#out+1] = string.char(0xe0 + math.floor(cp/4096), 0x80 + (math.floor(cp/64) % 64), 0x80 + (cp % 64)) end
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
local name = (arg[0] or ""):match("[^/]*$")
local args = {}
for i = 1, #arg do args[i] = arg[i] end
local calls_path = os.getenv("CALLS")
if calls_path then
  local f = io.open(calls_path, "ab")
  if f then f:write(name); for _, a in ipairs(args) do f:write("\0" .. a) end; f:write("\n"); f:close() end
end
local function read_all_stdin()
  local d = io.stdin:read("*a")
  return d or ""
end
local function write_file(path, data)
  local f = assert(io.open(path, "wb")); f:write(data); f:close()
end
local function envlist(key, default)
  local raw = os.getenv(key) or default
  if not raw or raw == "" then return {} end
  local ok, v = pcall(decode, raw)
  if ok and type(v) == "table" then return v end
  return {}
end
if name == "tam-pane" then
  if args[1] == "msg" and args[2] == "monitors" then
    for _, m in ipairs(envlist("MONITORS", "[]")) do
      local scale = m.scale or 1
      local w = math.floor(m.width / scale); local h = math.floor(m.height / scale)
      local focused = m.focused and 1 or 0
      print(string.format("monitor\tname=%s\tx=%s\ty=%s\tw=%d\th=%d\tscale=%s\tfocused=%d", m.name, m.x, m.y, w, h, scale, focused))
    end
  elseif args[1] == "msg" and args[2] == "windows" then
    for _, c in ipairs(envlist("CLIENTS", "[]")) do
      local size = c.size or { 0, 0 }
      print(string.format("window\tid=%s\tapp_id=%s\ttitle=%s\tx=%s\ty=%s\tw=%s\th=%s\tmonitor=%s",
        c.id or c.address or "0x1", c.app_id or c.class or "", c.title or "", c.x or 0, c.y or 0, c.w or size[1], c.h or size[2], c.monitor or ""))
    end
  elseif args[1] == "msg" and args[2] == "cursor" then
    print("cursor\tx=20\ty=20")
  elseif args[1] == "msg" and args[2] == "dispatch" and args[3] == "freeze" then
    write_file(os.getenv("TEST_FREEZE_STATE"), args[4])
  elseif args[1] == "msg" and args[2] == "dispatch" and args[3] == "capture" then
    local tmp = os.tmpname()
    write_file(tmp, args[4] .. "\n")
    local rc = os.execute("/bin/sh " .. tmp)
    os.remove(tmp)
    os.exit(type(rc) == "number" and rc or (rc == true and 0 or 1))
  end
elseif name == "hyprctl" then
  if args[1] == "monitors" then print(os.getenv("MONITORS"))
  elseif args[1] == "clients" then print(os.getenv("CLIENTS") or "[]")
  elseif args[1] == "getoption" then print('{"int":2}')
  elseif args[1] == "cursorpos" then print("20, 20") end
elseif name == "tam-pick" then
  read_all_stdin()
  print(os.getenv("SELECTION") or "20,30 640x480")
elseif name == "hyprpicker" then
  local ffi2 = require("ffi"); ffi2.cdef[[long getpid(void);]]
  write_file(os.getenv("TEST_FREEZE_PID"), tostring(tonumber(ffi2.C.getpid())))
  while true do sleep(0.05) end
elseif name == "tam-shot" then
  if os.getenv("GRIM_FAIL") then os.exit(5) end
  if args[#args] == "-" then io.stdout:write("image bytes")
  else write_file(args[#args], "image bytes") end
elseif name == "tesseract" or name == "zbarimg" then
  read_all_stdin()
  if os.getenv("DECODER_FAIL") then os.exit(4) end
  print(os.getenv("DECODED") or "fixture decoded text")
elseif name == "tam-copy" then
  if os.getenv("COPY_FAIL") then os.exit(3) end
  write_file(os.getenv("CLIPBOARD"), read_all_stdin())
elseif name == "gpu-screen-recorder" then
  local ffi2 = require("ffi"); ffi2.cdef[[long getpid(void); int setsid(void);]]
  ffi2.C.setsid()
  write_file(os.getenv("RECORDER_PID"), tostring(tonumber(ffi2.C.getpid())))
  if os.getenv("RECORDER_FAIL") then os.exit(8) end
  if not os.getenv("RECORDER_STALL") then
    for i, a in ipairs(args) do if a == "-o" then write_file(args[i+1], "recorded video") end end
  end
  while true do sleep(0.05) end
elseif name == "ffprobe" then
  for _, a in ipairs(args) do if a == "a" then print("audio") end end
elseif name == "ffmpeg" then
  for i, a in ipairs(args) do if a == "-loglevel" then write_file(args[i-1], "processed video") end end
elseif name == "mpv" then
  if args[1] and args[1]:sub(1, 3) == "av:" then
    if os.getenv("WEBCAM_FAIL") then os.exit(8) end
    while true do sleep(0.05) end
  end
elseif name == "v4l2-ctl" then
  local has = {}
  for _, a in ipairs(args) do has[a] = true end
  if has["--list-devices"] then print(os.getenv("DEVICES") or "")
  elseif has["--info"] then print("Device Caps :\n    Video Capture") end
elseif name == "pkill" then os.exit(1)
elseif name == "pgrep" then os.exit(1)
elseif name == "tam-notification-send" and os.getenv("NOTIFY_FAIL") then os.exit(1)
end
]=]

local commands_dir = P.run({ "realpath", here .. "/../.." }).stdout:gsub("\n+$", "")
local stem_dir = os.getenv("TAM_STEM_DIR")
if not stem_dir then
  local r = P.run({ "realpath", commands_dir .. "/../../../tam-stem" })
  stem_dir = (r.stdout:gsub("\n+$", ""))
end
local function full_env()
  local env = {}
  local r = P.run({ "env", "-0" })
  for entry in r.stdout:gmatch("([^%z]+)%z") do
    local k, v = entry:match("^([^=]+)=(.*)$")
    if k then env[k] = v end
  end
  return env
end
local function json_escape(s)
  return (tostring(s):gsub('[%z\1-\31"\\]', function(c)
    if c == '"' then return '\\"' elseif c == "\\" then return "\\\\"
    elseif c == "\n" then return "\\n" elseif c == "\r" then return "\\r" elseif c == "\t" then return "\\t"
    else return string.format("\\u%04x", c:byte()) end
  end))
end
local function monitor_json()
  return '[{"name":"DP-fixture","focused":true,"x":-1280,"y":0,"width":2560,"height":1440,"scale":2,"transform":0,"activeWorkspace":{"id":1}}]'
end
local function setup(root_dir)
  local bin = root_dir .. "/bin"
  P.run({ "mkdir", "-p", bin })
  local names = { "tam-pane", "hyprctl", "tam-pick", "hyprpicker", "tam-shot", "tesseract", "zbarimg",
    "tam-copy", "gpu-screen-recorder", "ffmpeg", "ffprobe", "mpv",
    "v4l2-ctl", "pkill", "pgrep", "tam-notification-send", "tam-shell",
    "tam-menu-select", "tensaku" }
  local chmod = { "chmod", "755" }
  for _, name in ipairs(names) do
    P.write(bin .. "/" .. name, STUB)
    chmod[#chmod + 1] = bin .. "/" .. name
  end
  P.run(chmod)
  -- Link every tam-capture-*/tam-capture-* script with one find and one ln
  -- per checkout; tam-stem links are made second and win, as before.
  local function link_helpers(commands)
    local r = P.run({ "find", commands, "-mindepth", "2", "-maxdepth", "2", "-type", "f",
      "-path", commands .. "/tam-capture-*/tam-capture-*" })
    local ln = { "ln", "-sf", "--" }
    for src in (r.stdout or ""):gmatch("[^\n]+") do ln[#ln + 1] = src end
    if #ln > 3 then
      ln[#ln + 1] = bin .. "/"
      P.run(ln)
    end
  end
  link_helpers(commands_dir)
  link_helpers(stem_dir .. "/src/commands")
  local env = full_env()
  env.TAMLINUX_GPU_SCREEN_RECORDER = bin .. "/gpu-screen-recorder"
  env.HOME = root_dir .. "/home"
  env.XDG_CONFIG_HOME = root_dir .. "/config"
  env.XDG_RUNTIME_DIR = root_dir .. "/runtime"
  env.XDG_STATE_HOME = root_dir .. "/state"
  env.XDG_CACHE_HOME = root_dir .. "/cache"
  env.PATH = bin .. ":" .. (env.PATH or "/usr/bin:/bin")
  env.CALLS = root_dir .. "/calls"
  env.CLIPBOARD = root_dir .. "/clipboard"
  env.TEST_FREEZE_PID = root_dir .. "/freeze-pid"
  env.TEST_FREEZE_STATE = root_dir .. "/freeze-state"
  env.RECORDER_PID = root_dir .. "/recorder-pid"
  env.MONITORS = monitor_json()
  env.TAMLINUX_SCREENSHOT_DIR = root_dir .. "/Pictures"
  env.TAMLINUX_SCREENRECORD_DIR = root_dir .. "/Videos"
  env.DBUS_SESSION_BUS_ADDRESS = "unix:path=" .. root_dir .. "/no-bus"
  env.WAYLAND_DISPLAY = "wayland-capture-fixture"
  P.run({ "mkdir", "-p", root_dir .. "/runtime" })
  P.run({ "mkdir", "-p", root_dir .. "/Videos" })
  return { root = root_dir, bin = bin, env = env }
end
local function kill_children(c)
  for _, name in ipairs({ "freeze-pid", "recorder-pid" }) do
    local path = c.root .. "/" .. name
    local f = io.open(path, "rb")
    if f then
      local pid = tonumber(f:read("*a")); f:close()
      if pid then P.run({ "kill", "-TERM", tostring(pid) }) end
    end
  end
end
local function run_helper(c, name, args, extra, ok)
  local argv = { c.bin .. "/tam-capture-" .. name }
  for _, a in ipairs(args or {}) do argv[#argv + 1] = a end
  local env = {}
  for k, v in pairs(c.env) do env[k] = v end
  if extra then for k, v in pairs(extra) do env[k] = v end end
  local r = P.run(argv, { env = env, clear_env = true, cwd = c.root, timeout = 15 })
  if ok ~= false then T.eq(r.code, 0, r.stderr) end
  return r
end
local function calls_for(c, name)
  local out = {}
  local f = io.open(c.root .. "/calls", "rb")
  if not f then return out end
  local data = f:read("*a"); f:close()
  for line in (data .. "\n"):gmatch("(.-)\n") do
    if line ~= "" then
      local fields = {}
      for field in (line .. "\0"):gmatch("(.-)%z") do fields[#fields + 1] = field end
      if fields[1] == name then
        local args = {}
        for i = 2, #fields do args[#args + 1] = fields[i] end
        out[#out + 1] = args
      end
    end
  end
  return out
end
local function contains(list, v)
  for _, x in ipairs(list) do if x == v then return true end end
  return false
end
local function assert_dead(c, filename)
  local pid = tonumber(P.read(c.root .. "/" .. filename))
  for _ = 1, 30 do
    local f = io.open("/proc/" .. pid .. "/stat", "rb")
    if not f then return end
    local stat = f:read("*a"); f:close()
    local state = stat:match("%) (%S+)")
    if state == "Z" then return end
    P.sleep(0.01)
  end
  error("child " .. pid .. " survived cleanup", 0)
end
local function assert_unfrozen(c) T.eq(P.read(c.root .. "/freeze-state"), "off") end
local function exists(p) return P.run({ "test", "-e", p }).code == 0 end
local function trim_str(s) return (tostring(s):gsub("^%s+", ""):gsub("%s+$", "")) end
local function with_capture(fn)
  T.with_tempdir(function(dir)
    local c = setup(dir)
    local ok, err = pcall(fn, c)
    kill_children(c)
    if not ok then error(err, 0) end
  end)
end

S.test("fullscreen and monitor match", function()
  with_capture(function(c)
    T.eq(run_helper(c, "region", { "fullscreen" }).stdout, "-1280,0 1280x720\n")
    T.eq(run_helper(c, "region", { "fullscreen", "--match-monitor" }).stdout, "monitor:DP-fixture\n")
  end)
end)

S.test("cancel keep freeze does not leak", function()
  with_capture(function(c)
    T.neq(run_helper(c, "region", { "region", "--keep-freeze" }, { SELECTION = "" }, false).code, 0)
    assert_unfrozen(c)
  end)
end)

S.test("screenshot save and copy", function()
  with_capture(function(c)
    local saved = trim_str(run_helper(c, "screenshot", { "region", "save" }).stdout)
    T.eq(P.read(saved), "image bytes")
    assert_unfrozen(c)
    run_helper(c, "screenshot", { "fullscreen", "copy" })
    T.eq(P.read(c.root .. "/clipboard"), "image bytes")
  end)
end)

S.test("screenshot collision and notification failure", function()
  with_capture(function(c)
    local one = trim_str(run_helper(c, "screenshot", { "fullscreen" }, { NOTIFY_FAIL = "1" }).stdout)
    local two = trim_str(run_helper(c, "screenshot", { "fullscreen" }, { NOTIFY_FAIL = "1" }).stdout)
    T.neq(one, two)
    local last = calls_for(c, "tam-notification-send")[#calls_for(c, "tam-notification-send")]
    T.eq({ last[#last - 1], last[#last] }, { "tam-capture-edit", two })
  end)
end)

S.test("screenshot invalid processing", function()
  with_capture(function(c)
    T.neq(run_helper(c, "screenshot", { "region", "invalid" }, nil, false).code, 0)
    T.eq(#calls_for(c, "tam-pane"), 0)
  end)
end)

S.test("capture failures do not copy or claim success", function()
  with_capture(function(c)
    for _, spec in ipairs({ { "screenshot", { "fullscreen", "copy" } }, { "text", {} }, { "qr", {} } }) do
      local r = run_helper(c, spec[1], spec[2], { GRIM_FAIL = "1" }, false)
      T.neq(r.code, 0)
      T.eq(exists(c.root .. "/clipboard"), false)
    end
    local last = calls_for(c, "tam-notification-send")[#calls_for(c, "tam-notification-send")]
    if last then T.neq(last[1], "QR code copied to clipboard") end
  end)
end)

S.test("ocr literal text and language", function()
  with_capture(function(c)
    local text = "literal $(touch NEVER); text"
    run_helper(c, "text", {}, { DECODED = text, TAMLINUX_OCR_LANGS = "eng+fra", NOTIFY_FAIL = "1" })
    T.eq(P.read(c.root .. "/clipboard"), text)
    T.eq(contains(calls_for(c, "tesseract")[#calls_for(c, "tesseract")], "eng+fra"), true)
    T.eq(exists(c.root .. "/NEVER"), false)
    assert_unfrozen(c)
  end)
end)

S.test("qr sensitive and no secret in output", function()
  with_capture(function(c)
    local secret = "otpauth://fixture-secret"
    local r = run_helper(c, "qr", {}, { DECODED = secret })
    T.not_contains(r.stdout .. r.stderr .. P.read(c.root .. "/calls"), secret)
    T.eq(calls_for(c, "tam-copy")[#calls_for(c, "tam-copy")], { "--sensitive" })
    T.eq(contains(calls_for(c, "zbarimg")[#calls_for(c, "zbarimg")], "-Sdisable"), true)
    T.eq(contains(calls_for(c, "zbarimg")[#calls_for(c, "zbarimg")], "-Sqrcode.enable"), true)
    T.eq(P.read(c.root .. "/clipboard"), secret)
    assert_unfrozen(c)
  end)
end)

S.test("decoder failure", function()
  with_capture(function(c)
    for _, name in ipairs({ "text", "qr" }) do
      T.neq(run_helper(c, name, {}, { DECODER_FAIL = "1" }, false).code, 0)
    end
    T.eq(exists(c.root .. "/clipboard"), false)
  end)
end)

S.test("clipboard failure", function()
  with_capture(function(c)
    for _, name in ipairs({ "text", "qr" }) do
      T.neq(run_helper(c, name, {}, { COPY_FAIL = "1" }, false).code, 0)
    end
    T.eq(#calls_for(c, "tam-notification-send"), 0)
  end)
end)

S.test("edit literal filename", function()
  with_capture(function(c)
    local path = c.root .. "/image $(touch NEVER).png"
    P.write(path, "")
    run_helper(c, "edit", { path })
    local argv = calls_for(c, "tensaku")[#calls_for(c, "tensaku")]
    T.eq({ argv[1], argv[2], argv[3], argv[4] }, { "--filename", path, "--output-filename", path })
    for i, a in ipairs(argv) do
      if a == "--copy-command" then T.eq(argv[i + 1], "tam-copy --type image/png") end
    end
    T.eq(exists(c.root .. "/NEVER"), false)
  end)
end)

S.test("webcam unavailable", function()
  with_capture(function(c)
    T.eq(run_helper(c, "webcam-list").stdout, "")
    T.neq(run_helper(c, "screenrecording-with-webcam", {}, nil, false).code, 0)
    T.eq(#calls_for(c, "gpu-screen-recorder"), 0)
  end)
end)

S.test("requested webcam failure prevents recording", function()
  with_capture(function(c)
    T.neq(run_helper(c, "screenrecording-with-webcam", {}, { DEVICES = "Fixture camera:\n    /dev/video0", WEBCAM_FAIL = "1" }, false).code, 0)
    T.eq(#calls_for(c, "gpu-screen-recorder"), 0)
    T.eq(exists(c.root .. "/runtime/tamlinux-capture/webcam"), false)
  end)
end)

S.test("record start status stop without videos directory", function()
  with_capture(function(c)
    T.neq(run_helper(c, "screenrecording", { "--status" }, nil, false).code, 0)
    run_helper(c, "screenrecording", { "--fullscreen", "--with-desktop-audio", "--with-microphone-audio" })
    run_helper(c, "screenrecording", { "--status" })
    local argv = calls_for(c, "gpu-screen-recorder")[#calls_for(c, "gpu-screen-recorder")]
    for i, a in ipairs(argv) do if a == "-a" then T.eq(argv[i + 1], "default_output|default_input") end end
    local r = run_helper(c, "screenrecording", { "--stop-recording" }, { TAMLINUX_SCREENRECORD_DIR = c.root .. "/missing" })
    T.eq(exists(trim_str(r.stdout)), true)
    T.neq(run_helper(c, "screenrecording", { "--status" }, nil, false).code, 0)
    assert_dead(c, "recorder-pid")
    T.eq(exists(c.root .. "/runtime/tamlinux-capture/filename"), false)
  end)
end)

S.test("record failed start", function()
  with_capture(function(c)
    T.neq(run_helper(c, "screenrecording", { "--fullscreen" }, { RECORDER_FAIL = "1" }, false).code, 0)
    local r = P.run({ "ls", "-A", c.root .. "/Videos" })
    T.eq(trim_str(r.stdout), "")
    T.eq(exists(c.root .. "/runtime/tamlinux-capture/recorder"), false)
  end)
end)

S.test("record stalled start is bounded", function()
  with_capture(function(c)
    -- A half-second bound keeps the test short; the default is five seconds.
    T.neq(run_helper(c, "screenrecording", { "--fullscreen" },
      { RECORDER_STALL = "1", TAMLINUX_RECORDER_START_TIMEOUT = "5" }, false).code, 0)
    assert_dead(c, "recorder-pid")
    local r = P.run({ "ls", "-A", c.root .. "/Videos" })
    T.eq(trim_str(r.stdout), "")
  end)
end)

S.test("recycled pid is not signalled", function()
  with_capture(function(c)
    local dir = c.root .. "/runtime/tamlinux-capture"
    P.run({ "mkdir", "-m", "700", dir })
    local pid = P.run({ "sh", "-c", "echo $$" }).stdout:match("%d+")
    -- use the test process pid via a helper child: write our own pid from /proc
    local selfpid = trim_str(P.run({ "sh", "-c", "cat /proc/self/status | head -1" }).stdout)
    P.write(dir .. "/recorder", "1 0\n")
    T.neq(run_helper(c, "screenrecording", { "--status" }, nil, false).code, 0)
    T.neq(run_helper(c, "screenrecording", { "--stop-recording" }, nil, false).code, 0)
    T.eq(#calls_for(c, "gpu-screen-recorder"), 0)
  end)
end)

S.test("record invalid options", function()
  with_capture(function(c)
    for _, opt in ipairs({ "--unknown", "--webcam-size=huge" }) do
      T.neq(run_helper(c, "screenrecording", { opt }, nil, false).code, 0)
    end
    T.eq(#calls_for(c, "gpu-screen-recorder"), 0)
  end)
end)

S.test("recorder provider must be an absolute executable", function()
  with_capture(function(c)
    for _, selected in ipairs({ "gpu-screen-recorder", c.root .. "/missing-provider" }) do
      local r = run_helper(c, "screenrecording", { "--fullscreen" }, { TAMLINUX_GPU_SCREEN_RECORDER = selected }, false)
      T.neq(r.code, 0)
      T.contains(r.stderr, "selected absolute native recorder")
    end
    T.eq(#calls_for(c, "gpu-screen-recorder"), 0)
  end)
end)

S.test("region recording target preserves logical coordinates", function()
  with_capture(function(c)
    run_helper(c, "screenrecording")
    local argv = calls_for(c, "gpu-screen-recorder")[#calls_for(c, "gpu-screen-recorder")]
    T.eq({ argv[1], argv[2] }, { "-w", "640x480+20+30" })
    run_helper(c, "screenrecording", { "--stop-recording" })
  end)
end)

S.test("runtime symlink rejected", function()
  with_capture(function(c)
    local dir = c.root .. "/runtime/tamlinux-capture"
    local dest = c.root .. "/other"
    P.run({ "mkdir", dest })
    P.run({ "ln", "-s", dest, dir })
    for _, name in ipairs({ "region", "screenrecording" }) do
      T.neq(run_helper(c, name, {}, nil, false).code, 0)
    end
    local r = P.run({ "ls", "-A", dest })
    T.eq(trim_str(r.stdout), "")
  end)
end)

S.test("webcam resize reads shared region", function()
  with_capture(function(c)
    local dir = c.root .. "/runtime/tamlinux-capture"
    P.run({ "mkdir", "-m", "700", dir })
    P.write(dir .. "/region", "640x480+20+30")
    local clients = '[{"id":"0x123","app_id":"WebcamOverlay-medium","title":"WebcamOverlay","w":320,"h":360,"monitor":"DP-fixture"}]'
    run_helper(c, "webcam-resize", { "medium" }, { CLIENTS = clients, MONITORS = c.env.MONITORS })
    local dispatch = {}
    for _, a in ipairs(calls_for(c, "tam-pane")) do
      if a[1] == "msg" and a[2] == "dispatch" then dispatch[#dispatch + 1] = a end
    end
    T.eq(dispatch[1], { "msg", "dispatch", "resize_exact", "107", "120", "0x123" })
    T.eq(dispatch[2], { "msg", "dispatch", "move_exact", "513", "350", "0x123" })
  end)
end)

return S
