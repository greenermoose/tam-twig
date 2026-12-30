#!/usr/bin/lua5.5
-- Wait briefly for a previous graphical session to finish; never stop it ourselves.
-- Also loadable as a module (M.busy / M.wait); the runner helpers are shared
-- with session-owner.lua, which loads this file as a sibling.

local _h = os.getenv("HOME") or ""; package.cpath = (_h ~= "" and (_h .. "/.local/lib/lua/5.5/?.so;") or "") .. "/usr/lib/lua/5.5/?.so;" .. package.cpath
local ffi = require("ffi")

ffi.cdef[[
typedef struct { long tv_sec; long tv_nsec; } TamWsTimespec;
typedef struct { int fd; short events; short revents; } TamWsPollFd;
typedef struct { unsigned long fds_bits[16]; } TamWsSigSet;
int sigemptyset(TamWsSigSet *set);
int pthread_sigmask(int how, const TamWsSigSet *set, TamWsSigSet *oldset);
int clock_gettime(int clk_id, TamWsTimespec *tp);
int nanosleep(const TamWsTimespec *req, TamWsTimespec *rem);
unsigned int getuid(void);
int pipe2(int fds[2], int flags);
int fork(void);
int execve(const char *pathname, char *const argv[], char *const envp[]);
int waitpid(int pid, int *status, int options);
int dup2(int oldfd, int newfd);
int close(int fd);
void _exit(int status);
int kill(int pid, int sig);
long read(int fd, void *buf, unsigned long count);
long write(int fd, const void *buf, unsigned long count);
int fcntl(int fd, int cmd, int arg);
int poll(TamWsPollFd *fds, unsigned long nfds, int timeout);
int open(const char *pathname, int flags, ...);
char *strerror(int errnum);
extern char **environ;
]]
local C = ffi.C
local CLOCK_MONOTONIC = 1
local WNOHANG = 1
local O_CLOEXEC = 524288
local O_NONBLOCK = 2048
local O_WRONLY = 1
local F_GETFD = 1
local F_SETFD = 2
local FD_CLOEXEC = 1
local F_GETFL = 3
local F_SETFL = 4
local SIGKILL = 9
local POLLIN = 1

local M = {}
M.COMPOSITORS = { "Hyprland", "tam-pane" }

local function now()
  local ts = ffi.new("TamWsTimespec")
  C.clock_gettime(CLOCK_MONOTONIC, ts)
  return tonumber(ts.tv_sec) + tonumber(ts.tv_nsec) / 1e9
end
M._now = now

local function sleep(sec)
  if not sec or sec <= 0 then return end
  local ts = ffi.new("TamWsTimespec")
  ts.tv_sec = math.floor(sec)
  ts.tv_nsec = math.floor((sec - math.floor(sec)) * 1e9)
  C.nanosleep(ts, nil)
end
M._sleep = sleep

local function decode_status(status)
  if status % 128 == 0 then
    return math.floor(status / 256) % 256
  end
  return -(status % 128)
end

local function join_cmd(argv)
  return table.concat(argv, " ")
end

