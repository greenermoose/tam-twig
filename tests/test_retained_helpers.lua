--- Exercise real retained helpers at recorded IPC and isolated state boundaries.
local H = require("harness")
local C = require("commands")

local ROOT = H.ROOT
local T = H.suite("test_retained_helpers")

H.skip_unless(H.which("bash"), "bash unavailable")

local S
local function setup()
  local home = H.tmpdir("retained")
  S = { home = home, bin = home .. "/bin", log = home .. "/calls.jsonl" }
  H.mkdirp(S.bin)
  S.env = {
    HOME = home,
    XDG_STATE_HOME = home .. "/state",
    XDG_CONFIG_HOME = home .. "/config",
    PATH = S.bin,
    CALL_LOG = S.log,
    ACTIVE = H.json_encode({ address = "0xa", pinned = false,
      size = { 900, 600 }, class = "test/app", workspace = { id = 1 } }),
  }
  for _, name in ipairs({ "jq", "mkdir", "mktemp", "mv", "rm", "dirname", "readlink", "awk", "cat" }) do
    local exe = H.which(name)
    if not exe then H.skip(name .. " unavailable") end
    H.symlink(exe, S.bin .. "/" .. name)
  end
  -- Fakes are LuaJIT scripts.
  local lua = H.which("lua5.5")
  if not lua then H.skip("lua unavailable") end
  for _, name in ipairs({ "tam-pane", "wpctl", "tam-osd", "tam-shell", "tam-brightness-keyboard-mute",
    "tam-notification-send", "tam-hw-touchpad" }) do
    H.write(S.bin .. "/" .. name, "#!" .. lua .. "\n" .. [==[
local function jesc(s)
  return (tostring(s):gsub('[%z\1-\31\\"]', function(c)
    if c == '"' then return '\\"' elseif c == '\\' then return '\\\\'
    elseif c == '\n' then return '\\n' elseif c == '\t' then return '\\t'
    elseif c == '\r' then return '\\r'
    else return string.format('\\u%04x', c:byte()) end
  end))
end
local name = (arg[0] or ""):match("[^/]*$")
local line = { '"' .. jesc(name) .. '"' }
for i = 1, #arg do line[#line + 1] = '"' .. jesc(arg[i]) .. '"' end
local log = io.open(assert(os.getenv('CALL_LOG')), 'a')
log:write('[' .. table.concat(line, ', ') .. ']\n'); log:close()
if name == 'wpctl' then os.exit(7) end
if name == 'tam-hw-touchpad' then print('touchpad'); os.exit(0) end
if name == 'tam-pane' then
  if arg[1] == 'msg' and arg[2] == 'monitors' then
    print(os.getenv('MONITORS') or 'monitor\tDP-1\tfocused=1\tlayout=dwindle')
  elseif arg[1] == 'msg' and arg[2] == 'dispatch' then
    os.exit(tonumber(os.getenv('IPC_EXIT') or '0') or 0)
  end
end
]==])
    H.chmod("755", S.bin .. "/" .. name)
  end
  H.symlink(C.path("tam-settings-preserve"),
    S.bin .. "/tam-settings-preserve")
end

