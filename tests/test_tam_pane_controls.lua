--- End-to-end headless tam-pane 0.2.8 tests for Milestone 6 controls.
local H = require("harness")

local ROOT = H.ROOT
local TAM_PANE_LUA = ROOT .. "/src/desktop/session/tam-pane.lua"
local C = require("commands")

local T = H.suite("test_tam_pane_controls")

local function find_tam_pane_bin()
  local candidates = { os.getenv("TAM_PANE_BIN") or "",
    ROOT .. "/../tam-pane/build/tam-pane", H.which("tam-pane") or "" }
  for _, path in ipairs(candidates) do
    if path ~= "" and H.isfile(path) then
      if H.executable(path) then return path end
    end
  end
  return nil
end

local TAM_PANE_BIN = find_tam_pane_bin()
if not TAM_PANE_BIN then
  H.skip("tam-pane binary not found")
end

local S
local msg, wait_for_socket
local function setup(config)
  local tmp = H.tmpdir("tam-pane-controls")
  S = { tmp = tmp, runtime = tmp .. "/runtime", config = tmp .. "/config",
    state = tmp .. "/state", pictures = tmp .. "/Pictures", bin = tmp .. "/bin" }
  for _, d in ipairs({ S.runtime, S.config, S.state, S.pictures, S.bin }) do
    H.mkdirp(d)
    if d == S.runtime or d == S.config or d == S.state then H.chmod("700", d) end
  end
  H.symlink(TAM_PANE_BIN, S.bin .. "/tam-pane")
  H.write(S.bin .. "/hyprctl", "#!/bin/sh\necho 'hyprctl must not be called' >&2\nexit 99\n")
  H.chmod("755", S.bin .. "/hyprctl")
  for _, command in ipairs(C.each()) do
    if H.executable(command.exe) then
      H.symlink(command.exe, S.bin .. "/" .. command.name)
    end
  end
  local personal = S.config .. "/tam-pane"
  H.mkdirp(personal)
  H.write(personal .. "/init.lua",
    "tp.config{ kb_layout = 'us,dk', kb_options = 'compose:ralt' }\n"
    .. "tp.monitor{ output = 'HEADLESS-1', position = { 0, 0 }, scale = 1.25 }\n"
    .. "tp.monitor{ output = 'HEADLESS-2', position = { 1280, 0 }, scale = 1.0 }\n"
    .. "tp.bind('Meta+Shift+F12', tp.dsp.spawn('true'), { desc = 'Personal override bind' })\n")
  local macros = S.config .. "/tamlinux"
  H.mkdirp(macros)
  H.write(macros .. "/macros.json", H.json_encode({
    { key = "M", text = "hello-tam-pane", description = "Greeting" } }))
  S.env = H.full_env({
    HOME = tmp, XDG_RUNTIME_DIR = S.runtime, XDG_CONFIG_HOME = S.config,
    XDG_STATE_HOME = S.state, TAMLINUX_SCREENSHOT_DIR = S.pictures,
    PATH = S.bin .. ":" .. (os.getenv("PATH") or ""),
    WLR_BACKENDS = "headless", WLR_HEADLESS_OUTPUTS = "2",
    WLR_RENDERER = "pixman",
  })
  -- The packaged tam-pane.lua exports its sockets to the session bus at startup.
  -- Without a bus of its own, the test would overwrite the live desktop's.
  S.env.DBUS_SESSION_BUS_ADDRESS = "unix:path=" .. S.runtime .. "/no-bus"
  S.env.HYPRLAND_INSTANCE_SIGNATURE = nil
  S.env.WAYLAND_DISPLAY = nil
  S.env.TAM_PANE_SOCKET = nil
  -- Generate tam-pane macros.lua offline before starting compositor
  local r = H.run({ S.bin .. "/tam-macro", "sync", "--pane-only" }, { env = S.env, timeout = 60 })
  H.eq(r.code, 0, r.err)
  local pane_macros = S.config .. "/tamlinux/tam-pane/macros.lua"
  H.ok(H.isfile(pane_macros))
  H.ok(not H.isfile(S.config .. "/tamlinux/hypr/macros.lua"))
  H.contains(H.read(pane_macros):lower(), "meta+alt+m")
  -- Start headless two-output tam-pane with the packaged tam-pane.lua
  S.proc = H.spawn({ TAM_PANE_BIN, "-c", config or TAM_PANE_LUA }, { env = S.env })
  local sock = wait_for_socket()
  S.env.TAM_PANE_SOCKET = tostring(sock)
  S.env.WAYLAND_DISPLAY = tostring(sock):match("([^/]*)$"):gsub("%.sock$", "")
  msg("dispatch", "monitor", "focus", "HEADLESS-1")
end

wait_for_socket = function()
  local deadline = H.now() + 8
  while H.now() < deadline do
    if not S.proc:alive() then
      local out, err = S.proc:output()
      error("tam-pane exited early: " .. err .. "\n" .. out)
    end
    for _, p in ipairs(H.find(S.runtime .. "/tam-pane", "wayland-*.sock")) do
      return p
    end
    H.sleep(0.05)
  end
  error("timed out waiting for tam-pane IPC socket")
end