-- The arrays hold bare pointers into Lua strings. The caller must keep argv
-- and the returned envlist in locals until exec, or a garbage collection can
-- free the strings first.
local function argv_arrays(argv)
  local cargv = ffi.new("const char *[?]", #argv + 1)
  for i, a in ipairs(argv) do cargv[i - 1] = a end
  cargv[#argv] = nil
  local envlist = {}
  local ep = C.environ
  if ep ~= nil then
    local i = 0
    while ep[i] ~= nil do
      envlist[#envlist + 1] = ffi.string(ep[i])
      i = i + 1
    end
  end
  local cenvp = ffi.new("const char *[?]", #envlist + 1)
  for i, e in ipairs(envlist) do cenvp[i - 1] = e end
  cenvp[#envlist] = nil
  return cargv, cenvp, envlist
end

-- fork + execve; on_child(fd targets) runs in the child before exec.
-- Returns pid, exec_errno (nil on successful exec).
local function spawn(argv, on_child)
  local cargv, cenvp, envlist = argv_arrays(argv)
  local errpipe = ffi.new("int[2]")
  if C.pipe2(errpipe, O_CLOEXEC) ~= 0 then
    error(("[Errno %d] %s"):format(ffi.errno(), ffi.string(C.strerror(ffi.errno()))), 0)
  end
  local pid = C.fork()
  if pid < 0 then
    local e = ffi.errno()
    C.close(errpipe[0]); C.close(errpipe[1])
    error(("[Errno %d] %s"):format(e, ffi.string(C.strerror(e))), 0)
  end
  if pid == 0 then
    C.close(errpipe[0])
    if on_child then on_child() end
    local empty = ffi.new("TamWsSigSet")
    C.sigemptyset(empty)
    C.pthread_sigmask(2, empty, nil) -- SIG_SETMASK: children start unblocked
    C.execve(argv[1], ffi.cast("char *const *", cargv), ffi.cast("char *const *", cenvp))
    local e = ffi.errno()
    local buf = ffi.new("int[1]", e)
    C.write(errpipe[1], buf, 4)
    C._exit(127)
  end
  local _ = envlist -- held until the child has its copy
  C.close(errpipe[1])
  local ebuf = ffi.new("int[1]")
  local n = C.read(errpipe[0], ebuf, 4)
  C.close(errpipe[0])
  if n == 4 then
    local status = ffi.new("int[1]")
    C.waitpid(pid, status, 0)
    return pid, tonumber(ebuf[0])
  end
  return pid, nil
end

-- Run a command to completion. opts: timeout (seconds), check (raise on
-- nonzero exit), stdout/stderr: "inherit" (default), "devnull" or "capture".
-- Returns code, captured_stdout, captured_stderr.
local function run_cmd(argv, opts)
  opts = opts or {}
  local out_pipe, err_pipe
  local function make_pipe()
    local p = ffi.new("int[2]")
    if C.pipe2(p, O_CLOEXEC) ~= 0 then
      local e = ffi.errno()
      error(("[Errno %d] %s"):format(e, ffi.string(C.strerror(e))), 0)
    end
    return p
  end
  if opts.stdout == "capture" then out_pipe = make_pipe() end
  if opts.stderr == "capture" then err_pipe = make_pipe() end
  local devnull_fd = nil
  local function devnull()
    if devnull_fd == nil then
      devnull_fd = C.open("/dev/null", O_WRONLY)
    end
    return devnull_fd
  end
  local pid, exec_errno = spawn(argv, function()
    if out_pipe then C.dup2(out_pipe[1], 1) end
    if opts.stdout == "devnull" then C.dup2(devnull(), 1) end
    if err_pipe then C.dup2(err_pipe[1], 2) end
    if opts.stderr == "devnull" then C.dup2(devnull(), 2) end
  end)
  if out_pipe then C.close(out_pipe[1]) end
  if err_pipe then C.close(err_pipe[1]) end
  if exec_errno then
    if out_pipe then C.close(out_pipe[0]) end
    if err_pipe then C.close(err_pipe[0]) end
    error(("[Errno %d] %s: '%s'"):format(exec_errno,
      ffi.string(C.strerror(exec_errno)), argv[1]), 0)
  end
  local readers = {}
  local function watch(pipe, target)
    if not pipe then return end
    local flags = C.fcntl(pipe[0], F_GETFL, 0)
    C.fcntl(pipe[0], F_SETFL, ffi.cast("int", flags + O_NONBLOCK))
    readers[#readers + 1] = { fd = pipe[0], buf = {}, done = false, target = target }
  end
  watch(out_pipe, "out")
  watch(err_pipe, "err")
  local function drain(r)
    local chunk = ffi.new("char[4096]")
    while true do
      local n = C.read(r.fd, chunk, 4096)
      if n and n > 0 then
        r.buf[#r.buf + 1] = ffi.string(chunk, n)
      elseif n == 0 then
        r.done = true
        break
      else
        break
      end
    end
  end
  local status = ffi.new("int[1]")
  local done = false
  local code = nil
  local deadline = opts.timeout and (now() + opts.timeout) or nil
  while not done do
    for _, r in ipairs(readers) do if not r.done then drain(r) end end
    local w = C.waitpid(pid, status, WNOHANG)
    if w == pid then
      done = true
      code = decode_status(tonumber(status[0]))
    elseif deadline and now() >= deadline then
      C.kill(pid, SIGKILL)
      C.waitpid(pid, status, 0)
      for _, r in ipairs(readers) do C.close(r.fd) end
      error(("Command '%s' timed out after %s seconds"):format(
        join_cmd(argv), tostring(opts.timeout)), 0)
    else
      if #readers > 0 then
        local fds = ffi.new("TamWsPollFd[?]", #readers)
        for i, r in ipairs(readers) do
          fds[i - 1].fd = r.fd
          fds[i - 1].events = POLLIN
        end
        C.poll(ffi.cast("void *", fds), #readers, 10)
      else
        sleep(0.01)
      end
    end
  end
  for _, r in ipairs(readers) do
    drain(r)
    C.close(r.fd)
  end
  local captured = {}
  for _, r in ipairs(readers) do captured[r.target] = table.concat(r.buf) end
  if opts.check and code ~= 0 then
    error(("Command '%s' returned non-zero exit status %d"):format(
      join_cmd(argv), code), 0)
  end
  return code, captured.out, captured.err
end
M._run_cmd = run_cmd

-- Start a child with inherited stdio; returns a handle with poll/wait.
-- opts.keep_fd clears FD_CLOEXEC on that descriptor in the child only.
local function popen_cmd(argv, opts)
  local keep_fd = opts and opts.keep_fd
  local on_child = nil
  if keep_fd then
    on_child = function()
      local flags = C.fcntl(keep_fd, F_GETFD, 0)
      if flags >= 0 then
        local cleared = flags - (flags % 2 == 1 and FD_CLOEXEC or 0)
        C.fcntl(keep_fd, F_SETFD, cleared)
      end
    end
  end
  local pid, exec_errno = spawn(argv, on_child)
  if exec_errno then
    error(("[Errno %d] %s: '%s'"):format(exec_errno,
      ffi.string(C.strerror(exec_errno)), argv[1]), 0)
  end
  local h = { pid = pid, _code = nil }
  local status = ffi.new("int[1]")
  function h.poll(self)
    if self._code ~= nil then return self._code end
    local w = C.waitpid(self.pid, status, WNOHANG)
    if w == self.pid then
      self._code = decode_status(tonumber(status[0]))
      return self._code
    end
    return nil
  end
  function h.wait(self, timeout)
    local got = self:poll()
    if got ~= nil then return got end
    local deadline = timeout and (now() + timeout) or nil
    while true do
      got = self:poll()
      if got ~= nil then return got end
      if deadline and now() >= deadline then
        error(("Command '%s' timed out after %s seconds"):format(
          join_cmd(argv), tostring(timeout)), 0)
      end
      sleep(0.01)
    end
  end
  return h
end
M._popen_cmd = popen_cmd

-- ------------------------------------------------------------ JSON decode
local JSON_NULL = setmetatable({}, { __tostring = function() return "null" end })
M._JSON_NULL = JSON_NULL

local function utf8_encode(cp)
  if cp < 0x80 then
    return string.char(cp)
  elseif cp < 0x800 then
    return string.char(0xC0 + math.floor(cp / 0x40), 0x80 + (cp % 0x40))
  elseif cp < 0x10000 then
    return string.char(0xE0 + math.floor(cp / 0x1000), 0x80 + (math.floor(cp / 0x40) % 0x40),
      0x80 + (cp % 0x40))
  end
  return string.char(0xF0 + math.floor(cp / 0x40000), 0x80 + (math.floor(cp / 0x1000) % 0x40),
    0x80 + (math.floor(cp / 0x40) % 0x40), 0x80 + (cp % 0x40))
end

local function json_decode(s)
  local pos = 1
  local len = #s
  local parse_value
  local function fail(msg) error("JSON error at " .. pos .. ": " .. msg, 0) end
  local function ws()
    while pos <= len and s:sub(pos, pos):find("%s") do pos = pos + 1 end
  end
  local function parse_string()
    pos = pos + 1
    local out = {}
    while pos <= len do
      local c = s:sub(pos, pos)
      if c == '"' then
        pos = pos + 1
        return table.concat(out)
      elseif c == "\\" then
        local e = s:sub(pos + 1, pos + 1)
        local simple = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b",
          f = "\f", n = "\n", r = "\r", t = "\t" }
        if simple[e] then
          out[#out + 1] = simple[e]
          pos = pos + 2
        elseif e == "u" then
          local hex = s:sub(pos + 2, pos + 5)
          if not hex:match("^%x%x%x%x$") then fail("bad \\u escape") end
          local cp = tonumber(hex, 16)
          pos = pos + 6
          if cp >= 0xD800 and cp <= 0xDBFF and s:sub(pos, pos + 1) == "\\u" then
            local hex2 = s:sub(pos + 2, pos + 5)
            local lo = tonumber(hex2, 16)
            if lo and lo >= 0xDC00 and lo <= 0xDFFF then
              cp = 0x10000 + (cp - 0xD800) * 0x400 + (lo - 0xDC00)
              pos = pos + 6
            end
          end
          out[#out + 1] = utf8_encode(cp)
        else
          fail("bad escape")
        end
      else
        out[#out + 1] = c
        pos = pos + 1
      end
    end
    fail("unterminated string")
  end
  parse_value = function()
    ws()
    local c = s:sub(pos, pos)
    if c == "{" then
      pos = pos + 1
      local obj = {}
      local order = {}
      setmetatable(obj, { _json_object = true, _order = order })
      ws()
      if s:sub(pos, pos) == "}" then pos = pos + 1 return obj end
      while true do
        ws()
        if s:sub(pos, pos) ~= '"' then fail("expected object key") end
        local key = parse_string()
        ws()
        if s:sub(pos, pos) ~= ":" then fail("expected ':'") end
        pos = pos + 1
        local val = parse_value()
        if obj[key] == nil then order[#order + 1] = key end
        obj[key] = val
        ws()
        local nxt = s:sub(pos, pos)
        if nxt == "}" then pos = pos + 1 return obj end
        if nxt ~= "," then fail("expected ',' or '}'") end
        pos = pos + 1
      end
    elseif c == "[" then
      pos = pos + 1
      local arr = {}
      setmetatable(arr, { _json_array = true })
      ws()
      if s:sub(pos, pos) == "]" then pos = pos + 1 return arr end
      while true do
        arr[#arr + 1] = parse_value()
        ws()
        local nxt = s:sub(pos, pos)
        if nxt == "]" then pos = pos + 1 return arr end
        if nxt ~= "," then fail("expected ',' or ']'") end
        pos = pos + 1
      end
    elseif c == '"' then
      return parse_string()
    elseif s:sub(pos, pos + 3) == "true" then
      pos = pos + 4
      return true
    elseif s:sub(pos, pos + 4) == "false" then
      pos = pos + 5
      return false
    elseif s:sub(pos, pos + 3) == "null" then
      pos = pos + 4
      return JSON_NULL
    else
      local num = s:sub(pos):match("^-?%d+%.?%d*[eE]?[%+%-]?%d*")
      if not num then fail("expected a value") end
      pos = pos + #num
      return tonumber(num)
    end
  end
  local value = parse_value()
  ws()
  if pos <= len then fail("trailing data") end
  return value
end
M._json_decode = json_decode

local function is_array(v)
  if type(v) ~= "table" then return false end
  local mt = getmetatable(v)
  if mt and mt._json_array then return true end
  if mt and mt._json_object then return false end
  if next(v) == nil then return false end
  local n = 0
  for k in pairs(v) do
    if type(k) ~= "number" then return false end
    n = math.max(n, k)
  end
  return n == #v
end
M._is_array = is_array

function M.busy(deps)
  local run = (deps and deps.run) or run_cmd
  local code, out = run({
    "/usr/bin/systemctl", "--user", "list-units", "--all", "--no-pager",
    "--output=json", "graphical-session*.target", "wayland-session*.target",
    "wayland-wm@*.service", "tam-pane-session.*",
  }, { timeout = 2, check = true, stdout = "capture" })
  local units = json_decode(out or "")
  if not is_array(units) then
    error("invalid user-manager unit list", 0)
  end
  for _, unit in ipairs(units) do
    local active = type(unit) == "table" and unit.active or nil
    if active == nil then error("'active'", 0) end
    if active ~= "inactive" and active ~= "failed" then
      return true
    end
  end
  local uid = tostring(C.getuid())
  for _, name in ipairs(M.COMPOSITORS) do
    local pcode = run({ "/usr/bin/pgrep", "-u", uid, "-x", name },
      { timeout = 2, stdout = "capture" })
    if pcode == 0 then return true end
    if pcode ~= 1 then
      error("cannot inspect previous compositor " .. name, 0)
    end
  end
  return false
end

function M.wait(probe, clock, sleep_fn, timeout)
  probe = probe or M.busy
  clock = clock or now
  sleep_fn = sleep_fn or sleep
  timeout = timeout or 30
  local deadline = clock() + timeout
  local announced = false
  while probe() do
    if not announced then
      io.stderr:write("Tamlinux: waiting for the previous graphical session to stop (30 s maximum)\n")
      io.stderr:flush()
      announced = true
    end
    if clock() >= deadline then
      error("previous graphical session is still stopping; use the recovery text console", 0)
    end
    sleep_fn(math.min(0.5, math.max(0, deadline - clock())))
  end
end

local function is_main()
  if not arg or not arg[0] then return false end
  local src = debug.getinfo(1, "S").source:sub(2)
  local function base(p) return p:match("([^/]+)$") or p end
  return base(arg[0]) == base(src)
end

if is_main() then
  local ok, err = pcall(M.wait)
  if not ok then
    io.stderr:write("Tamlinux: cannot start a new graphical session: " .. tostring(err) .. "\n")
    os.exit(1)
  end
end

return M