local function run_helper(name, args, extra_env)
  local argv = { H.which("bash"), C.path(name) }
  for _, a in ipairs(args or {}) do argv[#argv + 1] = a end
  -- Exact environment like the Python suite: no ambient inheritance, so no
  -- session socket leaks into the helpers.
  local env = {}
  for k, v in pairs(S.env) do env[k] = v end
  if extra_env then for k, v in pairs(extra_env) do env[k] = v end end
  return H.run(argv, { env = env, timeout = 5 })
end

local function calls()
  if not H.isfile(S.log) then return {} end
  local out = {}
  for _, line in ipairs(H.splitlines(H.read(S.log))) do out[#out + 1] = H.json_decode(line) end
  return out
end

local function preservation_failure()
  local path = S.bin .. "/tam-settings-preserve"
  os.remove(path)
  H.write(path, "#!" .. H.which("bash") .. "\nexit 19\n")
  H.chmod("755", path)
end

T("failed microphone mutation sends no success osd or led change", function()
  setup()
  local r = run_helper("tam-audio-input-mute")
  H.eq(r.code, 7)
  H.eq(calls(), { { "wpctl", "set-mute", "@DEFAULT_AUDIO_SOURCE@", "toggle" } })
end)

T("malformed window geometry is rejected before native ipc", function()
  setup()
  for _, args in ipairs({ { "1); os.execute(\"bad\")" }, { "0" }, { "100", "100", "x", "4" } }) do
    H.eq(run_helper("tam-window-pop", args).code, 2, H.fmt(args))
    H.eq(calls(), {}, H.fmt(args))
  end
end)

T("workspace layout toggles dwindle and scroller via tam-pane ipc", function()
  setup()
  local r = run_helper("tam-workspace-layout-toggle")
  H.eq(r.code, 0, r.err)
  local log = calls()
  H.eq(log[1], { "tam-pane", "msg", "monitors" })
  H.eq(log[2], { "tam-pane", "msg", "dispatch", "layout", "set", "scroller" })
end)

T("workspace layout --show names the focused display's layout and changes nothing", function()
  setup()
  local r = run_helper("tam-workspace-layout-toggle", { "--show" },
    { MONITORS = "monitor\tname=DP-2\tfocused=0\tlayout=dwindle\nmonitor\tname=DP-1\tfocused=1\tlayout=master" })
  H.eq(r.code, 0, r.err)
  H.eq(calls(), { { "tam-pane", "msg", "monitors" },
    { "tam-osd", "-i", "󱂬", "-m", "Workspace layout: master" } })
end)

T("workspace layout --show stays quiet without a layout, and bad arguments are refused", function()
  setup()
  H.eq(run_helper("tam-workspace-layout-toggle", { "--show" }, { MONITORS = "none" }).code, 1)
  H.eq(calls(), { { "tam-pane", "msg", "monitors" } })
  H.eq(run_helper("tam-workspace-layout-toggle", { "--bogus" }).code, 2)
  H.eq(run_helper("tam-workspace-layout-toggle", { "--show", "x" }).code, 2)
  H.eq(#calls(), 1)
end)

T("preservation failure prevents input state and device mutation", function()
  setup()
  preservation_failure()
  local r = run_helper("tam-toggle-input-device", { "touchpad", "off" })
  H.ne(r.code, 0)
  H.eq(calls(), { { "tam-hw-touchpad" } })
  H.ok(not H.exists(S.home .. "/state/tamlinux/toggles/hypr/touchpad-disabled-name"))
end)

T("scaling rejects zero or untrusted native dimensions before dispatch", function()
  setup()
  for _, width in ipairs({ 0, "1); evil()", 100000 }) do
    local monitors = H.json_encode({ { focused = true, name = "DP-1",
      width = width, height = 1080, refreshRate = 60, scale = 1 } })
    local r = run_helper("tam-monitor-scaling", { "1.25" }, { MONITORS = monitors })
    H.ne(r.code, 0, tostring(width))
    for _, call in ipairs(calls()) do H.eq(call[3], "monitors") end
    H.ok(not H.exists(S.home .. "/config/tamlinux/hypr/monitors.lua"))
  end
end)

T("notification deadline input is rejected before bus or ipc", function()
  setup()
  for _, value in ipairs({ "-1", "301", "1+evil", "10000000000" }) do
    H.eq(run_helper("tam-notification-wait", { value }).code, 2, value)
  end
  H.eq(calls(), {})
end)

T("launcher remove rejects parent traversal before any file change", function()
  setup()
  local target = S.home .. "/private.desktop"
  H.write(target, "personal document")
  local r = run_helper("tam-remove-launcher-entry", { "../../private", "Private" })
  H.ne(r.code, 0)
  H.eq(H.read(target), "personal document")
end)
