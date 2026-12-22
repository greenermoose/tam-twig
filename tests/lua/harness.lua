--- Shared test harness for the tam-stem Lua suite (runs under tam-moon).
--- Test files do: local H = require("harness"); local T = H.suite("name")
---   T("test name", function() H.eq(a, b) ... end)
local T = require("tam_test")
local H = {}

H.ROOT = nil -- filled in by tests/run.lua (repo root: parent of tests/)

-- ---------------------------------------------------------------- shelling
function H.q(s)
  return "'" .. tostring(s):gsub("'", "'\\''") .. "'"
end

-- Native primitives: fork/exec through the vendored tam_test.process and
-- LuaJIT FFI file calls, so a file check costs a syscall, not a shell.
local P = require("tam_test.process")
local ffi = require("ffi")
local bit = require("bit")
ffi.cdef[[
int tam_h_statx(int dirfd, const char *path, int flags, unsigned int mask, void *buf) __asm__("statx");
int tam_h_mkstemp(char *template) __asm__("mkstemp");
int tam_h_close(int fd) __asm__("close");
int tam_h_symlink(const char *target, const char *link) __asm__("symlink");
long tam_h_readlink(const char *path, char *buf, unsigned long size) __asm__("readlink");
int tam_h_mkdir(const char *path, unsigned int mode) __asm__("mkdir");
int tam_h_chmod(const char *path, unsigned int mode) __asm__("chmod");
int tam_h_access(const char *path, int mode) __asm__("access");
char *tam_h_strerror(int errnum) __asm__("strerror");
]]
local FC = ffi.C
local AT_FDCWD, AT_SYMLINK_NOFOLLOW, STATX_TYPE_MODE = -100, 0x100, 3
local statx_buf = ffi.new("uint8_t[256]")

local function scratch_root()
  return os.getenv("TAMLINUX_TEST_SCRATCH") or os.getenv("TMPDIR") or "/tmp"
end

local function errstr()
  return ffi.string(FC.tam_h_strerror(ffi.errno()))
end

-- File type bits (S_IFMT) of path, or nil when it does not exist.
local function file_type(path, nofollow)
  if FC.tam_h_statx(AT_FDCWD, path, nofollow and AT_SYMLINK_NOFOLLOW or 0,
      STATX_TYPE_MODE, statx_buf) ~= 0 then
    return nil
  end
  -- stx_mode is the uint16 at offset 28 of struct statx.
  return bit.band(ffi.cast("uint16_t *", statx_buf + 28)[0], 0xF000)
end

