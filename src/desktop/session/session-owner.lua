#!/usr/bin/lua5.5
-- Run one graphical session under the calling login's seat and VT.

local _h = os.getenv("HOME") or ""; package.cpath = (_h ~= "" and (_h .. "/.local/lib/lua/5.5/?.so;") or "") .. "/usr/lib/lua/5.5/?.so;" .. package.cpath
local ffi = require("ffi")

local function script_dir()
  local src = debug.getinfo(1, "S").source
  if src and src:sub(1, 1) == "@" then
    return src:sub(2):match("^(.*)/[^/]*$") or "."
  end
  return "."
end

local DIR = script_dir()

-- The sibling gate module carries the shared subprocess runner.
local gate = dofile(DIR .. "/wait-stopped.lua")

ffi.cdef[[
typedef struct { unsigned long fds_bits[16]; } TamWsSigSet;
typedef struct { uint64_t ssi_signo; int64_t ssi_errno; int64_t ssi_code;
  uint32_t ssi_pid; uint32_t ssi_uid; int32_t ssi_fd; uint32_t ssi_tid;
  uint32_t ssi_band; uint32_t ssi_overrun; uint32_t ssi_trapno;
  int32_t ssi_status; int32_t ssi_int; uint64_t ssi_ptr; uint64_t ssi_utime;
  uint64_t ssi_stime; uint64_t ssi_addr; uint16_t ssi_addr_lsb; uint8_t pad[46]; } TamSoSiginfo;
int sigemptyset(TamWsSigSet *set);
int sigaddset(TamWsSigSet *set, int signum);
int pthread_sigmask(int how, const TamWsSigSet *set, TamWsSigSet *oldset);
int signalfd(int fd, const TamWsSigSet *mask, int flags);
int flock(int fd, int operation);
int getppid(void);
]]
local C = ffi.C
local O_CREAT = 64
local O_RDWR = 2
local O_NOFOLLOW = 131072
local O_CLOEXEC = 524288
local O_NONBLOCK = 2048
local F_GETFD = 1
local F_SETFD = 2
local FD_CLOEXEC = 1
local LOCK_EX = 2
local LOCK_NB = 4
local SIG_BLOCK = 0
local SIGHUP, SIGINT, SIGTERM = 1, 2, 15

local M = {}
M.TARGET = "tam-pane-session.target"
M.SCOPE = "tam-pane-session.scope"
-- tam-pane and the programs it starts write their messages to stderr. Through
-- systemd-cat they reach the journal with a timestamp and libtam's priority
-- prefixes, instead of the console behind the desktop where nothing keeps them.
M.JOURNAL = { "/usr/bin/systemd-cat", "--identifier=tam-pane", "--level-prefix=true", "--" }
M.SYSTEMCTL = { "/usr/bin/systemctl", "--user" }
M.SESSION_ENV = {
  "WAYLAND_DISPLAY", "TAM_PANE_SOCKET", "DISPLAY", "TAMLINUX_SESSION",
  "XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "XDG_SESSION_TYPE",
  "XCURSOR_SIZE", "XCURSOR_THEME", "QT_QPA_PLATFORM", "GDK_BACKEND",
  "MOZ_ENABLE_WAYLAND", "ELECTRON_OZONE_PLATFORM_HINT",
  "TAMLINUX_VERSION_NOTES", "TAMLINUX_STAY_AWAKE_FILE", "TAM_PANE_BIN",
}

-- A login can ask for software drawing, as /etc/profile.d does for a GeForce
-- 9400M. The systemd user manager does not read the login shell, so pass these
-- on. Only a set value is passed: Mesa takes an empty driver name literally.
-- GRAPHICS_MARK lists what was passed, so a later login without them removes
-- those and leaves the user's own manager settings alone.
M.GRAPHICS_ENV = { "MESA_LOADER_DRIVER_OVERRIDE", "LIBGL_ALWAYS_SOFTWARE", "GALLIUM_DRIVER" }
M.GRAPHICS_MARK = "TAMLINUX_GRAPHICS_ENV"