msg = function(...)
  local argv = { TAM_PANE_BIN, "msg" }
  for _, a in ipairs({ ... }) do argv[#argv + 1] = a end
  local r = H.run(argv, { env = S.env, timeout = 5 })
  H.eq(r.code, 0, r.err)
  return r.out
end

local function teardown()
  if S and S.proc then
    local ok, _ = pcall(function() S.proc:cleanup() end)
  end
end

local function with_setup(body, config)
  setup(config)
  local ok, err = xpcall(body, function(e) return debug.traceback(tostring(e), 2) end)
  teardown()
  if not ok then error(err, 0) end
end

T("monitors personal overrides and reload", function()
  with_setup(function()
  local monitors = msg("monitors")
  H.contains(monitors, "name=HEADLESS-1")
  H.contains(monitors, "name=HEADLESS-2")
  H.contains(monitors, "scale=1.25")
  local binds = msg("binds")
  H.contains(binds, "Personal override bind")
  H.contains(binds, "Macro: Greeting")
  H.contains(binds, "code:10")
  msg("reload")
  local binds_after = msg("binds")
  H.contains(binds_after, "Personal override bind")
  H.contains(binds_after, "Macro: Greeting")
  local chord = msg("chord")
  H.contains(chord, "mode=idle")
  end)
end)

T("monitor commands dpms and scaling", function()
  with_setup(function()
  local function cmd(args)
    local argv = { S.bin .. "/" .. args[1] }
    for i = 2, #args do argv[#argv + 1] = args[i] end
    local r = H.run(argv, { env = S.env, timeout = 10 })
    return r
  end
  local focused = cmd({ "tam-monitor-focused" })
  H.eq(focused.code, 0, focused.err)
  H.eq((focused.out:gsub("%s+$", "")), "HEADLESS-1")
  local apple = cmd({ "tam-monitor-focused-apple", "HEADLESS-1" })
  H.ne(apple.code, 0)
  local scale_before = cmd({ "tam-monitor-scaling" })
  H.eq(scale_before.code, 0)
  H.eq((scale_before.out:gsub("%s+$", "")), "1.25")
  H.eq(cmd({ "tam-monitor-scaling", "2" }).code, 0)
  local scale_after = cmd({ "tam-monitor-scaling" })
  H.eq((scale_after.out:gsub("%s+$", "")), "2")
  H.eq(cmd({ "tam-brightness-display", "off" }).code, 0)
  H.contains(msg("monitors"), "dpms=0")
  H.eq(cmd({ "tam-brightness-display", "on" }).code, 0)
  H.contains(msg("monitors"), "dpms=1")
  end)
end)

T("nightlight capture and terminal cwd fallback", function()
  with_setup(function()
  local function cmd(args)
    local argv = { S.bin .. "/" .. args[1] }
    for i = 2, #args do argv[#argv + 1] = args[i] end
    local r = H.run(argv, { env = S.env, timeout = 10 })
    H.eq(r.code, 0, r.err .. " " .. args[1])
    return r
  end
  local nl = H.json_decode(cmd({ "tam-toggle-nightlight", "--status" }).out)
  H.eq(nl.enabled, false)
  H.eq(nl.temperature, 6500)
  local geo = cmd({ "tam-capture-region", "fullscreen" }).out:gsub("%s+$", "")
  H.match(geo, "^%-?%d+,%-?%d+ %d+x%d+$")
  local matched = cmd({ "tam-capture-region", "fullscreen", "--match-monitor" }).out
  H.eq(matched:gsub("%s+$", ""), "monitor:HEADLESS-1")
  if H.which("tam-shot") then
    local shot = cmd({ "tam-capture-screenshot", "fullscreen", "save" }).out
      :gsub("%s+$", "")
    H.ok(H.isfile(shot), "screenshot not created: " .. shot)
    H.eq(H.read(shot):sub(1, 8), "\x89PNG\r\n\x1a\n")
  end
  local cwd = cmd({ "tam-cmd-terminal-cwd" }).out:gsub("%s+$", "")
  H.eq(cwd, S.tmp)
  cmd({ "tam-macro", "sync" })
  end)
end)

T("Meta+L changes the layout and shows its name", function()
  -- tam-pane ignores shortcuts from virtual keyboards, so in this test a color
  -- temperature change runs the function bound to Meta+L.
  local config = H.tmpdir("layout-key") .. "/tam-pane.lua"
  H.write(config, "local bind, path = tp.bind, " .. string.format("%q", TAM_PANE_LUA) .. [[

tp.bind = function(chord, action, options)
  if chord == "Meta+l" then tp.on("gamma.change", function() action() end) end
  return bind(chord, action, options)
end
assert(load(assert(tp.read_file(path)), "@" .. path, "t"))()
tp.bind = bind
]])
  with_setup(function()
  -- Remove the link first: writing through it would change the real command.
  local osd, log = S.bin .. "/tam-osd", S.tmp .. "/osd.log"
  os.remove(osd)
  H.write(osd, "#!/bin/sh\nprintf '%s\\n' \"$*\" >> '" .. log .. "'\n")
  H.chmod("755", osd)
  for n, layout in ipairs({ "master", "scroller", "monocle", "dwindle" }) do
    msg("dispatch", "gamma", tostring(4000 + n * 100))
    local deadline, lines = H.now() + 5, {}
    while #lines < n and H.now() < deadline do
      H.sleep(0.02)
      lines = H.isfile(log) and H.splitlines(H.read(log)) or {}
    end
    H.eq(#lines, n)
    H.eq(lines[n], "-i 󱂬 -m Workspace layout: " .. layout)
    H.match(msg("monitors"), "name=HEADLESS%-1[^\n]*layout=" .. layout)
    H.match(msg("monitors"), "name=HEADLESS%-2[^\n]*layout=dwindle")
  end
  end, config)
end)