local function tmpfile()
  local pattern = scratch_root() .. "/tamtest.XXXXXX"
  local buffer = ffi.new("char[?]", #pattern + 1, pattern)
  local fd = FC.tam_h_mkstemp(buffer)
  assert(fd >= 0, "cannot create temporary file: " .. pattern)
  FC.tam_h_close(fd)
  return ffi.string(buffer)
end

-- H.run(argv, opts) -> {code=, out=, err=}
-- opts: env (table; nil inherits ambient), cwd, input (string), timeout (secs)
-- A timeout or signal gives a nonzero code; no timeout means no limit.
function H.run(argv, opts)
  opts = opts or {}
  local r = P.run(argv, {
    env = opts.env, clear_env = opts.env ~= nil, cwd = opts.cwd,
    stdin = opts.input, timeout = opts.timeout or 1e9,
  })
  local code = r.code
  if code == nil then code = 127 elseif code < 0 then code = 128 - code end
  return { code = code, out = r.stdout, err = r.stderr }
end

-- Background process for long-lived subjects (compositors, launchers, apps).
-- H.spawn(argv, opts) -> handle {pid, out_path, err_path, :alive(), :wait(dl),
--   :terminate(), :kill(), :output(), :cleanup()}
function H.spawn(argv, opts)
  opts = opts or {}
  local outf, errf = tmpfile(), tmpfile()
  local inner = {}
  if opts.cwd then inner[#inner + 1] = "cd " .. H.q(opts.cwd) .. " || exit 99" end
  if opts.env then
    local keys = {}
    for k in pairs(opts.env) do keys[#keys + 1] = k end
    if #keys > 0 then
      table.sort(keys)
      local ex = {}
      for _, k in ipairs(keys) do ex[#ex + 1] = k .. "=" .. H.q(opts.env[k]) end
      inner[#inner + 1] = "export " .. table.concat(ex, " ")
    end
  end
  local qa = {}
  for _, a in ipairs(argv) do qa[#qa + 1] = H.q(a) end
  inner[#inner + 1] = table.concat(qa, " ") .. " >" .. H.q(outf) .. " 2>" .. H.q(errf) .. " & echo $!"
  local scriptf = tmpfile()
  local sf = io.open(scriptf, "w")
  sf:write(table.concat(inner, "\n") .. "\n")
  sf:close()
  local p = io.popen("sh " .. H.q(scriptf) .. " </dev/null 2>/dev/null")
  local pid = tonumber(p:read("*l"))
  p:close()
  os.remove(scriptf)
  local h = { pid = pid, out_path = outf, err_path = errf }
  function h:alive()
    if not self.pid then return false end
    local st = os.execute("kill -0 " .. self.pid .. " 2>/dev/null")
    return st == true or st == 0
  end
  function h:terminate() if self.pid then os.execute("kill " .. self.pid .. " 2>/dev/null") end end
  function h:kill() if self.pid then os.execute("kill -KILL " .. self.pid .. " 2>/dev/null") end end
  function h:wait(deadline)
    deadline = deadline or (H.now() + 5)
    while self:alive() and H.now() < deadline do H.sleep(0.05) end
    return not self:alive()
  end
  function h:output()
    local function slurp(p2)
      local f = io.open(p2, "rb")
      local d = f and f:read("*a") or ""
      if f then f:close() end
      return d
    end
    return slurp(self.out_path), slurp(self.err_path)
  end
  function h:cleanup()
    if self:alive() then self:kill() end
    os.remove(self.out_path); os.remove(self.err_path)
  end
  return h
end

function H.sleep(s) P.sleep(tonumber(s)) end

function H.now() return P.now() end

-- Wait until cond() is truthy; returns true or raises with msg.
function H.wait_for(cond, deadline, msg)
  deadline = deadline or (H.now() + 10)
  while H.now() < deadline do
    local ok, val = pcall(cond)
    if ok and val then return true end
    H.sleep(0.05)
  end
  error(msg or "timed out waiting for condition", 2)
end

local ambient_cache
function H.ambient_env()
  if not ambient_cache then
    local p = io.popen("env -0")
    local data = p:read("*a")
    p:close()
    ambient_cache = {}
    for entry in data:gmatch("[^%z]+") do
      local k, v = entry:match("^([^=]*)=(.*)$")
      if k then ambient_cache[k] = v end
    end
  end
  local env = {}
  for k, v in pairs(ambient_cache) do env[k] = v end
  return env
end

-- opts.env ambient + overrides, like dict(os.environ, **overrides)
function H.full_env(overrides)
  local env = H.ambient_env()
  if overrides then for k, v in pairs(overrides) do env[k] = v end end
  return env
end

function H.which(name)
  local p = io.popen("command -v " .. H.q(name) .. " 2>/dev/null")
  local out = p:read("*l")
  p:close()
  if out and out ~= "" then return out end
  return nil
end

-- ---------------------------------------------------------------- files
function H.tmpdir(prefix)
  local dir = P.tmpdir(prefix or "tamtest")
  H._tmpdirs = H._tmpdirs or {}
  H._tmpdirs[#H._tmpdirs + 1] = dir
  return dir
end

function H.cleanup_tmpdirs()
  for _, d in ipairs(H._tmpdirs or {}) do
    os.execute("rm -rf " .. H.q(d))
  end
  H._tmpdirs = {}
end

function H.write(path, text)
  local f = assert(io.open(path, "wb"))
  f:write(text)
  f:close()
end

function H.read(path)
  local f = assert(io.open(path, "rb"))
  local d = f:read("*a")
  f:close()
  return d
end

function H.exists(path)
  return file_type(path) ~= nil
end

function H.isfile(path)
  return file_type(path) == 0x8000
end

function H.isdir(path)
  return file_type(path) == 0x4000
end

function H.islink(path)
  return file_type(path, true) == 0xA000
end

function H.executable(path)
  return file_type(path) == 0x8000 and FC.tam_h_access(path, 1) == 0
end

function H.readlink(path)
  local buffer = ffi.new("char[4096]")
  local n = tonumber(FC.tam_h_readlink(path, buffer, 4096))
  if n < 0 then return nil end
  return ffi.string(buffer, n)
end

function H.symlink(target, link)
  assert(FC.tam_h_symlink(target, link) == 0, "ln -s failed: " .. link .. ": " .. errstr())
end

function H.mkdirp(path)
  local sofar = path:sub(1, 1) == "/" and "" or "."
  for part in path:gmatch("[^/]+") do
    sofar = sofar .. "/" .. part
    if FC.tam_h_mkdir(sofar, tonumber("777", 8)) ~= 0 and not H.isdir(sofar) then
      error("mkdir -p failed: " .. path .. ": " .. errstr())
    end
  end
end

function H.chmod(mode, path)
  local bits = tostring(mode):match("^[0-7]+$") and tonumber(mode, 8)
  if bits then
    assert(FC.tam_h_chmod(path, bits) == 0, "chmod failed: " .. path .. ": " .. errstr())
    return
  end
  local r = H.run({ "chmod", mode, "--", path })
  assert(r.code == 0, "chmod failed: " .. r.err)
end

function H.unlink(path)
  os.remove(path)
end

function H.rmtree(path)
  local r = H.run({ "rm", "-rf", "--", path })
  assert(r.code == 0, "rm -rf failed: " .. r.err)
end

function H.listdir(dir)
  local p = io.popen("ls -A " .. H.q(dir) .. " 2>/dev/null")
  local names = {}
  for line in p:lines() do names[#names + 1] = line end
  p:close()
  table.sort(names)
  return names
end

-- H.find(root, name_pattern, maxdepth) -> sorted relative paths via find -name
function H.find(root, pattern, maxdepth)
  local args = { "find", root }
  if maxdepth then args[#args + 1] = "-maxdepth"; args[#args + 1] = tostring(maxdepth) end
  args[#args + 1] = "-name"; args[#args + 1] = pattern
  args[#args + 1] = "-print"
  local r = H.run(args)
  local out = {}
  for line in (r.out .. "\n"):gmatch("(.-)\n") do
    if line ~= root and line ~= "" then out[#out + 1] = line end
  end
  table.sort(out)
  return out
end

function H.stat_mode(path) -- "755" like stat -c %a
  local r = H.run({ "stat", "-c", "%a", "--", path })
  assert(r.code == 0, "stat failed: " .. r.err)
  return (r.out:gsub("%s+$", ""))
end

function H.sha256(path)
  local r = H.run({ "sha256sum", "--", path })
  assert(r.code == 0, "sha256sum failed: " .. r.err)
  return r.out:match("^(%x+)")
end

function H.splitlines(s)
  if s == "" then return {} end
  local t = {}
  for line in (s .. "\n"):gmatch("(.-)\n") do t[#t + 1] = line end
  if t[#t] == "" then t[#t] = nil end -- text ended with newline: no phantom row
  return t
end

-- ---------------------------------------------------------------- assertions
local function is_array(t)
  if type(t) ~= "table" then return false end
  local n = 0
  for k in pairs(t) do
    if type(k) ~= "number" or k < 1 or k ~= math.floor(k) then return false end
    n = math.max(n, k)
  end
  return n == #t
end

local function fmt(v, depth)
  depth = depth or 0
  if type(v) == "string" then return string.format("%q", v) end
  if type(v) ~= "table" or depth > 4 then return tostring(v) end
  local parts = {}
  if is_array(v) then
    for i = 1, #v do parts[#parts + 1] = fmt(v[i], depth + 1) end
    return "{" .. table.concat(parts, ", ") .. "}"
  end
  local keys = {}
  for k in pairs(v) do keys[#keys + 1] = k end
  table.sort(keys, function(a, b) return tostring(a) < tostring(b) end)
  for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. "=" .. fmt(v[k], depth + 1) end
  return "{" .. table.concat(parts, ", ") .. "}"
end

function H.fmt(v) return fmt(v) end

local function deep_eq(a, b)
  if type(a) ~= type(b) then return false end
  if type(a) ~= "table" then return a == b end
  if is_array(a) ~= is_array(b) then return false end
  if is_array(a) then
    if #a ~= #b then return false end
    for i = 1, #a do if not deep_eq(a[i], b[i]) then return false end end
    return true
  end
  for k, v in pairs(a) do if not deep_eq(v, b[k]) then return false end end
  for k, v in pairs(b) do if not deep_eq(v, a[k]) then return false end end
  return true
end

function H.ok(cond, msg)
  if not cond then error("not true: " .. (msg or ""), 2) end
end

function H.eq(a, b, msg)
  if not deep_eq(a, b) then
    error((msg and (msg .. ": ") or "") .. "expected " .. fmt(b) .. ", got " .. fmt(a), 2)
  end
end

function H.ne(a, b, msg)
  if deep_eq(a, b) then error((msg and (msg .. ": ") or "") .. "unexpectedly equal: " .. fmt(a), 2) end
end

function H.is_nil(v, msg)
  if v ~= nil then error((msg or "expected nil, got ") .. fmt(v), 2) end
end

function H.not_nil(v, msg)
  if v == nil then error(msg or "expected non-nil value", 2) end
end

function H.contains(haystack, needle, msg)
  if not tostring(haystack):find(needle, 1, true) then
    error((msg and (msg .. ": ") or "") .. "missing " .. string.format("%q", needle), 2)
  end
end

function H.not_contains(haystack, needle, msg)
  if tostring(haystack):find(needle, 1, true) then
    error((msg and (msg .. ": ") or "") .. "forbidden " .. string.format("%q", needle) .. " present", 2)
  end
end

function H.match(str, pat, msg) -- Lua pattern
  if not tostring(str):find(pat) then
    error((msg and (msg .. ": ") or "") .. "no match for " .. string.format("%q", pat), 2)
  end
end

function H.almost_eq(a, b, places, msg)
  places = places or 7
  local q = 10 ^ places
  if math.floor(math.abs(a - b) * q + 0.5) ~= 0 then
    error((msg and (msg .. ": ") or "") .. tostring(a) .. " ~= " .. tostring(b), 2)
  end
end

function H.greater(a, b, msg)
  if not (a > b) then error((msg or "expected greater") .. ": " .. tostring(a) .. " <= " .. tostring(b), 2) end
end

function H.greater_eq(a, b, msg)
  if not (a >= b) then error((msg or "expected >=") .. ": " .. tostring(a) .. " < " .. tostring(b), 2) end
end

function H.less(a, b, msg)
  if not (a < b) then error((msg or "expected less") .. ": " .. tostring(a) .. " >= " .. tostring(b), 2) end
end

-- H.raises_like(fn, lua_pattern, msg): fn must error with message matching pat.
function H.raises_like(fn, pat, msg)
  local ok, err = pcall(fn)
  if ok then error((msg or "expected an error") .. " (pattern " .. string.format("%q", pat) .. ")", 2) end
  local text = type(err) == "table" and (err.message or H.fmt(err)) or tostring(err)
  if not text:find(pat) then
    error((msg and (msg .. ": ") or "") .. "error " .. string.format("%q", text)
      .. " does not match " .. string.format("%q", pat), 2)
  end
  return text
end

function H.skip(reason)
  T.skip(tostring(reason))
end

function H.skip_unless(cond, reason)
  if not cond then H.skip(reason) end
end

-- ---------------------------------------------------------------- suites
H._suites = {}

function H.suite(name)
  local S = T.suite(name)
  setmetatable(S, { __call = function(s, name, fn) s.test(name, fn) end })
  H._suites[#H._suites + 1] = S
  return S
end

function H.take_suites()
  local s = H._suites
  H._suites = {}
  return s
end

-- ---------------------------------------------------------------- JSON (subset)
local function json_escape(s)
  return s:gsub('[%z\1-\31\\"]', function(c)
    if c == '"' then return '\\"'
    elseif c == '\\' then return '\\\\'
    elseif c == '\n' then return '\\n'
    elseif c == '\t' then return '\\t'
    elseif c == '\r' then return '\\r'
    else return string.format('\\u%04x', c:byte()) end
  end)
end

-- Explicit JSON null (Lua nil cannot appear in arrays/objects).
H.NULL = setmetatable({}, { __tostring = function() return "null" end })

function H.json_encode(v)
  if v == H.NULL then return "null" end
  local t = type(v)
  if t == "string" then return '"' .. json_escape(v) .. '"' end
  if t == "number" then
    if v ~= v or v == math.huge or v == -math.huge then error("non-finite JSON number") end
    return tostring(v)
  end
  if t == "boolean" then return v and "true" or "false" end
  if t == "table" then
    if is_array(v) then
      local p = {}
      for i = 1, #v do p[#p + 1] = H.json_encode(v[i]) end
      return "[" .. table.concat(p, ",") .. "]"
    end
    local keys = {}
    for k in pairs(v) do
      if type(k) ~= "string" then error("JSON object keys must be strings") end
      keys[#keys + 1] = k
    end
    table.sort(keys)
    local p = {}
    for _, k in ipairs(keys) do p[#p + 1] = '"' .. json_escape(k) .. '":' .. H.json_encode(v[k]) end
    return "{" .. table.concat(p, ",") .. "}"
  end
  error("cannot JSON-encode " .. t)
end

function H.json_decode(s)
  local pos = 1
  local function err(msg) error("JSON error at " .. pos .. ": " .. msg, 0) end
  local function ws()
    while pos <= #s and s:sub(pos, pos):find("%s") do pos = pos + 1 end
  end
  local parse_value
  local function parse_string()
    pos = pos + 1 -- opening quote
    local out = {}
    while pos <= #s do
      local c = s:sub(pos, pos)
      if c == '"' then pos = pos + 1; return table.concat(out) end
      if c == '\\' then
        local e = s:sub(pos + 1, pos + 1)
        if e == 'n' then out[#out + 1] = '\n'
        elseif e == 't' then out[#out + 1] = '\t'
        elseif e == 'r' then out[#out + 1] = '\r'
        elseif e == 'b' then out[#out + 1] = '\b'
        elseif e == 'f' then out[#out + 1] = '\f'
        elseif e == '"' then out[#out + 1] = '"'
        elseif e == '\\' then out[#out + 1] = '\\'
        elseif e == '/' then out[#out + 1] = '/'
        elseif e == 'u' then
          local hex = s:sub(pos + 2, pos + 5)
          local cp = tonumber(hex, 16)
          if not cp then err("bad \\u escape") end
          if cp < 0x80 then out[#out + 1] = string.char(cp)
          elseif cp < 0x800 then
            out[#out + 1] = string.char(0xC0 + math.floor(cp / 64), 0x80 + (cp % 64))
          else
            out[#out + 1] = string.char(0xE0 + math.floor(cp / 4096),
              0x80 + (math.floor(cp / 64) % 64), 0x80 + (cp % 64))
          end
          pos = pos + 4
        else err("bad escape") end
        pos = pos + 2
      else
        out[#out + 1] = c
        pos = pos + 1
      end
    end
    err("unterminated string")
  end
  local function parse_array()
    pos = pos + 1
    local a = {}
    ws()
    if s:sub(pos, pos) == ']' then pos = pos + 1; return a end
    while true do
      a[#a + 1] = parse_value()
      ws()
      local c = s:sub(pos, pos)
      if c == ',' then pos = pos + 1
      elseif c == ']' then pos = pos + 1; return a
      else err("expected , or ]") end
    end
  end
  local function parse_object()
    pos = pos + 1
    local o = {}
    ws()
    if s:sub(pos, pos) == '}' then pos = pos + 1; return o end
    while true do
      ws()
      if s:sub(pos, pos) ~= '"' then err("expected string key") end
      local k = parse_string()
      ws()
      if s:sub(pos, pos) ~= ':' then err("expected :") end
      pos = pos + 1
      o[k] = parse_value()
      ws()
      local c = s:sub(pos, pos)
      if c == ',' then pos = pos + 1
      elseif c == '}' then pos = pos + 1; return o
      else err("expected , or }") end
    end
  end
  parse_value = function()
    ws()
    local c = s:sub(pos, pos)
    if c == '"' then return parse_string() end
    if c == '{' then return parse_object() end
    if c == '[' then return parse_array() end
    local lit = s:match("^-?%d+%.?%d*[eE]?[+-]?%d*", pos)
    if lit and lit ~= "" and lit ~= "-" then pos = pos + #lit; return tonumber(lit) end
    for _, w in ipairs({ "true", "false", "null" }) do
      if s:sub(pos, pos + #w - 1) == w then pos = pos + #w
        if w == "null" then return nil end
        return w == "true" end
    end
    err("unexpected value")
  end
  local v = parse_value()
  ws()
  if pos <= #s then err("trailing data") end
  return v
end

-- ---------------------------------------------------------------- base64
local B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
local B64D = {}
for i = 1, #B64 do B64D[B64:sub(i, i)] = i - 1 end

function H.b64decode(s)
  s = s:gsub("%s+", "")
  local out = {}
  local bits, acc = 0, 0
  for i = 1, #s do
    local c = s:sub(i, i)
    if c == '=' then break end
    local v = B64D[c]
    if v == nil then error("bad base64 char " .. string.format("%q", c)) end
    acc = acc * 64 + v
    bits = bits + 6
    while bits >= 8 do
      bits = bits - 8
      out[#out + 1] = string.char(math.floor(acc / (2 ^ bits)) % 256)
      acc = acc % (2 ^ bits)
    end
  end
  return table.concat(out)
end

function H.b64encode(s)
  local out = {}
  local i = 1
  while i <= #s do
    local a, b, c = s:byte(i, i + 2)
    b = b or 0; c = c or 0
    local n = a * 65536 + b * 256 + c
    local pad = (3 - (math.min(3, #s - i + 1))) % 3
    for k = 3, 0, -1 do
      if k < pad then out[#out + 1] = '='
      else out[#out + 1] = B64:sub(math.floor(n / (64 ^ k)) % 64 + 1, math.floor(n / (64 ^ k)) % 64 + 1) end
    end
    i = i + 3
  end
  return table.concat(out)
end

-- ---------------------------------------------------------------- TOML subset ([table], dotted [a.b], strings/numbers/bools)
function H.toml_decode(text)
  local root = {}
  local cur = root
  local function section(path)
    cur = root
    for part in path:gmatch("[^%.]+") do
      local p = part:match("^%s*(.-)%s*$")
      cur[p] = cur[p] or {}
      if type(cur[p]) ~= "table" then error("TOML: key/table clash at " .. path) end
      cur = cur[p]
    end
  end
  for line in (text .. "\n"):gmatch("(.-)\n") do
    local code = {}
    local instr, esc = nil, false
    for i = 1, #line do
      local c = line:sub(i, i)
      if instr then
        code[#code + 1] = c
        if esc then esc = false
        elseif c == '\\' then esc = true
        elseif c == instr then instr = nil end
      elseif c == '"' or c == "'" then instr = c; code[#code + 1] = c
      elseif c == '#' then break
      else code[#code + 1] = c end
    end
    code = table.concat(code):match("^%s*(.-)%s*$")
    if code ~= "" then
      local sec = code:match("^%[(.-)%]$")
      if sec then section(sec)
      else
        local k, v = code:match("^([A-Za-z0-9_%-]+)%s*=%s*(.+)$")
        if not k then error("TOML: bad line " .. string.format("%q", code)) end
        cur[k] = H.toml_value(v)
      end
    end
  end
  return root
end

local function toml_unescape(s)
  return (s:gsub("\\(.)", function(c)
    if c == "n" then return "\n"
    elseif c == "t" then return "\t"
    elseif c == "r" then return "\r"
    elseif c == "b" then return "\b"
    elseif c == "f" then return "\f"
    elseif c == "\\" then return "\\"
    elseif c == '"' then return '"'
    elseif c == "'" then return "'"
    else return "\\" .. c end
  end))
end

-- Parse one TOML value: quoted/literal string, bool, number, inline table, array.
function H.toml_value(v)
  v = v:match("^%s*(.-)%s*$")
  if #v >= 2 and v:match('^".*"$') then
    return toml_unescape(v:sub(2, -2))
  end
  if #v >= 2 and v:match("^'.*'$") then
    return v:sub(2, -2)
  end
  if v == "true" then return true end
  if v == "false" then return false end
  if tonumber(v) then return tonumber(v) end
  local inner = v:match("^%{(.-)%}$")
  if inner then
    local t = {}
    for item in (inner .. ","):gmatch("(.-),") do
      local k, vv = item:match("^%s*([A-Za-z0-9_%-]+)%s*=%s*(.+)$")
      if not k then error("TOML: bad inline entry " .. string.format("%q", item)) end
      t[k] = H.toml_value(vv)
    end
    return t
  end
  inner = v:match("^%[(.-)%]$")
  if inner then
    local t = {}
    for item in (inner .. ","):gmatch("(.-),") do
      local trimmed = item:match("^%s*(.-)%s*$")
      if trimmed ~= "" then t[#t + 1] = H.toml_value(trimmed) end
    end
    return t
  end
  error("TOML: bad value " .. string.format("%q", v))
end

-- ---------------------------------------------------------------- INI subset (case-sensitive keys, '=' separator)
function H.ini_decode(text)
  local root = {}
  local cur = nil
  for line in (text .. "\n"):gmatch("(.-)\n") do
    local t = line:match("^%s*(.-)%s*$")
    if t ~= "" and not t:match("^[;#]") then
      local sec = t:match("^%[(.-)%]$")
      if sec then
        cur = {}
        root[sec] = cur
      else
        local k, v = t:match("^([^=]+)=(.*)$")
        if not k then error("INI: bad line " .. string.format("%q", t)) end
        k = k:match("^%s*(.-)%s*$")
        v = v:match("^%s*(.-)%s*$")
        if not cur then error("INI: key outside section") end
        cur[k] = v
      end
    end
  end
  return root
end

-- ---------------------------------------------------------------- colour helpers (ported test math)
function H.xterm_rgb(index)
  if index >= 16 and index <= 231 then
    local value = index - 16
    local levels = { 0, 95, 135, 175, 215, 255 }
    local function at(i) return levels[i + 1] end
    return { at(math.floor(value / 36)), at(math.floor(value / 6) % 6), at(value % 6) }
  elseif index >= 232 and index <= 255 then
    local g = 8 + 10 * (index - 232)
    return { g, g, g }
  end
  error("cannot assume RGB for terminal palette index " .. tostring(index))
end

function H.luminance(rgb)
  local sum = 0
  local w = { 0.2126, 0.7152, 0.0722 }
  for i = 1, 3 do
    local v = rgb[i] / 255
    if v <= 0.04045 then v = v / 12.92
    else v = ((v + 0.055) / 1.055) ^ 2.4 end
    sum = sum + v * w[i]
  end
  return sum
end

function H.hex_rgb(hex)
  local r, g, b = hex:match("^#(%x%x)(%x%x)(%x%x)$")
  if not r then error("bad hex colour " .. string.format("%q", tostring(hex))) end
  return { tonumber(r, 16), tonumber(g, 16), tonumber(b, 16) }
end

function H.contrast_ok(fg_hex, bg_hex, floor)
  floor = floor or 4.5
  local lo, hi = H.luminance(H.hex_rgb(fg_hex)), H.luminance(H.hex_rgb(bg_hex))
  if lo > hi then lo, hi = hi, lo end
  local ratio = (hi + 0.05) / (lo + 0.05)
  if ratio < floor then
    error(string.format("contrast %.2f < %.1f for %s on %s", ratio, floor, fg_hex, bg_hex), 2)
  end
  return ratio
end

return H
