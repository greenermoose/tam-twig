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
  local function has(value)
    for _, v in ipairs(calls[1]) do
      if v == value then return true end
    end
    return false
  end
  H.ok(has("WAYLAND_DISPLAY=wayland-9"))
  H.ok(has("TAM_PANE_SOCKET=/tmp/pane"))
  H.eq(calls[2][3], "stop")
  local has_portal = false
  for _, v in ipairs(calls[3]) do
    if v == "org.freedesktop.impl.portal.desktop.tamlinux" then has_portal = true end
  end
  H.ok(has_portal)
  H.eq(calls[4], { "/usr/bin/systemctl", "--user", "start", "tam-pane-session.target" })
end)

T("OpenRC starts helpers only after compositor readiness and reaps them on exit", function()
  local tmp = H.tmpdir("openrc")
  local env = { XDG_RUNTIME_DIR = tmp, TAM_SESSION_INIT = "openrc", TAMLINUX_BIN = "/bin",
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
  H.eq(commands[5][4], "/bin/tam-sleep-watch")
  H.eq(commands[6][3], "TAM_PANE_SOCKET=/tmp/pane")
  H.eq(waited, 6)
  H.ok(not io.open(tmp .. "/tam-pane-session.ready", "r"))
end)

T("OpenRC restarts a failed dock without ending the session", function()
  local tmp = H.tmpdir("openrc-restart")
  local env = { XDG_RUNTIME_DIR = tmp, TAM_SESSION_INIT = "openrc", TAMLINUX_BIN = "/bin",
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
  local lua = os.getenv("LUA") or "lua"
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