local function graphics_set(getenv)
  local names = {}
  for _, key in ipairs(M.GRAPHICS_ENV) do
    if (getenv(key) or "") ~= "" then names[#names + 1] = key end
  end
  return names
end

local function with_defaults(deps)
  local merged = {
    run = gate._run_cmd,
    popen = gate._popen_cmd,
    now = gate._now,
    sleep = gate._sleep,
    getenv = function(k) return os.getenv(k) end,
    lua = "/usr/bin/lua5.5",
    wait_stopped_path = DIR .. "/wait-stopped.lua",
    install_signals = M._install_signals,
    stopping = M._stopping,
    signal_sleep = M._signal_sleep,
  }
  if deps then
    for k, v in pairs(deps) do merged[k] = v end
  end
  return merged
end

local function systemctl(...)
  local argv = { "/usr/bin/systemctl", "--user" }
  for _, a in ipairs({ ... }) do argv[#argv + 1] = a end
  return argv
end

local function key_error(key)
  error("'" .. key .. "'", 0)
end

-- ------------------------------------------------------------ signalfd
function M._install_signals()
  local mask = ffi.new("TamWsSigSet")
  C.sigemptyset(mask)
  C.sigaddset(mask, SIGHUP)
  C.sigaddset(mask, SIGTERM)
  C.sigaddset(mask, SIGINT)
  C.pthread_sigmask(SIG_BLOCK, mask, nil)
  local fd = C.signalfd(-1, mask, O_CLOEXEC + O_NONBLOCK)
  return { fd = fd, stopped = false }
end

local function drain_signals(state)
  if not state or not state.fd or state.fd < 0 then return end
  local buf = ffi.new("TamSoSiginfo")
  while true do
    local n = C.read(state.fd, buf, ffi.sizeof(buf))
    if n and n > 0 then
      state.stopped = true
    else
      break
    end
  end
end

function M._stopping(state)
  if not state then return false end
  drain_signals(state)
  return state.stopped == true
end

function M._signal_sleep(state, seconds)
  if not state or not state.fd or state.fd < 0 then
    gate._sleep(seconds)
    return
  end
  local fds = ffi.new("TamWsPollFd[1]")
  fds[0].fd = state.fd
  fds[0].events = 1
  C.poll(fds, 1, math.floor(seconds * 1000))
  drain_signals(state)
end

function M._close_signals(state)
  if state and state.fd and state.fd >= 0 then
    C.close(state.fd)
    state.fd = -1
  end
end

-- Remove what an earlier session passed and this login does not set. That
-- happens when the earlier owner was killed before it could clean up.
local function remove_stale_graphics(d)
  local _, listing = d.run(systemctl("show-environment"), { timeout = 10, stdout = "capture" })
  local mark = ("\n" .. (listing or "")):match("\n" .. M.GRAPHICS_MARK .. "=([%u%d_,]+)")
  if not mark then return end
  local passed = {}
  for key in mark:gmatch("[^,]+") do passed[key] = true end
  local argv = systemctl("unset-environment", M.GRAPHICS_MARK)
  for _, key in ipairs(M.GRAPHICS_ENV) do
    if passed[key] and (d.getenv(key) or "") == "" then argv[#argv + 1] = key end
  end
  d.run(argv, { timeout = 10 })
end

-- OpenRC and runit have no systemd user manager. The owner supervises the
-- session's processes itself.
local function direct(getenv)
  local init = getenv("TAM_SESSION_INIT")
  return init == "openrc" or init == "runit"
end

function M.clear_environment(deps)
  local d = with_defaults(deps)
  local assignments = {}
  for _, key in ipairs(M.SESSION_ENV) do assignments[#assignments + 1] = key .. "=" end
  local first = { "/usr/bin/dbus-update-activation-environment" }
  for _, a in ipairs(assignments) do first[#first + 1] = a end
  local second = systemctl("unset-environment")
  for _, key in ipairs(M.SESSION_ENV) do second[#second + 1] = key end
  local passed = graphics_set(d.getenv)
  for _, key in ipairs(passed) do second[#second + 1] = key end
  if #passed > 0 then second[#second + 1] = M.GRAPHICS_MARK end
  d.run(first, { timeout = 10 })
  d.run(second, { timeout = 10 })
end

function M.ready(deps)
  local d = with_defaults(deps)
  local function env(key) return d.getenv(key) end
  if not env("WAYLAND_DISPLAY") or env("WAYLAND_DISPLAY") == ""
    or not env("TAM_PANE_SOCKET") or env("TAM_PANE_SOCKET") == "" then
    error("compositor sockets are missing", 0)
  end
  local unmanaged = direct(env)
  local update = { "/usr/bin/dbus-update-activation-environment" }
  if not unmanaged then update[#update + 1] = "--systemd" end
  for _, key in ipairs(M.SESSION_ENV) do
    update[#update + 1] = key .. "=" .. (env(key) or "")
  end
  local passed = graphics_set(env)
  for _, key in ipairs(passed) do update[#update + 1] = key .. "=" .. env(key) end
  if not unmanaged then
    remove_stale_graphics(d)
    if #passed > 0 then
      update[#update + 1] = M.GRAPHICS_MARK .. "=" .. table.concat(passed, ",")
    end
  end
  d.run(update, { timeout = 10, check = true })
  if unmanaged then
    local path = assert(env("XDG_RUNTIME_DIR")) .. "/tam-pane-session.ready"
    local file = assert(io.open(path .. ".new", "wb"))
    assert(file:write(env("WAYLAND_DISPLAY"), "\0", env("TAM_PANE_SOCKET"), "\0"))
    assert(file:close())
    assert(os.rename(path .. ".new", path))
    return
  end
  -- Stop the previous frontend and GTK activation before taking new requests.
  d.run(systemctl("stop", "xdg-desktop-portal.service"), { timeout = 10, check = true })
  -- The GTK backend is optional: stopping a unit that is not installed fails.
  d.run(systemctl("stop", "xdg-desktop-portal-gtk.service"), { timeout = 10 })
  local backend = "org.freedesktop.impl.portal.desktop.tamlinux"
  local deadline = d.now() + 6
  while d.run({ "/usr/bin/busctl", "--user", "--quiet", "status", backend },
    { timeout = 2, stdout = "devnull", stderr = "devnull" }) ~= 0 do
    if d.now() >= deadline then
      io.stderr:write("Tamlinux: screen capture portal did not register\n")
      break
    end
    d.sleep(0.1)
  end
  d.run(systemctl("start", M.TARGET), { timeout = 15, check = true })
end

local function user_actions_file(d)
  local override = d.getenv("TAMLINUX_ACTIONS_FILE")
  if override and override ~= "" then return override end
  local xdg = d.getenv("XDG_CONFIG_HOME")
  if xdg and xdg ~= "" then return xdg .. "/tamlinux/actions" end
  local home = d.getenv("HOME")
  if home and home ~= "" then return home .. "/.config/tamlinux/actions" end
  return nil
end

-- A Tamlinux command, found on the PATH that tam-pane-session set each time it
-- starts: a copy in ~/.local/bin comes before the packaged one.
local function command(...) return { "/usr/bin/env", ... } end

function M.initialize(deps)
  local d = with_defaults(deps)
  d.run(command("tam-theme-init"), { check = true })
  d.run(command("tam-session-init"), { check = true, stdout = "devnull" })
  local af = user_actions_file(d)
  local has_actions = false
  if af then
    local f = io.open(af, "rb")
    if f then f:close(); has_actions = true end
  end
  if not has_actions then
    local ok = pcall(d.run, command("tam-macro", "sync", "--pane-only"), { check = true })
    if not ok then
      io.stderr:write("Tamlinux could not refresh tam-pane macros; using existing bindings.\n")
    end
  end
end

-- systemd keeps a failed unit loaded, and with it every unit it refers to. A
-- service that exits nonzero when the compositor closes therefore keeps the
-- target and the finished scope loaded, and systemd refuses to create a scope
-- whose name is still loaded. The journal keeps the record of the failure.
function M.release_previous(deps)
  local d = with_defaults(deps)
  local _, members = d.run(systemctl("show", "--property=ConsistsOf", "--value", M.TARGET),
    { timeout = 10, stdout = "capture" })
  local reset = systemctl("reset-failed")
  local first = #reset
  for unit in (members or ""):gmatch("%S+") do reset[#reset + 1] = unit end
  if #reset > first then d.run(reset, { timeout = 10, stderr = "devnull" }) end
end

-- The session lock serializes the ready handoff. Only supervise children
-- started by this login. The compositor owns its capture backend. The dock
-- and sleep lock restart after a failure, as their systemd units do.
-- tam-restart-audio and tam-restart-shell ask for a restart by creating a
-- file in the private runtime directory. The owner removes it once the new
-- processes have started. Only the owner signals them, so no other process
-- can be hit by mistake.
local function parse_link_fd(getenv)
  local raw = getenv("TAM_BALM_LINK_FD")
  if type(raw) ~= "string" or not raw:match("^%d+$") then return nil end
  local fd = tonumber(raw)
  if not fd or fd < 3 then return nil end
  return fd
end

local function set_cloexec(fd)
  if not fd then return end
  local flags = C.fcntl(fd, F_GETFD, 0)
  if flags >= 0 and (flags % 2) == 0 then
    C.fcntl(fd, F_SETFD, flags + FD_CLOEXEC)
  end
end

local RESTART_SECONDS = 2
local function direct_session(d, runtime, argv, stopping, pause, link_fd)
  local path = runtime .. "/tam-pane-session.ready"
  local children = {}
  local bus_launcher = C.getppid()
  local function start(cmd, opts)
    local handle = d.popen(cmd, opts)
    children[#children + 1] = handle
    return handle
  end
  local function stop(handles)
    for i = #handles, 1, -1 do
      if not handles[i]:poll() then C.kill(handles[i].pid, SIGTERM) end
    end
    for _, child in ipairs(handles) do
      if not pcall(child.wait, child, 3) and not child:poll() then
        C.kill(child.pid, 9)
        pcall(child.wait, child, 2)
      end
    end
  end
  -- A process stuck in a device call outlives SIGKILL. It stays listed, so
  -- logout tries again.
  local function forget(handle)
    if not handle:poll() then return end
    for i, child in ipairs(children) do
      if child == handle then table.remove(children, i); return end
    end
  end
  local restartable = {}
  local function keep(name, cmd)
    restartable[#restartable + 1] = { name = name, cmd = cmd, handle = start(cmd) }
  end
  local function restart_failed()
    for _, entry in ipairs(restartable) do
      if entry.due then
        if d.now() >= entry.due then
          entry.handle, entry.due = start(entry.cmd), nil
        end
      elseif entry.handle then
        local status = entry.handle:poll()
        if status then
          forget(entry.handle)
          entry.handle = nil
          if status ~= 0 then
            io.stderr:write(("Tamlinux session: %s stopped (%d); restarting\n"):format(entry.name, status))
            entry.due = d.now() + RESTART_SECONDS
          end
        end
      end
    end
  end
  local audio = {}
  local audio_request = runtime .. "/tam-pane-session.restart-audio"
  local dock_request = runtime .. "/tam-pane-session.restart-dock"
  local function requested(file)
    local f = io.open(file, "rb")
    if f then f:close() end
    return f ~= nil
  end
  local function start_audio()
    for _, entry in ipairs(audio) do entry.handle = start(entry.cmd) end
  end
  local function restart_requested()
    if requested(audio_request) then
      local handles = {}
      for _, entry in ipairs(audio) do handles[#handles + 1] = entry.handle end
      stop(handles)
      for _, handle in ipairs(handles) do forget(handle) end
      start_audio()
      os.remove(audio_request)
    end
    if requested(dock_request) then
      for _, entry in ipairs(restartable) do
        if entry.name == "tam-dock" then
          if entry.handle then
            stop({ entry.handle })
            forget(entry.handle)
          end
          entry.handle, entry.due = start(entry.cmd), nil
        end
      end
      os.remove(dock_request)
    end
  end
  local function run()
    os.remove(path)
    os.remove(audio_request)
    os.remove(dock_request)
    local pane = start(argv, link_fd and { keep_fd = link_fd } or nil)
    if link_fd then C.close(link_fd); link_fd = nil end
    local deadline = d.now() + 30
    local active = false
    while not stopping() and C.getppid() == bus_launcher do
      local status = pane:poll()
      if status then return status end
      if not active then
        local ready = io.open(path, "rb")
        if ready then
          local display, socket = ready:read("a"):match("^([^%z]+)%z([^%z]+)%z$")
          ready:close()
          assert(display and socket, "invalid compositor readiness data")
          local function service(...)
            return command("WAYLAND_DISPLAY=" .. display, "TAM_PANE_SOCKET=" .. socket, ...)
          end
          for _, name in ipairs({ "pipewire", "wireplumber", "pipewire-pulse" }) do
            audio[#audio + 1] = { cmd = service("/usr/bin/" .. name) }
          end
          start_audio()
          keep("tam-sleep-watch", service("tam-sleep-watch", "tam-system-sleep-lock"))
          keep("tam-dock", service("/usr/bin/lua5.5", "-E", DIR .. "/../shell/host/dock_start.lua"))
          active = true
        elseif d.now() >= deadline then
          error("graphical session did not become ready", 0)
        end
      else
        restart_requested()
        restart_failed()
      end
      pause(active and 0.5 or 0.2)
    end
    return 0
  end
  local ok, result = pcall(run)
  stop(children)
  os.remove(path)
  os.remove(audio_request)
  os.remove(dock_request)
  if not ok then error(result, 0) end
  return result
end

function M.run(argv, deps)
  local d = with_defaults(deps)
  local runtime = d.getenv("XDG_RUNTIME_DIR")
  if not runtime then key_error("XDG_RUNTIME_DIR") end
  local path = runtime .. "/tam-pane-session.lock"
  local fd = C.open(path, O_CREAT + O_RDWR + O_NOFOLLOW + O_CLOEXEC, ffi.cast("unsigned int", 384))
  if fd < 0 then
    local e = ffi.errno()
    error(("[Errno %d] %s: '%s'"):format(e, ffi.string(C.strerror(e)), path), 0)
  end
  if C.flock(fd, LOCK_EX + LOCK_NB) ~= 0 then
    local e = ffi.errno()
    C.close(fd)
    error(("[Errno %d] %s"):format(e, ffi.string(C.strerror(e))), 0)
  end
  local child = nil
  local state = nil
  local function stopping()
    if d.stopping then return d.stopping(state) end
    return state ~= nil and state.stopped == true
  end
  local link_fd = parse_link_fd(d.getenv)
  if link_fd then set_cloexec(link_fd) end
  local function body()
    if direct(d.getenv) then
      ;(d.initialize or M.initialize)(d)
      if d.install_signals then state = d.install_signals() end
      local res = direct_session(d, runtime, argv, stopping, function(seconds)
        if state and d.signal_sleep then d.signal_sleep(state, seconds) else d.sleep(seconds) end
      end, link_fd)
      link_fd = nil
      return res
    end
    d.run({ d.lua or d.luajit, d.wait_stopped_path }, { timeout = 35, check = true })
    M.release_previous(d)
    ;(d.initialize or M.initialize)(d)
    if d.install_signals then state = d.install_signals() end
    local full = {
      "/usr/bin/systemd-run", "--user", "--scope", "--quiet", "--collect",
      "--slice=session.slice", "--unit=" .. M.SCOPE,
      "--property=PartOf=" .. M.TARGET, "--",
    }
    for _, a in ipairs(M.JOURNAL) do full[#full + 1] = a end
    for _, a in ipairs(argv) do full[#full + 1] = a end
    child = d.popen(full, link_fd and { keep_fd = link_fd } or nil)
    if link_fd then C.close(link_fd); link_fd = nil end
    local deadline = d.now() + 30
    local active = false
    local last_code = child:poll()
    while not stopping() and last_code == nil do
      if not active then
        active = d.run(systemctl("is-active", "--quiet", M.TARGET),
          { timeout = 3 }) == 0
        if not active and d.now() >= deadline then
          error("graphical session did not become ready", 0)
        end
      end
      if state and d.signal_sleep then
        d.signal_sleep(state, active and 0.5 or 0.2)
      else
        d.sleep(active and 0.5 or 0.2)
      end
      last_code = child:poll()
    end
    return last_code or 0
  end
  local ok, res = pcall(body)
  if child ~= nil then
    local ok2, err2 = pcall(function()
      d.run(systemctl("stop", M.TARGET), { timeout = 20, check = true })
      if child:poll() == nil then
        d.run(systemctl("stop", M.SCOPE), { timeout = 10 })
      end
      child:wait(5)
    end)
    local ok3, err3 = pcall(function()
      ;(d.clear_environment or M.clear_environment)(d)
    end)
    M._close_signals(state)
    C.close(fd)
    if not ok3 then error(err3, 0) end
    if not ok2 then error(err2, 0) end
    if not ok then error(res, 0) end
    return res
  end
  M._close_signals(state)
  C.close(fd)
  if not ok then error(res, 0) end
  return res
end

local function main()
  if #arg == 1 and arg[1] == "ready" then
    M.ready()
    return 0
  elseif #arg > 1 and arg[1] == "run" then
    local argv = {}
    for i = 2, #arg do argv[#argv + 1] = arg[i] end
    return M.run(argv)
  end
  error("expected ready or run COMMAND", 0)
end

local function is_main_script()
  if not arg or not arg[0] then return false end
  local src = debug.getinfo(1, "S").source:sub(2)
  local function base(p) return p:match("([^/]+)$") or p end
  return base(arg[0]) == base(src)
end

if is_main_script() then
  local ok, code = pcall(main)
  if not ok then
    io.stderr:write("Tamlinux session: " .. tostring(code) .. "\n")
    os.exit(1)
  end
  os.exit(code or 0)
end

return M
