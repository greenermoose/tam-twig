--- Exercise the delivered launcher, gate and watchdog with isolated providers.
local H = require("harness")

local ROOT = H.ROOT
local SOURCE = ROOT .. "/src/desktop/session"
package.path = SOURCE .. "/?.lua;" .. package.path
local gate = require("wait-stopped")
local owner = require("session-owner")

local T = H.suite("test_session_launcher")

local function recording_run(calls, code)
  return function(argv, opts)
    local copy = {}
    for i, a in ipairs(argv) do copy[i] = a end
    calls[#calls + 1] = copy
    return code or 0
  end
end

T("ready exports sockets before starting services", function()
  local calls = {}
  local env = { WAYLAND_DISPLAY = "wayland-9", TAM_PANE_SOCKET = "/tmp/pane" }
  owner.ready({
    run = recording_run(calls, 0),
    getenv = function(k) return env[k] end,
    now = function() return 0 end,
    sleep = function() end,
  })
  H.eq(calls[1], { "/usr/bin/systemctl", "--user", "show-environment" })
  local function has(value)
    for _, v in ipairs(calls[2]) do
      if v == value then return true end
    end
    return false
  end
  H.ok(has("WAYLAND_DISPLAY=wayland-9"))
  H.ok(has("TAM_PANE_SOCKET=/tmp/pane"))
  H.eq(calls[3], { "/usr/bin/systemctl", "--user", "stop", "xdg-desktop-portal.service" })
  H.eq(calls[4], { "/usr/bin/systemctl", "--user", "stop", "xdg-desktop-portal-gtk.service" })
  local has_portal = false
  for _, v in ipairs(calls[5]) do
    if v == "org.freedesktop.impl.portal.desktop.tamlinux" then has_portal = true end
  end
  H.ok(has_portal)
  H.eq(calls[6], { "/usr/bin/systemctl", "--user", "start", "tam-pane-session.target" })
end)

T("ready starts services when the GTK portal is not installed", function()
  local started = false
  local env = { WAYLAND_DISPLAY = "wayland-9", TAM_PANE_SOCKET = "/tmp/pane" }
  owner.ready({
    run = function(argv, opts)
      if argv[4] == "xdg-desktop-portal-gtk.service" then
        assert(not (opts and opts.check), "stopping an absent unit must not be checked")
        return 5
      end
      if argv[3] == "start" then started = true end
      return 0
    end,
    getenv = function(k) return env[k] end,
    now = function() return 0 end,
    sleep = function() end,
  })
  H.ok(started)
end)

for _, init in ipairs({ "openrc", "runit" }) do
T(init .. " starts helpers only after compositor readiness and reaps them on exit", function()
  local tmp = H.tmpdir(init)
  local env = { XDG_RUNTIME_DIR = tmp, TAM_SESSION_INIT = init,
    WAYLAND_DISPLAY = "wayland-2", TAM_PANE_SOCKET = "/tmp/pane" }
  local calls, commands, waited = {}, {}, 0
  local deps = {
    getenv = function(k) return env[k] end,
    run = recording_run(calls, 0),
    initialize = function() end,
    install_signals = function() end,
    sleep = function() end,
    popen = function(argv)
      commands[#commands + 1] = argv
      if #commands == 1 then
        owner.ready({ getenv = function(k) return env[k] end, run = recording_run(calls, 0) })
      end
      return {
        poll = function() if #commands == 6 then return 0 end end,
        wait = function() waited = waited + 1 end,
      }
    end,
  }
  H.eq(owner.run({ "/bin/tam-pane" }, deps), 0)
  H.eq(#calls, 1)
  H.eq(calls[1][2], "WAYLAND_DISPLAY=wayland-2")
  H.eq({ commands[5][4], commands[5][5] }, { "tam-sleep-watch", "tam-system-sleep-lock" })
  H.eq(commands[6][3], "TAM_PANE_SOCKET=/tmp/pane")
  H.eq(waited, 6)
  H.ok(not io.open(tmp .. "/tam-pane-session.ready", "r"))
end)

T(init .. " restarts a failed dock without ending the session", function()
  local tmp = H.tmpdir(init .. "-restart")
  local env = { XDG_RUNTIME_DIR = tmp, TAM_SESSION_INIT = init,
    WAYLAND_DISPLAY = "wayland-2", TAM_PANE_SOCKET = "/tmp/pane" }
  local clock, commands, waited = 0, {}, 0
  local function getenv(k) return env[k] end
  local deps = {
    getenv = getenv,
    initialize = function() end,
    install_signals = function() end,
    now = function() return clock end,
    sleep = function(seconds) clock = clock + seconds end,
    popen = function(argv)
      commands[#commands + 1] = { argv = argv, at = clock }
      local index = #commands
      if index == 1 then owner.ready({ getenv = getenv, run = recording_run({}, 0) }) end
      return {
        poll = function()
          if index == 6 then return 1 end
          -- The compositor and its clients exit together at logout.
          if commands[7] and clock > commands[7].at + 5 then return 0 end
        end,
        wait = function() waited = waited + 1 end,
      }
    end,
  }
  H.eq(owner.run({ "/bin/tam-pane" }, deps), 0)
  H.eq(#commands, 7)
  H.eq(commands[7].argv, commands[6].argv)
  H.ok(commands[7].at - commands[6].at >= 2)
  H.eq(waited, 6)
end)

-- Real processes stand in for the helpers, so the signals are real too.
T(init .. " restarts audio or the dock on request and ends both at logout", function()
  local tmp = H.tmpdir(init .. "-request")
  local env = { XDG_RUNTIME_DIR = tmp, TAM_SESSION_INIT = init,
    WAYLAND_DISPLAY = "wayland-2", TAM_PANE_SOCKET = "/tmp/pane" }
  local function getenv(k) return env[k] end
  local started, ticks = {}, 0
  local audio, dock = tmp .. "/tam-pane-session.restart-audio", tmp .. "/tam-pane-session.restart-dock"
  local function alive(index) return H.exists("/proc/" .. started[index].pid) end
  local function names(first)
    local out = {}
    for i = first, #started do out[#out + 1] = started[i].name end
    return out
  end
  local deps = {
    getenv = getenv,
    initialize = function() end,
    install_signals = function() end,
    sleep = function()
      if #started < 6 then return end
      ticks = ticks + 1
      if ticks == 1 then
        H.write(audio, "")
      elseif ticks == 2 then
        H.eq(names(7), { "pipewire", "wireplumber", "pipewire-pulse" })
        for i = 2, 4 do H.ok(not alive(i), "old audio process " .. i) end
        for i = 5, 9 do H.ok(alive(i), "process " .. i) end
        H.ok(not H.exists(audio))
        H.write(dock, "")
      elseif ticks == 3 then
        H.eq(names(10), { "dock_start.lua" })
        H.ok(not alive(6))
        H.ok(alive(5))
        H.ok(not H.exists(dock))
      end
    end,
    stopping = function() return ticks >= 4 end,
    popen = function(argv)
      local handle = gate._popen_cmd({ "/bin/sleep", "60" })
      local name = argv[#argv]:match("[^/]+$")
      started[#started + 1] = { name = name, pid = handle.pid }
      if #started == 1 then owner.ready({ getenv = getenv, run = recording_run({}, 0) }) end
      return handle
    end,
  }
  H.eq(owner.run({ "/bin/tam-pane" }, deps), 0)
  H.eq(#started, 10)
  for i = 1, #started do H.ok(not alive(i), "process left after logout: " .. started[i].name) end
end)
end

T("the launcher and the console detect the same init system", function()
  -- Both define C types, so the console module loads in its own process.
  local console = ROOT .. "/../tam-stem/src/desktop/session/console.lua"
  if not H.exists(console) then H.skip("needs the sibling tam-stem checkout") end
  local systemd, openrc, gentoo_openrc = "/run/systemd/system", "/sbin/openrc", "/usr/bin/openrc"
  for _, case in ipairs({
    { "Arch", nil, dirs = { systemd } },
    { "Arch with runit", nil, dirs = { systemd, "/etc/runit" }, files = { "/usr/bin/runit" } },
    { "Arch with Gentoo openrc", nil, dirs = { systemd }, files = { gentoo_openrc } },
    { "Alpine", "openrc", files = { openrc } },
    { "Alpine with runit", "openrc", dirs = { "/etc/runit" }, files = { openrc } },
    { "Gentoo", "openrc", files = { gentoo_openrc } },
    { "Gentoo with runit", "openrc", dirs = { "/etc/runit" }, files = { gentoo_openrc, "/usr/bin/runit" } },
    { "Void", "runit", dirs = { "/etc/runit" }, files = { "/usr/bin/runit" } },
    { "Void staged config only", "runit", dirs = { "/etc/runit" } },
    { "no init system", nil },
  }) do
    local root = H.tmpdir("detect")
    local package = root .. "/package"
    H.mkdirp(package .. "/bin")
    H.mkdirp(package .. "/share/tamlinux/session")
    H.mkdirp(root .. "/config/tamlinux/session")
    H.write(root .. "/config/tamlinux/session/tam-pane.lua", "")
    for _, dir in ipairs(case.dirs or {}) do H.mkdirp(root .. dir) end
    local function program(path, text)
      H.mkdirp(path:match("^(.*)/"))
      H.write(path, text or "#!/bin/sh\nexit 0\n")
      H.chmod("755", path)
    end
    for _, file in ipairs(case.files or {}) do program(root .. file) end
    program(package .. "/bin/tam-pane")
    local record = '#!/bin/sh\necho "${0##*/} ${1:-} ${TAM_SESSION_INIT-unset}"\n'
    program(root .. "/usr/bin/dbus-run-session", record)
    program(root .. "/usr/bin/lua5.5", record)
    -- The launcher uses absolute paths. Point a copy of it at the fixture.
    local text = H.read(SOURCE .. "/tam-pane-session")
    for path, count in pairs({ ["/run/systemd/system"] = 1, ["/sbin/openrc"] = 1, ["/usr/bin/openrc"] = 1,
      ["/usr/bin/runit"] = 1, ["/etc/runit"] = 1, ["/usr/bin/dbus-run-session"] = 1,
      ["exec /usr/bin/lua5.5 "] = 1 }) do
      local prefix, rest = path:match("^(exec )(.*)$")
      local n
      text, n = text:gsub((path:gsub("%p", "%%%0")), (prefix or "") .. root .. (rest or path))
      H.eq(n, count, path)
    end
    program(package .. "/bin/tam-pane-session", text)
    local r = H.run({ package .. "/bin/tam-pane-session" }, { timeout = 10, env = {
      PATH = "/usr/bin:/bin", HOME = root, XDG_CONFIG_HOME = root .. "/config",
      TAM_PANE_BIN = package .. "/bin/tam-pane", TAM_SESSION_INIT = "stale" } })
    H.eq(r.code, 0, r.err)
    H.eq(r.out, case[2] and ("dbus-run-session -- " .. case[2] .. "\n")
      or ("lua5.5 " .. package .. "/share/tamlinux/session/session-owner.lua unset\n"), case[1])
    local c = H.run({ os.getenv("LUA") or "lua5.5", "-e",
      "print(assert(loadfile(arg[1]))().direct_init(arg[2]))", "-", console, root }, { timeout = 10, input = "" })
    H.eq(c.code, 0, c.err)
    H.eq(c.out, tostring(case[2]) .. "\n", case[1])
  end
end)

local function recorders(dir, names)
  H.mkdirp(dir)
  for _, name in ipairs(names) do
    H.write(dir .. "/" .. name, '#!/bin/bash\nprintf "%s\\n" "${0##*/}${*:+ $*}" >>"$TEST_LOG"\n')
    H.chmod("755", dir .. "/" .. name)
  end
end

T("logout asks the compositor to quit without a user manager", function()
  for _, init in ipairs({ "openrc", "runit" }) do
    local tmp = H.tmpdir("logout")
    recorders(tmp, { "tam-osd", "tam-window-close-all", "sleep", "tam-pane" })
    local r = H.run({ "/bin/bash", ROOT .. "/src/commands/tam-system-logout/tam-system-logout" }, { timeout = 10,
      env = { PATH = tmp, TEST_LOG = tmp .. "/log", TAM_SESSION_INIT = init, TAM_PANE_BIN = tmp .. "/tam-pane" } })
    H.eq(r.code, 0, r.err)
    H.eq(H.read(tmp .. "/log"),
      "tam-osd -i logout -m Logging out -d 5000\ntam-window-close-all\nsleep 1\ntam-pane msg dispatch quit\n")
  end
end)

T("tam-app runs the command itself without a user manager", function()
  for _, init in ipairs({ "openrc", "runit" }) do
    local r = H.run({ "/bin/sh", SOURCE .. "/tam-app", "--", "/bin/sh", "-c", 'echo "$PPID:$1"; exit 7', "x", "a b" },
      { timeout = 10, env = { PATH = "/nonexistent", TAM_PANE_SOCKET = "/tmp/pane", TAM_SESSION_INIT = init } })
    H.eq(r.code, 7, r.err)
    H.ok(r.out:match("^%d+:a b\n$"), r.out)
  end
end)

T("tam-restart-shell asks the session owner and reports no answer", function()
  local command = ROOT .. "/src/commands/tam-restart-shell/tam-restart-shell"
  for _, init in ipairs({ "openrc", "runit" }) do
    local tmp = H.tmpdir("restart-shell")
    local bin, request = tmp .. "/bin", tmp .. "/tam-pane-session.restart-dock"
    recorders(bin, { "systemctl", "sleep" })
    H.run({ "ln", "-s", "/bin/rm", bin .. "/rm" })
    local env = { PATH = bin, TEST_LOG = tmp .. "/log", XDG_RUNTIME_DIR = tmp, TAM_SESSION_INIT = init }
    H.eq(H.run({ "/bin/bash", command }, { env = env, timeout = 10 }).code, 0)
    H.ok(not H.exists(request), "no request without a session")
    H.write(tmp .. "/tam-pane-session.ready", "")
    local r = H.run({ "/bin/bash", command }, { env = env, timeout = 30 })
    H.eq(r.code, 1)
    H.contains(r.err, "did not restart the dock")
    H.ok(not H.exists(request), "an unanswered request is withdrawn")
    -- The owner's answer is the removal of the request.
    H.write(bin .. "/sleep", '#!/bin/bash\n[[ -e $XDG_RUNTIME_DIR/tam-pane-session.restart-dock ]] || exit 1\nrm "$XDG_RUNTIME_DIR/tam-pane-session.restart-dock"\n')
    H.eq(H.run({ "/bin/bash", command }, { env = env, timeout = 10 }).code, 0)
    H.ok(not H.read(tmp .. "/log"):find("systemctl", 1, true))
  end
end)

T("run sends the compositor's messages to the journal", function()
  local tmp = H.tmpdir("session-owner")
  local argv_seen = nil
  local handle = {
    poll = function(self) return 0 end,
    wait = function(self, timeout) return 0 end,
  }
  local code = owner.run({ "/usr/bin/tam-pane", "-c", "/cfg/tam-pane.lua" }, {
    getenv = function(k)
      if k == "XDG_RUNTIME_DIR" then return tmp end
      return nil
    end,
    run = function(argv, opts) return 0 end,
    popen = function(argv)
      argv_seen = {}
      for i, a in ipairs(argv) do argv_seen[i] = a end
      return handle
    end,
    initialize = function() end,
    clear_environment = function() end,
    install_signals = function() return nil end,
    stopping = function() return false end,
    now = function() return 0 end,
    sleep = function() end,
  })
  H.eq(code, 0)
  local tail = {}
  local seen = false
  for _, v in ipairs(argv_seen) do
    if seen then tail[#tail + 1] = v end
    if v == "--" and not seen then seen = true end
  end
  H.eq(tail, { "/usr/bin/systemd-cat", "--identifier=tam-pane", "--level-prefix=true", "--",
    "/usr/bin/tam-pane", "-c", "/cfg/tam-pane.lua" })
  local lock = tmp .. "/tam-pane-session.lock"
  local mode = H.run({ "stat", "-c", "%a", lock }).out:gsub("%s+$", "")
  H.eq(mode, "600", "session lock must be created with mode 0600, not 0000")
  -- A second launch in the same runtime dir must succeed after the first exits.
  local code2 = owner.run({ "/usr/bin/tam-pane", "-c", "/cfg/tam-pane.lua" }, {
    getenv = function(k)
      if k == "XDG_RUNTIME_DIR" then return tmp end
      return nil
    end,
    run = function(argv, opts) return 0 end,
    popen = function(argv) return handle end,
    initialize = function() end,
    clear_environment = function() end,
    install_signals = function() return nil end,
    stopping = function() return false end,
    now = function() return 0 end,
    sleep = function() end,
  })
  H.eq(code2, 0)
end)

T("run releases failed session units before creating the scope", function()
  local tmp = H.tmpdir("session-owner-failed")
  local calls = {}
  local handle = {
    poll = function() return 0 end,
    wait = function() return 0 end,
  }
  local function launch(members)
    calls = {}
    return owner.run({ "/usr/bin/tam-pane" }, {
      getenv = function(k) return k == "XDG_RUNTIME_DIR" and tmp or nil end,
      run = function(argv)
        calls[#calls + 1] = table.concat(argv, " ")
        if argv[3] == "show" then return 0, members end
        return 0
      end,
      popen = function() calls[#calls + 1] = "scope"; return handle end,
      initialize = function() end,
      clear_environment = function() end,
      install_signals = function() return nil end,
      stopping = function() return false end,
      now = function() return 0 end,
      sleep = function() end,
    })
  end
  local function index(value)
    for i, v in ipairs(calls) do if v == value then return i end end
  end
  H.eq(launch("tam-ring-polkit.service tam-pane-session.scope\n"), 0)
  local reset = index("/usr/bin/systemctl --user reset-failed tam-ring-polkit.service tam-pane-session.scope")
  H.ok(reset, "failed session units must be reset")
  H.ok(reset < index("scope"), "reset must come before the scope is created")
  -- With no members, a bare reset-failed would clear unrelated failures.
  H.eq(launch("\n"), 0)
  H.eq(index("/usr/bin/systemctl --user reset-failed"), nil)
end)

T("ready refuses missing socket without changing user manager", function()
  local calls = {}
  local env = { WAYLAND_DISPLAY = "wayland-9" }
  H.raises_like(function()
    owner.ready({
      run = recording_run(calls, 0),
      getenv = function(k) return env[k] end,
      now = function() return 0 end,
      sleep = function() end,
    })
  end, "compositor sockets are missing")
  H.eq(calls, {})
end)

-- Run ready or clear_environment with a login environment and a manager
-- listing, and return each call as one line.
local function graphics_calls(action, login, listing)
  local env = { WAYLAND_DISPLAY = "wayland-9", TAM_PANE_SOCKET = "/tmp/pane" }
  for k, v in pairs(login) do env[k] = v end
  local lines = {}
  owner[action]({
    run = function(argv)
      lines[#lines + 1] = table.concat(argv, " ") .. " "
      return 0, argv[3] == "show-environment" and listing or ""
    end,
    getenv = function(k) return env[k] end,
    now = function() return 0 end,
    sleep = function() end,
  })
  return lines
end

local function find(lines, text)
  for _, line in ipairs(lines) do
    if line:find(text, 1, true) then return line end
  end
end

local DRAWING = { MESA_LOADER_DRIVER_OVERRIDE = "kms_swrast",
  LIBGL_ALWAYS_SOFTWARE = "1", GALLIUM_DRIVER = "llvmpipe" }

T("ready passes the login's software drawing settings", function()
  local lines = graphics_calls("ready", DRAWING, "")
  local update = find(lines, "dbus-update-activation-environment --systemd")
  for key, value in pairs(DRAWING) do H.contains(update, " " .. key .. "=" .. value .. " ") end
  H.contains(update, " TAMLINUX_GRAPHICS_ENV=MESA_LOADER_DRIVER_OVERRIDE,LIBGL_ALWAYS_SOFTWARE,GALLIUM_DRIVER ")
  H.eq(find(lines, "unset-environment"), nil)
end)

T("ready passes no drawing variable that is unset or empty", function()
  local lines = graphics_calls("ready", { GALLIUM_DRIVER = "" }, "LIBGL_ALWAYS_SOFTWARE=1\n")
  for key in pairs(DRAWING) do H.eq(find(lines, key), nil) end
  H.eq(find(lines, "TAMLINUX_GRAPHICS_ENV"), nil)
  H.eq(find(lines, "unset-environment"), nil)
end)

T("ready removes only what an earlier session passed", function()
  local listing = "LIBGL_ALWAYS_SOFTWARE=1\nGALLIUM_DRIVER=softpipe\n"
    .. "TAMLINUX_GRAPHICS_ENV=LIBGL_ALWAYS_SOFTWARE\n"
  local lines = graphics_calls("ready", {}, listing)
  H.eq(find(lines, "unset-environment"),
    "/usr/bin/systemctl --user unset-environment TAMLINUX_GRAPHICS_ENV LIBGL_ALWAYS_SOFTWARE ")
end)

T("logout removes the drawing settings the login set", function()
  local set = graphics_calls("clear_environment", DRAWING, "")
  local unset = find(set, "unset-environment")
  for key in pairs(DRAWING) do H.contains(unset, " " .. key .. " ") end
  H.contains(unset, " TAMLINUX_GRAPHICS_ENV ")
  H.eq(find(set, "GALLIUM_DRIVER="), nil)
  local plain = graphics_calls("clear_environment", {}, "")
  H.eq(find(plain, "GALLIUM_DRIVER"), nil)
  H.eq(find(plain, "TAMLINUX_GRAPHICS_ENV"), nil)
end)

T("command timeout stops a silent child", function()
  local start = os.time()
  H.raises_like(function()
    gate._run_cmd({ "/bin/sh", "-c", "exec sleep 5" }, { stdout = "capture", timeout = 0.2 })
  end, "timed out")
  H.eq(os.time() - start < 4, true)
end)

T("slow stopping session waits and timeout refuses start", function()
  local now = 0
  local function sleep(seconds) now = now + seconds end
  local count = 0
  local function probe()
    count = count + 1
    return count <= 34
  end
  gate.wait(probe, function() return now end, sleep)
  local first = now
  H.raises_like(function()
    gate.wait(function() return true end, function() return now end, sleep, 2)
  end, "previous graphical session is still stopping")
  H.eq(first, 17)
  H.eq(now, 19)
end)

local function busy_case(active, pgrep_codes)
  local calls = {}
  local idx = 0
  local function run(argv, opts)
    local copy = {}
    for i, a in ipairs(argv) do copy[i] = a end
    calls[#calls + 1] = copy
    idx = idx + 1
    if idx == 1 then
      return 0, H.json_encode({ { active = active } })
    end
    return pgrep_codes[idx - 1] or 1, ""
  end
  local result = gate.busy({ run = run })
  return result, calls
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
    local result, calls = busy_case(c.active, c.pgrep)
    H.eq(result, c.expected, "case " .. i)
    if #c.pgrep >= 1 then
      local last = calls[2]
      H.eq({ last[#last - 1], last[#last] }, { "-x", "Hyprland" }, "case " .. i)
    end
    if #c.pgrep >= 2 then
      local last = calls[3]
      H.eq({ last[#last - 1], last[#last] }, { "-x", "tam-pane" }, "case " .. i)
    end
  end
  local idx = 0
  H.raises_like(function()
    gate.busy({ run = function(argv, opts)
      idx = idx + 1
      if idx == 1 then return 0, H.json_encode({ { active = "inactive" } }) end
      if idx == 2 then return 1, "" end
      return 2, ""
    end })
  end, "cannot inspect previous compositor tam%-pane")
end)

T("provider failure never means stopped", function()
  H.raises_like(function()
    gate.busy({ run = function(argv, opts)
      error("Command 'systemctl' timed out after 2 seconds", 0)
    end })
  end, "timed out after 2 seconds")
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
  H.write(session .. "/session-owner.lua",
    'local parts = {}\n'
    .. 'for i = 1, #arg do parts[#parts + 1] = string.format("%q", arg[i]) end\n'
    .. 'parts[#parts + 1] = string.format("%q", os.getenv("TAM_PANE_BIN") or "")\n'
    .. 'print("[" .. table.concat(parts, ",") .. "]")\n')
  local start = binary .. "/tam-pane-session"
  -- Without the packaged commands of the computer that runs the test.
  local text, packaged = H.read(SOURCE .. "/tam-pane-session"):gsub(
    ":/usr/bin/tamlinux:/usr/lib/tamlinux/current/bin", "")
  H.eq(packaged, 1)
  H.write(start, text)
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

T("services look in ~/.local/bin first and name no fixed command", function()
  local units = ROOT .. "/src/desktop/systemd/user"
  for _, name in ipairs({ "tamlinux-dock", "tam-crash-watch", "tam-sleep-watch",
    "tamlinux-protocol-shadow-collect" }) do
    local unit = H.read(units .. "/" .. name .. ".service")
    H.contains(unit, "\nExecSearchPath=%h/.local/bin:@PREFIX@/bin:/usr/bin/tamlinux:", name)
    -- A PATH or command folder set here would hide a copy in ~/.local/bin.
    H.ok(not unit:find("PATH=@PREFIX@", 1, true) and not unit:find("TAMLINUX_BIN", 1, true)
      and not unit:find("TAMLINUX_DOCK", 1, true), name)
    for line in unit:gmatch("[^\n]+") do
      if line:match("^Exec%u%l+=") and not line:match("^ExecSearch") then
        H.ok(not line:find("/bin/tam-", 1, true), line)
      end
    end
  end
end)

T("a copy in ~/.local/bin comes first in the session until it is removed", function()
  local root = H.tmpdir("local-first")
  local package = root .. "/package"
  for _, dir in ipairs({ "/bin", "/share/tamlinux/session", "/../.local/bin", "/../.config/tamlinux/session" }) do
    H.mkdirp(package .. dir)
  end
  H.write(root .. "/.config/tamlinux/session/tam-pane.lua", "")
  -- The owner stands in for the session: it reports the command each program finds.
  H.write(package .. "/share/tamlinux/session/session-owner.lua",
    'os.execute("tam-zz-probe; echo bin=${TAMLINUX_BIN-unset}")\n')
  local function program(path, text)
    H.write(path, "#!/bin/sh\necho " .. text .. "\n")
    H.chmod("755", path)
  end
  H.run({ "cp", SOURCE .. "/tam-pane-session", package .. "/bin/tam-pane-session" })
  H.chmod("755", package .. "/bin/tam-pane-session")
  program(package .. "/bin/tam-pane", "pane")
  program(package .. "/bin/tam-zz-probe", "packaged")
  local mine = root .. "/.local/bin/tam-zz-probe"
  program(mine, "mine")
  local function start(extra)
    -- A PATH that already has the folder, but last, as a login shell may.
    local env = { HOME = root, PATH = "/usr/bin:/bin:" .. root .. "/.local/bin", TAM_PANE_BIN = package .. "/bin/tam-pane" }
    for k, v in pairs(extra or {}) do env[k] = v end
    local r = H.run({ package .. "/bin/tam-pane-session" }, { env = env, timeout = 10 })
    H.eq(r.code, 0, r.err)
    return r.out
  end
  if not H.exists("/run/systemd/system") then H.skip("the launcher starts dbus-run-session here") end
  H.eq(start(), "mine\nbin=unset\n")
  H.eq(start({ TAMLINUX_BIN = package .. "/bin" }), "packaged\nbin=" .. package .. "/bin\n")
  os.remove(mine)
  H.eq(start(), "packaged\nbin=unset\n")
end)

T("dock start ignores legacy owner and preserves existing settings", function()
  local tmp = H.tmpdir("dock-start")
  local real_home = os.getenv("HOME")
  if real_home and real_home ~= "" and H.exists(real_home .. "/.local/lib/lua/5.5") then
    H.mkdirp(tmp .. "/.local/lib/lua")
    H.run({ "ln", "-sfn", real_home .. "/.local/lib/lua/5.5", tmp .. "/.local/lib/lua/5.5" })
  end
  local base = { HOME = tmp, PATH = "/usr/local/bin:/usr/bin" }
  local owner_file = tmp .. "/.config/tamlinux/shell/owner"
  H.mkdirp(tmp .. "/.config/tamlinux/shell")
  H.write(owner_file, "quickshell\n")
  local dock_script = ROOT .. "/src/desktop/shell/host/dock_start.lua"
  local fixture_layout = tmp .. "/fixture-dock-layout.json"
  H.write(fixture_layout, '{"version":1,"left":[],"center":[],"right":[]}\n')
  local lua = os.getenv("LUA") or "lua5.5"
  local function dockrun(extra)
    local env = { TAMLINUX_DEFAULT_BAR_LAYOUT = fixture_layout }
    for k, v in pairs(base) do env[k] = v end
    for k, v in pairs(extra or {}) do env[k] = v end
    return H.run({ lua, "-E", dock_script }, { env = env, timeout = 30 })
  end
  local res_rel = dockrun({ TAMLINUX_SURFACE_OWNER = "tam-dock",
    TAMLINUX_DOCK = "relative/tam-dock" })
  H.eq(res_rel.code, 2, res_rel.err)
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

T("initialize skips tam-macro sync once an actions file exists", function()
  local tmp = H.tmpdir("init-actions")
  local cfg = tmp .. "/config"
  H.mkdirp(cfg .. "/tamlinux")

  local calls_without = {}
  local env = { XDG_CONFIG_HOME = cfg }
  owner.initialize({
    getenv = function(k) return env[k] end,
    run = recording_run(calls_without, 0),
  })
  H.eq(#calls_without, 3)
  H.eq(calls_without[3], { "/usr/bin/env", "tam-macro", "sync", "--pane-only" })

  H.write(cfg .. "/tamlinux/actions", "version 1\n")
  local calls_with = {}
  owner.initialize({
    getenv = function(k) return env[k] end,
    run = recording_run(calls_with, 0),
  })
  H.eq(#calls_with, 2)
  for _, c in ipairs(calls_with) do
    H.ne(c[2], "tam-macro")
  end
end)

-- The child gets bare pointers into Lua strings. A garbage collection between
-- building them and exec must not free the environment: on Alpine that ended
-- a real login with "[Errno 14] Bad address: '/usr/bin/env'".
T("a child's environment survives garbage collection before exec", function()
  local function variables(text)
    local list = {}
    for line in text:gmatch("[^\n]+") do
      -- The shell in between sets these itself.
      if not line:match("^_=") and not line:match("^SHLVL=")
        and not line:match("^PWD=") and not line:match("^OLDPWD=") then
        list[#list + 1] = line
      end
    end
    table.sort(list)
    return list
  end
  local pipe = assert(io.popen("/usr/bin/env"))
  local expected = variables(pipe:read("a"))
  pipe:close()
  -- Collect and reuse freed memory at every line the runner executes.
  debug.sethook(function()
    collectgarbage()
    local reuse = {}
    for i = 1, 400 do reuse[i] = ("%05d"):format(i):rep(1 + i % 60) end
  end, "l")
  local ok, code, out = pcall(gate._run_cmd, { "/usr/bin/env" }, { stdout = "capture" })
  debug.sethook()
  H.ok(ok, tostring(code))
  H.eq(code, 0)
  H.eq(variables(out), expected)
end)
