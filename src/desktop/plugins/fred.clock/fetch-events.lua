#!/usr/bin/lua5.5
-- fetch-events.lua — Background event fetcher for fred.clock.
-- Fetches iCalendar feeds, expands recurrence, normalizes timezones,
-- and writes an atomic JSON cache (mode 0600).

local _h = os.getenv("HOME") or ""; package.cpath = (_h ~= "" and (_h .. "/.local/lib/lua/5.5/?.so;") or "") .. "/usr/lib/lua/5.5/?.so;" .. package.cpath
local ffi = require("ffi")
-- cdef is guarded: tests load this module twice in one Lua state.
pcall(ffi.cdef, [[
  int getuid(void);
  int mkdir(const char *path, int mode);
  int open(const char *path, int flags, ...);
  int openat(int dirfd, const char *path, int flags, ...);
  ssize_t write(int fd, const void *buf, size_t count);
  int fsync(int fd);
  int close(int fd);
  int alarm(unsigned int seconds);
  struct rlimit { unsigned long long rlim_cur; unsigned long long rlim_max; };
  int setrlimit(int resource, const struct rlimit *rlim);
  void *signal(int signum, void *handler);
]])

local M = {}

M.USER_AGENT = "fred.clock/2.0.0"
local function home_dir()
  return os.getenv("HOME") or "/root"
end
local function default_config_path()
  return (os.getenv("XDG_CONFIG_HOME") or (home_dir() .. "/.config"))
    .. "/tamlinux/clock/calendars.json"
end
local function default_cache_path()
  return (os.getenv("XDG_CACHE_HOME") or (home_dir() .. "/.cache"))
    .. "/tamlinux/clock/events.json"
end
M.DEFAULT_CONFIG_PATH = default_config_path()
M.DEFAULT_CACHE_PATH = default_cache_path()

M.MAX_CONFIG_BYTES = 64 * 1024
M.MAX_FEEDS = 32
M.MAX_FEED_BYTES = 8 * 1024 * 1024
M.FEED_DEADLINE_S = 20
M.MAX_LINE_BYTES = 64 * 1024
M.MAX_LINES = 200000
M.MAX_VEVENTS_PER_FEED = 20000
M.MAX_EXDATES = 2000
M.MAX_INSTANCES_PER_EVENT = 1000
M.INTERVAL_MIN = 1
M.INTERVAL_MAX = 366
M.COUNT_MIN = 1
M.COUNT_MAX = 10000
M.MAX_SUMMARY = 512
M.MAX_LOCATION = 2048
M.MAX_DESCRIPTION = 4096
M.MAX_EVENTS_TOTAL = 5000
M.MAX_OUTPUT_BYTES = 4 * 1024 * 1024
M.DEADLINE_S = 45
M.RLIMIT_CPU_SOFT = 30
M.RLIMIT_CPU_HARD = 35
M.RLIMIT_AS_BYTES = 512 * 1024 * 1024
M.RLIMIT_FSIZE_BYTES = 16 * 1024 * 1024
M.RLIMIT_NOFILE_COUNT = 64

local JSON_NULL = setmetatable({}, { __tostring = function() return "None" end })
M.JSON_NULL = JSON_NULL
local array_mt = { __json_array = true }
local object_mt = { __json_object = true }
local function is_array(v)
  return type(v) == "table" and getmetatable(v) == array_mt
end
local function is_object(v)
  return type(v) == "table" and getmetatable(v) == object_mt
end
M.json_is_array, M.json_is_object = is_array, is_object
M.make_array = function() return setmetatable({}, array_mt) end
M.make_object = function() return setmetatable({}, object_mt) end

local function shell_q(s)
  return "'" .. tostring(s):gsub("'", "'\\''") .. "'"
end
M._shell_q = shell_q

local function read_file(path)
  local f = io.open(path, "rb")
  if not f then return nil end
  local d = f:read("*a")
  f:close()
  return d
end
M._read_file = read_file

local function file_exists(path)
  local f = io.open(path, "rb")
  if f then f:close(); return true end
  -- directories also "exist" for our purposes
  local st = os.execute("test -e " .. shell_q(path) .. " 2>/dev/null")
  return st == true or st == 0
end

local function abspath(p)
  if p:sub(1, 1) == "/" then return p end
  local cwd = os.getenv("PWD")
  if not cwd then
    local pipe = io.popen("pwd")
    cwd = pipe:read("*l"); pipe:close()
  end
  return cwd .. "/" .. p
end
M._abspath = abspath

local function expanduser(p)
  if p:sub(1, 2) == "~/" then return home_dir() .. p:sub(2) end
  if p == "~" then return home_dir() end
  return p
end
M._expanduser = expanduser

local function dirname(p)
  local d = p:match("^(.*)/[^/]*$")
  if d == "" then return "/" end
  return d or "."
end
local function basename(p)
  return p:match("[^/]+$") or p
end

-- stat via coreutils: "mode_uid_type" e.g. 700_1000_regular
local function stat_info(path)
  local pipe = io.popen("stat -c '%a %u %F' -- " .. shell_q(path) .. " 2>/dev/null")
  if not pipe then return nil end
  local out = pipe:read("*l")
  pipe:close()
  if not out then return nil end
  local mode, uid, typ = out:match("^(%d+) (%d+) (.*)$")
  if not mode then return nil end
  return { mode = tonumber(mode), uid = tonumber(uid), type = typ }
end
M._stat_info = stat_info

local function mkdir_p(path, mode)
  -- component-wise mkdir like os.makedirs(exist_ok=True)
  local parts = {}
  for part in path:gmatch("[^/]+") do parts[#parts + 1] = part end
  local prefix = path:sub(1, 1) == "/" and "/" or ""
  local cur = prefix
  for _, part in ipairs(parts) do
    cur = (cur == "/" or cur == "") and (cur .. part) or (cur .. "/" .. part)
    if ffi.C.mkdir(cur, mode) ~= 0 then
      local st = stat_info(cur)
      if not st then return false, "mkdir failed: " .. cur end
    end
  end
  return true
end

-- ---------------------------------------------------------------- time core
-- Civil date <-> days since 1970-01-01 (Howard Hinnant's algorithms).
local function days_from_civil(y, m, d)
  local yy = (m <= 2) and (y - 1) or y
  local era = math.floor(yy / 400)
  local yoe = yy - era * 400
  local mp = (m + 9) % 12
  local doy = math.floor((153 * mp + 2) / 5) + d - 1
  local doe = yoe * 365 + math.floor(yoe / 4) - math.floor(yoe / 100) + doy
  return era * 146097 + doe - 719468
end

local function civil_from_days(z)
  local zz = z + 719468
  local era = math.floor(zz / 146097)
  local doe = zz - era * 146097
  local yoe = math.floor((doe - math.floor(doe / 1460) + math.floor(doe / 36524)
    - math.floor(doe / 146096)) / 365)
  local y = yoe + era * 400
  local doy = doe - (365 * yoe + math.floor(yoe / 4) - math.floor(yoe / 100))
  local mp = math.floor((5 * doy + 2) / 153)
  local d = doy - math.floor((153 * mp + 2) / 5) + 1
  local m = mp + (mp < 10 and 3 or -9)
  if m <= 2 then y = y + 1 end
  return y, m, d
end

local function timegm(y, mo, d, h, mi, s)
  return days_from_civil(y, mo, d) * 86400 + (h or 0) * 3600 + (mi or 0) * 60 + (s or 0)
end

local function fields_from_epoch(epoch)
  local days = math.floor(epoch / 86400)
  local secs = epoch - days * 86400
  local y, mo, d = civil_from_days(days)
  return {
    year = y, month = mo, day = d,
    hour = math.floor(secs / 3600),
    min = math.floor((secs % 3600) / 60),
    sec = secs % 60,
  }
end

local function valid_date(y, mo, d)
  if mo < 1 or mo > 12 or d < 1 or d > 31 then return false end
  local y2, m2, d2 = civil_from_days(days_from_civil(y, mo, d))
  return y2 == y and m2 == mo and d2 == d
end

local function weekday_mon0(y, mo, d) -- Monday=0 .. Sunday=6
  return (days_from_civil(y, mo, d) + 3) % 7
end

-- ---------------------------------------------------------------- zones
-- A zone is {name=..., offset_at=function(epoch)->seconds east of UTC}
local function fixed_zone(name, offset)
  return { name = name, offset_at = function() return offset end }
end
local utc_zone = fixed_zone("UTC", 0)
M.utc_zone = utc_zone

local function system_zone()
  return {
    name = "system",
    offset_at = function(epoch)
      local t = os.date("*t", epoch)
      if not t then return 0 end
      return timegm(t.year, t.month, t.day, t.hour, t.min, t.sec) - epoch
    end,
  }
end

-- TZif parser (v1/v2/v3/v4). Returns zone or nil.
local function be32(s, p)
  local a, b, c, d = s:byte(p, p + 3)
  return ((a * 256 + b) * 256 + c) * 256 + d
end
local function be32s(s, p)
  local v = be32(s, p)
  if v >= 2147483648 then v = v - 4294967296 end
  return v
end
local function be64s(s, p)
  local hi = be32s(s, p)
  local lo = be32(s, p + 4)
  return hi * 4294967296 + lo
end

local function parse_tzif(data)
  if not data or data:sub(1, 4) ~= "TZif" then return nil end
  local version = data:sub(5, 5)
  local function header_block(off)
    return {
      isutcnt = be32(data, off + 20), isstdcnt = be32(data, off + 24),
      leapcnt = be32(data, off + 28), timecnt = be32(data, off + 32),
      typecnt = be32(data, off + 36), charcnt = be32(data, off + 40),
    }
  end
  local function block_size(h, tsz)
    return h.timecnt * tsz + h.timecnt + h.typecnt * 6 + h.charcnt
      + h.leapcnt * (tsz + 4) + h.isstdcnt + h.isutcnt
  end
  local h = header_block(1)
  local transitions, types
  if version == "1" or version == "\0" then
    local p = 45
    transitions = {}
    for i = 1, h.timecnt do transitions[i] = be32s(data, p); p = p + 4 end
    local tidx = {}
    for i = 1, h.timecnt do tidx[i] = data:byte(p); p = p + 1 end
    types = {}
    for i = 1, h.typecnt do types[i] = be32s(data, p); p = p + 6 end
    h._indices = tidx
  else
    local v1size = block_size(h, 4)
    local off = 45 + v1size
    if data:sub(off, off + 3) ~= "TZif" then return nil end
    h = header_block(off)
    local p = off + 44
    transitions = {}
    for i = 1, h.timecnt do transitions[i] = be64s(data, p); p = p + 8 end
    local tidx = {}
    for i = 1, h.timecnt do tidx[i] = data:byte(p); p = p + 1 end
    types = {}
    for i = 1, h.typecnt do types[i] = be32s(data, p); p = p + 6 end
    h._indices = tidx
  end
  if #types == 0 then return nil end
  return {
    transitions = transitions, indices = h._indices or {}, types = types,
  }
end

local zone_cache = {}
local function zone_by_name(name)
  if not name or name == "" then return nil end
  if zone_cache[name] then return zone_cache[name] end
  local clean = name:gsub("^:", "")
  if clean:find("%.%.") or clean:sub(1, 1) == "/" then return nil end
  local data = read_file("/usr/share/zoneinfo/" .. clean)
  local parsed = data and parse_tzif(data)
  if not parsed then
    zone_cache[name] = false
    return nil
  end
  local zone = {
    name = clean,
    offset_at = function(epoch)
      local trans, idx, types = parsed.transitions, parsed.indices, parsed.types
      if #trans == 0 then return types[1] end
      if epoch < trans[1] then
        -- use the first standard-time type, else first type (TZif guidance)
        return types[1]
      end
      local lo, hi = 1, #trans
      while lo < hi do
        local mid = math.floor((lo + hi + 1) / 2)
        if trans[mid] <= epoch then lo = mid else hi = mid - 1 end
      end
      return types[(idx[lo] or 0) + 1] or types[1]
    end,
  }
  zone_cache[name] = zone
  return zone
end
M.zone_by_name = zone_by_name

local function get_local_timezone()
  local tz_env = os.getenv("TZ")
  if tz_env and tz_env ~= "" then
    local z = zone_by_name(tz_env)
    if z then return z end
  end
  local pipe = io.popen("readlink -f /etc/localtime 2>/dev/null")
  if pipe then
    local real = pipe:read("*l"); pipe:close()
    if real then
      local name = real:match("zoneinfo/(.*)$")
      if name then
        local z = zone_by_name(name)
        if z then return z end
      end
    end
  end
  local tzfile = read_file("/etc/timezone")
  if tzfile then
    local z = zone_by_name(tzfile:gsub("^%s+", ""):gsub("%s+$", ""))
    if z then return z end
  end
  return system_zone()
end
M.get_local_timezone = get_local_timezone

-- A datetime: {epoch, zone, wall={year,month,day,hour,min,sec}}
local function wall_fields(epoch, zone)
  return fields_from_epoch(epoch + zone.offset_at(epoch))
end

local function make_dt(epoch, zone)
  return { epoch = epoch, zone = zone, wall = wall_fields(epoch, zone) }
end

local function dt_from_wall(zone, y, mo, d, h, mi, s)
  -- wall-clock interpretation in zone (like datetime.replace(tzinfo=))
  local gas = timegm(y, mo, d, h or 0, mi or 0, s or 0)
  local epoch = gas - zone.offset_at(gas)
  epoch = gas - zone.offset_at(epoch) -- refine across a transition
  return make_dt(epoch, zone)
end
M.dt_from_wall = dt_from_wall
M.make_dt = make_dt
M.timegm = timegm
M.fields_from_epoch = fields_from_epoch
M.valid_date = valid_date

local function dt_iso(dt, zone)
  local z = zone or dt.zone
  local off = z.offset_at(dt.epoch)
  local w = wall_fields(dt.epoch, z)
  local sign = off < 0 and "-" or "+"
  local a = math.abs(off)
  local oh = math.floor(a / 3600)
  local om = math.floor((a % 3600) / 60)
  local os_ = a % 60
  local suffix = string.format("%s%02d:%02d", sign, oh, om)
  if os_ ~= 0 then suffix = suffix .. string.format(":%02d", os_) end
  return string.format("%04d-%02d-%02dT%02d:%02d:%02d%s",
    w.year, w.month, w.day, w.hour, w.min, w.sec, suffix)
end

local function dt_datekey(dt, zone)
  local z = zone or dt.zone
  local w = wall_fields(dt.epoch, z)
  return string.format("%04d-%02d-%02d", w.year, w.month, w.day)
end

-- ---------------------------------------------------------------- JSON
local function utf8_encode_cp(cp)
  if cp < 0x80 then
    return string.char(cp)
  elseif cp < 0x800 then
    return string.char(0xC0 + math.floor(cp / 0x40), 0x80 + (cp % 0x40))
  elseif cp < 0x10000 then
    return string.char(0xE0 + math.floor(cp / 0x1000), 0x80 + (math.floor(cp / 0x40) % 0x40),
      0x80 + (cp % 0x40))
  else
    return string.char(0xF0 + math.floor(cp / 0x40000), 0x80 + (math.floor(cp / 0x1000) % 0x40),
      0x80 + (math.floor(cp / 0x40) % 0x40), 0x80 + (cp % 0x40))
  end
end

local function json_decode(s)
  local pos = 1
  local len = #s
  local function err(msg) error("JSON error at " .. pos .. ": " .. msg, 0) end
  local function ws()
    while pos <= len and s:sub(pos, pos):find("%s") do pos = pos + 1 end
  end
  local parse_value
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
        if e == '"' then out[#out + 1] = '"'; pos = pos + 2
        elseif e == "\\" then out[#out + 1] = "\\"; pos = pos + 2
        elseif e == "/" then out[#out + 1] = "/"; pos = pos + 2
        elseif e == "b" then out[#out + 1] = "\b"; pos = pos + 2
        elseif e == "f" then out[#out + 1] = "\f"; pos = pos + 2
        elseif e == "n" then out[#out + 1] = "\n"; pos = pos + 2
        elseif e == "r" then out[#out + 1] = "\r"; pos = pos + 2
        elseif e == "t" then out[#out + 1] = "\t"; pos = pos + 2
        elseif e == "u" then
          local hex = s:sub(pos + 2, pos + 5)
          if not hex:match("^%x%x%x%x$") then err("bad \\u escape") end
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
          out[#out + 1] = utf8_encode_cp(cp)
        else
          err("bad escape")
        end
      else
        out[#out + 1] = c
        pos = pos + 1
      end
    end
    err("unterminated string")
  end
  local function parse_number()
    local start = pos
    if s:sub(pos, pos) == "-" then pos = pos + 1 end
    while pos <= len and s:sub(pos, pos):match("[%d.eE+-]") do pos = pos + 1 end
    local n = tonumber(s:sub(start, pos - 1))
    if not n then err("bad number") end
    return n
  end
  parse_value = function()
    ws()
    local c = s:sub(pos, pos)
    if c == '"' then
      return parse_string()
    elseif c == "{" then
      pos = pos + 1
      local obj = setmetatable({}, object_mt)
      ws()
      if s:sub(pos, pos) == "}" then pos = pos + 1; return obj end
      while true do
        ws()
        if s:sub(pos, pos) ~= '"' then err("expected object key") end
        local k = parse_string()
        ws()
        if s:sub(pos, pos) ~= ":" then err("expected ':'") end
        pos = pos + 1
        obj[k] = parse_value()
        ws()
        local ch = s:sub(pos, pos)
        if ch == "}" then pos = pos + 1; return obj
        elseif ch == "," then pos = pos + 1
        else err("expected ',' or '}'") end
      end
    elseif c == "[" then
      pos = pos + 1
      local arr = setmetatable({}, array_mt)
      ws()
      if s:sub(pos, pos) == "]" then pos = pos + 1; return arr end
      while true do
        arr[#arr + 1] = parse_value()
        ws()
        local ch = s:sub(pos, pos)
        if ch == "]" then pos = pos + 1; return arr
        elseif ch == "," then pos = pos + 1
        else err("expected ',' or ']'") end
      end
    elseif s:sub(pos, pos + 3) == "true" then
      pos = pos + 4; return true
    elseif s:sub(pos, pos + 4) == "false" then
      pos = pos + 5; return false
    elseif s:sub(pos, pos + 3) == "null" then
      pos = pos + 4; return JSON_NULL
    else
      return parse_number()
    end
  end
  local v = parse_value()
  ws()
  if pos <= len then err("trailing data") end
  return v
end
M.json_decode = json_decode

-- Python-compatible string escaping (ensure_ascii=True)
local function json_escape(s)
  local out = {}
  local i = 1
  while i <= #s do
    local b = s:byte(i)
    if b == 34 then out[#out + 1] = '\\"'; i = i + 1
    elseif b == 92 then out[#out + 1] = "\\\\"; i = i + 1
    elseif b == 10 then out[#out + 1] = "\\n"; i = i + 1
    elseif b == 13 then out[#out + 1] = "\\r"; i = i + 1
    elseif b == 9 then out[#out + 1] = "\\t"; i = i + 1
    elseif b == 8 then out[#out + 1] = "\\b"; i = i + 1
    elseif b == 12 then out[#out + 1] = "\\f"; i = i + 1
    elseif b < 32 then
      out[#out + 1] = string.format("\\u%04x", b); i = i + 1
    elseif b < 128 then
      out[#out + 1] = string.char(b); i = i + 1
    else
      -- decode one UTF-8 codepoint; invalid bytes become \ufffd
      local cp, n
      if b >= 0xF0 then cp, n = b - 0xF0, 4
      elseif b >= 0xE0 then cp, n = b - 0xE0, 3
      elseif b >= 0xC0 then cp, n = b - 0xC0, 2
      else cp, n = 0xFFFD, 1 end
      local ok = n > 1
      if ok then
        for k = 1, n - 1 do
          local cb = s:byte(i + k)
          if not cb or cb < 0x80 or cb > 0xBF then ok = false; break end
          cp = cp * 0x40 + (cb - 0x80)
        end
      end
      if not ok then
        out[#out + 1] = "\\ufffd"; i = i + 1
      else
        if cp < 0x10000 then
          out[#out + 1] = string.format("\\u%04x", cp)
        else
          local hi = 0xD800 + math.floor((cp - 0x10000) / 0x400)
          local lo = 0xDC00 + ((cp - 0x10000) % 0x400)
          out[#out + 1] = string.format("\\u%04x\\u%04x", hi, lo)
        end
        i = i + n
      end
    end
  end
  return '"' .. table.concat(out) .. '"'
end
M.json_escape = json_escape

local function json_number(v)
  if v == math.floor(v) and math.abs(v) < 1e15 then
    return string.format("%.0f", v)
  end
  return tostring(v)
end

-- Generic indent-2 encoder (sorted object keys); null via JSON_NULL / nil in objects skipped by caller.
local function json_encode_indent(v, level)
  level = level or 0
  local pad = string.rep("  ", level)
  local pad2 = string.rep("  ", level + 1)
  if v == JSON_NULL or v == nil then return "null" end
  local t = type(v)
  if t == "string" then return json_escape(v) end
  if t == "number" then return json_number(v) end
  if t == "boolean" then return v and "true" or "false" end
  if t == "table" then
    if is_array(v) then
      if #v == 0 then return "[]" end
      local parts = {}
      for i = 1, #v do parts[i] = pad2 .. json_encode_indent(v[i], level + 1) end
      return "[\n" .. table.concat(parts, ",\n") .. "\n" .. pad .. "]"
    end
    local keys = {}
    for k in pairs(v) do keys[#keys + 1] = k end
    table.sort(keys)
    if #keys == 0 then return "{}" end
    local parts = {}
    for _, k in ipairs(keys) do
      parts[#parts + 1] = pad2 .. json_escape(tostring(k)) .. ": " .. json_encode_indent(v[k], level + 1)
    end
    return "{\n" .. table.concat(parts, ",\n") .. "\n" .. pad .. "}"
  end
  return "null"
end
M.json_encode = json_encode_indent

-- ---------------------------------------------------------------- private file
local O_RDONLY, O_WRONLY, O_CREAT, O_EXCL, O_DIRECTORY, O_NOFOLLOW, O_CLOEXEC =
  0, 1, 64, 128, 65536, 131072, 524288

local function random_token()
  local f = io.open("/dev/urandom", "rb")
  if f then
    local b = f:read(8); f:close()
    if b and #b == 8 then
      return (b:gsub(".", function(c) return string.format("%02x", c:byte()) end))
    end
  end
  math.randomseed(os.time() + math.floor(os.clock() * 1e6) + (ffi.C.getuid() or 0))
  return string.format("%08x%08x", math.random(0, 0x7fffffff), math.random(0, 0x7fffffff))
end

-- Atomically replace <directory>/<name>; error() on refusal (like PermissionError).
local function write_private_file(directory, name, data)
  if type(data) ~= "string" then
    error("write_private_file: data must be bytes, got " .. type(data), 2)
  end
  if not name or name == "" or basename(name) ~= name or name == "." or name == ".." then
    error(string.format("Target name must be a single path component, got: %q", tostring(name)), 2)
  end
  directory = abspath(directory)
  local parent = dirname(directory)
  if not file_exists(parent) then
    local ok, e = mkdir_p(parent, 448) -- 0700
    if not ok then error("Cannot create parent directory " .. parent .. ": " .. tostring(e), 2) end
  end
  local pfd = ffi.C.open(parent, O_RDONLY + O_DIRECTORY + O_CLOEXEC)
  if pfd < 0 then
    error("Cannot open parent directory " .. parent .. ": open failed", 2)
  end
  local pst = stat_info(parent)
  ffi.C.close(pfd)
  if not pst then error("Parent " .. parent .. " is not a directory", 2) end
  if pst.type ~= "directory" then error("Parent " .. parent .. " is not a directory", 2) end
  -- mode parsed as decimal digits of octal, e.g. 1777 / 755 / 777
  local function octal_digits_to_value(digits)
    local v = 0
    for i = 1, #digits do v = v * 8 + tonumber(digits:sub(i, i)) end
    return v
  end
  local pmode = octal_digits_to_value(tostring(pst.mode))
  if (pmode % 64 >= 8 or math.floor(pmode / 8) % 8 >= 2) then
    -- group/other writable bits are 022 octal = decimal checks below
  end
  local group_w = math.floor(pmode / 16) % 2
  local other_w = math.floor(pmode / 2) % 2
  local sticky = math.floor(pmode / 512) % 2
  if (group_w == 1 or other_w == 1) and sticky == 0 then
    error(string.format(
      "Parent directory %s is group/other writable without sticky bit (mode 0o%o)",
      parent, pmode), 2)
  end

  if not file_exists(directory) then
    ffi.C.mkdir(directory, 448)
  end
  local dfd = ffi.C.open(directory, O_RDONLY + O_DIRECTORY + O_NOFOLLOW + O_CLOEXEC)
  if dfd < 0 then
    error("Cannot open directory " .. directory .. " safely (symlink or error): open failed", 2)
  end
  local tmp_name = nil
  local ok, result = pcall(function()
    local st = stat_info(directory)
    if not st or st.type ~= "directory" then
      error(directory .. " is not a directory", 0)
    end
    local uid = ffi.C.getuid()
    if st.uid ~= uid then
      error(string.format("%s is not owned by current user (uid %d != %d)", directory, st.uid, uid), 0)
    end
    local dmode = octal_digits_to_value(tostring(st.mode))
    if math.floor(dmode / 16) % 2 == 1 or math.floor(dmode / 2) % 2 == 1 then
      error(string.format("%s has insecure permissions (mode 0o%o)", directory, dmode), 0)
    end
    tmp_name = "." .. name .. "." .. random_token() .. ".tmp"
    local tfd = ffi.C.openat(dfd, tmp_name, O_WRONLY + O_CREAT + O_EXCL + O_NOFOLLOW + O_CLOEXEC, ffi.cast('int', 384))
    if tfd < 0 then error("openat temporary file failed", 0) end
    local okw, errw = pcall(function()
      local off = 1
      while off <= #data do
        local buf = ffi.new("char[?]", #data - off + 1)
        ffi.copy(buf, data:sub(off), #data - off + 1)
        local n = ffi.C.write(tfd, buf, #data - off + 1)
        if n <= 0 then error("Zero bytes written to temporary file", 0) end
        off = off + n
      end
      ffi.C.fsync(tfd)
    end)
    ffi.C.close(tfd)
    if not okw then error(errw, 0) end
    local dest = directory .. "/" .. name
    local tmp_path = directory .. "/" .. tmp_name
    if not os.rename(tmp_path, dest) then
      error("rename temporary file failed", 0)
    end
    tmp_name = nil
    ffi.C.fsync(dfd)
  end)
  ffi.C.close(dfd)
  if not ok then
    if tmp_name then
      os.remove(directory .. "/" .. tmp_name)
    end
    error(result, 2)
  end
  return true
end
M.write_private_file = write_private_file

-- ---------------------------------------------------------------- text helpers
local function trunc_chars(s, maxchars)
  if #s <= maxchars then return s end
  local count, i = 0, 1
  while i <= #s and count < maxchars do
    local b = s:byte(i)
    local n = (b >= 0xF0 and 4) or (b >= 0xE0 and 3) or (b >= 0xC0 and 2) or 1
    if b >= 128 and b < 192 then n = 1 end
    i = i + n
    count = count + 1
  end
  return s:sub(1, i - 1)
end
M._trunc_chars = trunc_chars

local function trunc_bytes_clean(s, maxbytes)
  if #s <= maxbytes then return s end
  local t = s:sub(1, maxbytes)
  -- drop a trailing incomplete UTF-8 sequence (decode errors="ignore")
  local i = #t
  while i > 1 and t:byte(i) >= 128 and t:byte(i) < 192 do i = i - 1 end
  local b = t:byte(i)
  if b >= 192 then
    local need = (b >= 0xF0 and 4) or (b >= 0xE0 and 3) or 2
    if #t - i + 1 < need then t = t:sub(1, i - 1) end
  end
  return t
end

local function py_str(v)
  if v == nil or v == JSON_NULL then return "None" end
  if v == true then return "True" end
  if v == false then return "False" end
  if type(v) == "number" then
    if v == math.floor(v) and math.abs(v) < 1e15 then return string.format("%.0f", v) end
    return tostring(v)
  end
  if type(v) == "string" then return v end
  return tostring(v)
end
M._py_str = py_str

local function py_bool(v)
  if v == nil or v == JSON_NULL or v == false then return false end
  if v == 0 or v == "" then return false end
  if type(v) == "table" and #v == 0 and not is_object(v) then return false end
  if is_object(v) then
    local any = false
    for _ in pairs(v) do any = true; break end
    return any
  end
  return true
end
M._py_bool = py_bool

local function split(s, sep)
  local out = {}
  local start = 1
  while true do
    local i = s:find(sep, start, true)
    if not i then
      out[#out + 1] = s:sub(start)
      break
    end
    out[#out + 1] = s:sub(start, i - 1)
    start = i + #sep
  end
  return out
end
M._split = split

local function trim(s)
  return (s:gsub("^%s+", ""):gsub("%s+$", ""))
end

function M.unescape_text(text)
  text = text:gsub("\\n", "\n")
  text = text:gsub("\\N", "\n")
  text = text:gsub("\\,", ",")
  text = text:gsub("\\;", ";")
  text = text:gsub("\\\\", "\\")
  return text
end

local function warn(msg)
  io.stderr:write(msg .. "\n")
end

function M.unfold_ics(text)
  local lines = {}
  local current = ""
  local line_count = 0
  local function emit()
    if trim(current) ~= "" then
      lines[#lines + 1] = trim(current)
      line_count = line_count + 1
      return line_count >= M.MAX_LINES
    end
    return false
  end
  for raw in (text .. "\n"):gmatch("(.-)\n") do
    local line = raw:gsub("\r$", "")
    if line:sub(1, 1) == " " or line:sub(1, 1) == "\t" then
      local addition = line:sub(2)
      if #(current .. addition) > M.MAX_LINE_BYTES then
        warn(string.format("fetch-events: warning: line exceeded MAX_LINE_BYTES (%d)", M.MAX_LINE_BYTES))
      else
        current = current .. addition
      end
    else
      if emit() then
        warn(string.format("fetch-events: warning: feed reached MAX_LINES (%d)", M.MAX_LINES))
        return lines
      end
      current = line
      if #current > M.MAX_LINE_BYTES then
        warn(string.format("fetch-events: warning: line exceeded MAX_LINE_BYTES (%d)", M.MAX_LINE_BYTES))
        current = trunc_bytes_clean(current, M.MAX_LINE_BYTES)
      end
    end
  end
  emit()
  return lines
end

function M.parse_prop_line(line)
  local colon = line:find(":", 1, true)
  if not colon then return line:upper(), {}, "" end
  local prop_part = line:sub(1, colon - 1)
  local val = line:sub(colon + 1)
  local parts = split(prop_part, ";")
  local name = parts[1]:upper()
  local params = {}
  for i = 2, #parts do
    local p = parts[i]
    local eq = p:find("=", 1, true)
    if eq then
      params[p:sub(1, eq - 1):upper()] = trim(p:sub(eq + 1):gsub('^"', ""):gsub('"$', ""))
    end
  end
  return name, params, val
end

local function parse_ymd(s)
  local y, mo, d = s:match("^(%d%d%d%d)(%d%d)(%d%d)$")
  if not y then return nil end
  y, mo, d = tonumber(y), tonumber(mo), tonumber(d)
  if not valid_date(y, mo, d) then return nil end
  return y, mo, d
end

local function parse_ymdhms(s)
  local y, mo, d, h, mi, sec = s:match("^(%d%d%d%d)(%d%d)(%d%d)T(%d%d)(%d%d)(%d%d)$")
  if not y then return nil end
  y, mo, d, h, mi, sec = tonumber(y), tonumber(mo), tonumber(d), tonumber(h), tonumber(mi), tonumber(sec)
  if not valid_date(y, mo, d) or h > 23 or mi > 59 or sec > 60 then return nil end
  return y, mo, d, h, mi, sec
end

-- Returns dt, is_all_day  or  nil, err
function M.parse_datetime(val, params, local_tz)
  params = params or {}
  val = trim(val)
  local is_all_day = params.VALUE == "DATE" or #val == 8
  if is_all_day then
    local y, mo, d = parse_ymd(val:sub(1, 8))
    if not y then return nil, "bad date: " .. val end
    return dt_from_wall(local_tz, y, mo, d, 0, 0, 0), true
  end
  local tz = local_tz
  local tzid = params.TZID
  if tzid then
    tz = zone_by_name(tzid) or local_tz
  end
  if val:sub(-1) == "Z" then
    local y, mo, d, h, mi, sec = parse_ymdhms(val:sub(1, 15))
    if not y then return nil, "bad datetime: " .. val end
    return make_dt(timegm(y, mo, d, h, mi, sec), utc_zone), false
  end
  local y, mo, d, h, mi, sec = parse_ymdhms(val:sub(1, 15))
  if not y then return nil, "bad datetime: " .. val end
  return dt_from_wall(tz, y, mo, d, h, mi, sec), false
end

function M.parse_duration(val)
  local s = trim(val)
  local sign = 1
  if s:sub(1, 1) == "-" then sign = -1; s = s:sub(2)
  elseif s:sub(1, 1) == "+" then s = s:sub(2) end
  if s:sub(1, 1) ~= "P" then return 3600 * sign end
  s = s:sub(2)
  local tparts = split(s, "T")
  if #tparts > 2 then return 3600 * sign end
  local datepart, timepart = tparts[1], tparts[2] or ""
  local function num(pat, str)
    local v = str:match(pat)
    return v and tonumber(v) or 0
  end
  local weeks = num("^(%d+)W$", datepart)
  local days = num("^(%d+)D$", datepart)
  -- combined date part like 1W2D / 2D : extract each component
  if datepart ~= "" then
    local w = datepart:match("^(%d+)W")
    local dd = datepart:match("(%d+)D$")
    if w then weeks = tonumber(w) end
    if dd then days = tonumber(dd) end
    -- validate the whole date part is only W/D components
    local rest = datepart:gsub("^%d+W", ""):gsub("^%d+D", ""):gsub("^%d+D", "")
    if rest ~= "" and datepart ~= "" then
      -- allow only patterns <n>W [<n>D] or <n>D
      if not (datepart:match("^%d+W%d+D$") or datepart:match("^%d+W$")
        or datepart:match("^%d+D$")) then
        return 3600 * sign
      end
    end
  end
  local hours, mins, secs = 0, 0, 0
  if timepart ~= "" or tparts[2] then
    if not (timepart:match("^%d+H%d+M%d+S$") or timepart:match("^%d+H%d+M$")
      or timepart:match("^%d+H%d+S$") or timepart:match("^%d+H$")
      or timepart:match("^%d+M%d+S$") or timepart:match("^%d+M$")
      or timepart:match("^%d+S$") or timepart == "") then
      return 3600 * sign
    end
    hours = tonumber(timepart:match("(%d+)H")) or 0
    mins = tonumber(timepart:match("(%d+)M")) or 0
    secs = tonumber(timepart:match("(%d+)S")) or 0
  end
  local total = weeks * 604800 + days * 86400 + hours * 3600 + mins * 60 + secs
  return total * sign
end

function M.parse_rrule(rrule_str)
  local out = {}
  for _, part in ipairs(split(rrule_str, ";")) do
    local eq = part:find("=", 1, true)
    if eq then
      local k = part:sub(1, eq - 1):upper()
      local v = part:sub(eq + 1)
      if k == "BYDAY" then
        local days = {}
        for _, d in ipairs(split(v, ",")) do days[#days + 1] = trim(d):upper() end
        out[k] = days
      elseif k == "INTERVAL" then
        local n = tonumber(v)
        if n then
          out[k] = math.max(M.INTERVAL_MIN, math.min(math.floor(n), M.INTERVAL_MAX))
        else
          out[k] = 1
        end
      elseif k == "COUNT" then
        local n = tonumber(v)
        if n then
          out[k] = math.max(M.COUNT_MIN, math.min(math.floor(n), M.COUNT_MAX))
        end
      else
        out[k] = v
      end
    end
  end
  return out
end

local function find_meeting_url(loc, desc)
  local hay = loc .. " " .. desc
  local pos = 1
  while true do
    local s_http = hay:find("http://", pos, true)
    local s_https = hay:find("https://", pos, true)
    local s, host_start
    if s_https and (not s_http or s_https < s_http) then
      s, host_start = s_https, s_https + 8
    elseif s_http then
      s, host_start = s_http, s_http + 7
    else
      break
    end
    local slash = hay:find("/", host_start, true)
    if slash then
      local host = hay:sub(host_start, slash - 1):lower()
      local ok = host == "meet.google.com" or host == "teams.microsoft.com"
        or host:match("^[%w-]+%.zoom%.us$") ~= nil
        or host:match("^[%w-]+%.webex%.com$") ~= nil
      if ok then
        local e = slash
        while e <= #hay do
          local c = hay:sub(e, e)
          if c:find("%s") or c == "<" or c == ">" or c == "'"
            or c == '"' or c == "`" then
            break
          end
          e = e + 1
        end
        return hay:sub(s, e - 1)
      end
    end
    pos = host_start
  end
  if loc:sub(1, 7) == "http://" or loc:sub(1, 8) == "https://" then
    return loc
  end
  return ""
end

local function wall_add_days(w, days)
  local y, mo, d = civil_from_days(days_from_civil(w.year, w.month, w.day) + days)
  return { year = y, month = mo, day = d, hour = w.hour, min = w.min, sec = w.sec }
end

-- event_data: {id, summary, start_dt, duration(sec), all_day, rrule, exdates(set table), ...}
function M.expand_event(event_data, window_start, window_end, local_tz)
  local start_dt = event_data.start_dt
  local is_all_day = event_data.all_day
  local duration = event_data.duration
  local rrule = event_data.rrule
  local exdates = event_data.exdates or {}
  local instances = {}

  if not rrule then
    if start_dt.epoch + duration >= window_start.epoch
      and start_dt.epoch <= window_end.epoch then
      instances[#instances + 1] = start_dt
    end
  else
    local freq = rrule.FREQ
    local raw_interval = tonumber(rrule.INTERVAL) or 1
    local interval = math.max(M.INTERVAL_MIN, math.min(math.floor(raw_interval), M.INTERVAL_MAX))
    local count = nil
    if rrule.COUNT ~= nil then
      local rc = tonumber(rrule.COUNT)
      if rc then count = math.max(M.COUNT_MIN, math.min(math.floor(rc), M.COUNT_MAX)) end
    end
    local until_dt = nil
    if rrule.UNTIL then
      local u = M.parse_datetime(rrule.UNTIL, {}, local_tz)
      if u then until_dt = u end
    end
    local day_map = { MO = 0, TU = 1, WE = 2, TH = 3, FR = 4, SA = 5, SU = 6 }
    local generated = 0
    local iteration_count = 0
    local zone = start_dt.zone
    local sw = start_dt.wall

    if freq == "DAILY" then
      local w = sw
      while true do
        local curr = dt_from_wall(zone, w.year, w.month, w.day, w.hour, w.min, w.sec)
        if curr.epoch > window_end.epoch or iteration_count >= M.MAX_INSTANCES_PER_EVENT then
          break
        end
        iteration_count = iteration_count + 1
        if until_dt and curr.epoch > until_dt.epoch then break end
        if count and generated >= count then break end
        generated = generated + 1
        if curr.epoch + duration >= window_start.epoch then
          instances[#instances + 1] = curr
        end
        w = wall_add_days(w, interval)
      end
    elseif freq == "WEEKLY" then
      local target_days = {}
      if rrule.BYDAY then
        for _, d in ipairs(rrule.BYDAY) do
          local idx = day_map[d:sub(-2)]
          if idx ~= nil then target_days[#target_days + 1] = idx end
        end
      else
        target_days = { weekday_mon0(sw.year, sw.month, sw.day) }
      end
      table.sort(target_days)
      local week_start_days = days_from_civil(sw.year, sw.month, sw.day)
        - weekday_mon0(sw.year, sw.month, sw.day)
      local stop = false
      while not stop do
        local wy, wm, wd = civil_from_days(week_start_days)
        local week_wall_epoch = dt_from_wall(zone, wy, wm, wd, sw.hour, sw.min, sw.sec).epoch
        if week_wall_epoch > window_end.epoch
          or iteration_count >= M.MAX_INSTANCES_PER_EVENT then
          break
        end
        local last_inst = nil
        for _, day_idx in ipairs(target_days) do
          iteration_count = iteration_count + 1
          if iteration_count > M.MAX_INSTANCES_PER_EVENT then break end
          local iy, im, idd = civil_from_days(week_start_days + day_idx)
          local inst = dt_from_wall(zone, iy, im, idd, sw.hour, sw.min, sw.sec)
          last_inst = inst
          if inst.epoch < start_dt.epoch then
            -- continue (Python: continue inner loop)
          elseif until_dt and inst.epoch > until_dt.epoch then
            stop = true; break
          elseif count and generated >= count then
            stop = true; break
          else
            generated = generated + 1
            if inst.epoch > window_end.epoch then
              stop = true; break
            end
            if inst.epoch + duration >= window_start.epoch then
              instances[#instances + 1] = inst
            end
          end
        end
        if stop then break end
        if (count and generated >= count)
          or (until_dt and last_inst and last_inst.epoch > until_dt.epoch)
          or iteration_count >= M.MAX_INSTANCES_PER_EVENT then
          break
        end
        week_start_days = week_start_days + interval * 7
      end
    elseif freq == "MONTHLY" then
      local w = sw
      while true do
        local curr = dt_from_wall(zone, w.year, w.month, w.day, w.hour, w.min, w.sec)
        if curr.epoch > window_end.epoch or iteration_count >= M.MAX_INSTANCES_PER_EVENT then
          break
        end
        iteration_count = iteration_count + 1
        if until_dt and curr.epoch > until_dt.epoch then break end
        if count and generated >= count then break end
        generated = generated + 1
        if curr.epoch + duration >= window_start.epoch then
          instances[#instances + 1] = curr
        end
        local total_months = (w.year * 12 + (w.month - 1)) + interval
        local ny = math.floor(total_months / 12)
        local nm = (total_months % 12) + 1
        w = { year = ny, month = nm, day = math.min(w.day, 28),
          hour = w.hour, min = w.min, sec = w.sec }
      end
    elseif freq == "YEARLY" then
      local w = sw
      while true do
        local curr = dt_from_wall(zone, w.year, w.month, w.day, w.hour, w.min, w.sec)
        if curr.epoch > window_end.epoch or iteration_count >= M.MAX_INSTANCES_PER_EVENT then
          break
        end
        iteration_count = iteration_count + 1
        if until_dt and curr.epoch > until_dt.epoch then break end
        if count and generated >= count then break end
        generated = generated + 1
        if curr.epoch + duration >= window_start.epoch then
          instances[#instances + 1] = curr
        end
        local ny = w.year + interval
        if not valid_date(ny, w.month, w.day) then break end
        w = { year = ny, month = w.month, day = w.day,
          hour = w.hour, min = w.min, sec = w.sec }
      end
    end
  end

  local expanded = {}
  for _, inst_start in ipairs(instances) do
    if not (exdates["e:" .. inst_start.epoch]
      or exdates["d:" .. dt_datekey(inst_start, inst_start.zone)]) then
      local inst_end_epoch = inst_start.epoch + duration
      local local_start = make_dt(inst_start.epoch, local_tz)
      local local_end = make_dt(inst_end_epoch, local_tz)
      local desc = event_data.description or ""
      local loc = event_data.location or ""
      local meeting_url = find_meeting_url(loc, desc)
      local end_key_dt = local_end
      if is_all_day and local_end.epoch > local_start.epoch then
        end_key_dt = make_dt(local_end.epoch - 1, local_tz)
      end
      local sw2 = local_start.wall
      local ew2 = local_end.wall
      expanded[#expanded + 1] = {
        id = event_data.id,
        summary = event_data.summary,
        start = dt_iso(local_start, local_tz),
        ["end"] = dt_iso(local_end, local_tz),
        dateKey = string.format("%04d-%02d-%02d", sw2.year, sw2.month, sw2.day),
        endDateKey = dt_datekey(end_key_dt, local_tz),
        timeStr = is_all_day and "All Day" or string.format("%02d:%02d \226\128\147 %02d:%02d",
          sw2.hour, sw2.min, ew2.hour, ew2.min),
        startTs = inst_start.epoch,
        endTs = inst_end_epoch,
        allDay = is_all_day,
        location = loc,
        description = desc,
        meetingUrl = meeting_url,
      }
    end
  end
  return expanded
end

function M.parse_ics_content(content, window_start, window_end, local_tz)
  local events = {}
  local in_vevent = false
  local current = nil
  local vevent_count = 0
  for _, line in ipairs(M.unfold_ics(content)) do
    if line == "BEGIN:VEVENT" then
      vevent_count = vevent_count + 1
      if vevent_count > M.MAX_VEVENTS_PER_FEED then
        warn(string.format(
          "fetch-events: warning: feed reached MAX_VEVENTS_PER_FEED (%d)", M.MAX_VEVENTS_PER_FEED))
        break
      end
      in_vevent = true
      current = { exdates = {} }
    elseif line == "END:VEVENT" then
      in_vevent = false
      if current and current.start_dt and current.status ~= "CANCELLED" then
        if current.duration == nil then
          current.duration = current.all_day and 86400 or 3600
        end
        local expanded = M.expand_event(current, window_start, window_end, local_tz)
        for _, ev in ipairs(expanded) do events[#events + 1] = ev end
      end
      current = nil
    elseif in_vevent and current then
      local prop, params, val = M.parse_prop_line(line)
      if prop == "UID" then
        current.id = val:sub(1, 255)
      elseif prop == "SUMMARY" then
        current.summary = M.unescape_text(trunc_chars(val, M.MAX_SUMMARY))
      elseif prop == "STATUS" then
        current.status = val:upper()
      elseif prop == "LOCATION" then
        current.location = M.unescape_text(trunc_chars(val, M.MAX_LOCATION))
      elseif prop == "DESCRIPTION" then
        current.description = M.unescape_text(trunc_chars(val, M.MAX_DESCRIPTION))
      elseif prop == "DTSTART" then
        local dt, is_all_day = M.parse_datetime(val, params, local_tz)
        if dt then current.start_dt = dt; current.all_day = is_all_day end
      elseif prop == "DTEND" then
        local dt = M.parse_datetime(val, params, local_tz)
        if dt then
          current.end_dt = dt
          if current.start_dt then
            current.duration = dt.epoch - current.start_dt.epoch
          end
        end
      elseif prop == "DURATION" then
        current.duration = M.parse_duration(val)
      elseif prop == "RRULE" then
        current.rrule = M.parse_rrule(val)
      elseif prop == "EXDATE" then
        for _, part in ipairs(split(val, ",")) do
          local n = 0
          for _ in pairs(current.exdates) do n = n + 1 end
          if n >= M.MAX_EXDATES then break end
          local dt, is_date = M.parse_datetime(trim(part), params, local_tz)
          if dt then
            if is_date then
              current.exdates["d:" .. dt_datekey(dt, dt.zone)] = true
            else
              current.exdates["e:" .. dt.epoch] = true
            end
          end
        end
      end
    end
  end
  return events
end

-- ---------------------------------------------------------------- fetching
local function file_size(path)
  local pipe = io.popen("stat -c '%s' -- " .. shell_q(path) .. " 2>/dev/null")
  if not pipe then return nil end
  local out = pipe:read("*l"); pipe:close()
  return tonumber(out)
end
M._file_size = file_size

local function curl_fetch(url, cal_name)
  local bodyf = os.tmpname()
  local errf = os.tmpname()
  local statusf = os.tmpname()
  local parts = {
    "/usr/bin/curl", "-sS", "-f", "-L", "--max-redirs", "5",
    "--proto", shell_q("=https"), "--proto-redir", shell_q("=https"),
    "--connect-timeout", "10", "--max-time", tostring(M.FEED_DEADLINE_S),
    "--max-filesize", tostring(M.MAX_FEED_BYTES + 1),
    "-A", shell_q(M.USER_AGENT),
  }
  local cert = os.getenv("SSL_CERT_FILE")
  if cert and cert ~= "" then
    parts[#parts + 1] = "--cacert"; parts[#parts + 1] = shell_q(cert)
  end
  parts[#parts + 1] = "-o"; parts[#parts + 1] = shell_q(bodyf)
  parts[#parts + 1] = shell_q(url)
  local cmd = table.concat(parts, " ") .. " 2>" .. shell_q(errf)
    .. "; echo $? > " .. shell_q(statusf)
  os.execute(cmd)
  local status = tonumber(read_file(statusf) or "1") or 1
  local errtext = read_file(errf) or ""
  os.remove(statusf); os.remove(errf)
  if status ~= 0 then
    os.remove(bodyf)
    local low = errtext:lower()
    if low:find("not allowed", 1, true) or low:find("protocol", 1, true) then
      return nil, "insecure_redirect", "Insecure redirect to non-https URL"
    elseif low:find("maximum file size exceeded", 1, true) then
      return nil, "too_large", "exceeded"
    elseif low:find("maximum (%d?5?) redirects", 1, false)
      or low:find("too many redirects", 1, true) then
      return nil, "too_many_redirects", "Too many redirects (max 5)"
    end
    local first = errtext:match("^([^\n]+)") or ("curl exit " .. status)
    return nil, "curl_error", trim(first)
  end
  local f = io.open(bodyf, "rb")
  if not f then os.remove(bodyf); return nil, "curl_error", "no body" end
  local chunks, total = {}, 0
  while true do
    local chunk = f:read(65536)
    if not chunk then break end
    total = total + #chunk
    if total > M.MAX_FEED_BYTES then
      f:close(); os.remove(bodyf)
      return nil, "too_large", "exceeded"
    end
    chunks[#chunks + 1] = chunk
  end
  f:close(); os.remove(bodyf)
  return table.concat(chunks)
end

function M.fetch_feed(feed_info, window_start, window_end, local_tz)
  local enabled = feed_info.enabled
  if enabled == nil then enabled = true end
  if not enabled then return {} end
  local account = trunc_chars(py_str(feed_info.account ~= nil and feed_info.account or "Personal"), 128)
  local cal_name = trunc_chars(py_str(feed_info.name ~= nil and feed_info.name or "Calendar"), 128)
  local color = py_str(feed_info.color ~= nil and feed_info.color or "#4285f4")
  if not color:match("^#[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]$") then
    color = "#4285f4"
  end
  local url = feed_info.url
  local path = feed_info.path
  local content = ""
  local ok, result = pcall(function()
    if url ~= nil and url ~= JSON_NULL then
      local raw_url = py_str(url)
      if raw_url:sub(1, 9) == "webcal://" then
        raw_url = "https://" .. raw_url:sub(10)
      end
      local scheme = raw_url:match("^([%w%+%.-]+)://")
      if not scheme or scheme:lower() ~= "https" then
        warn(string.format("fetch-events: refusing non-HTTPS feed URL: %s", raw_url))
        return nil
      end
      local body, kind, msg = curl_fetch(raw_url, cal_name)
      if not body then
        if kind == "too_large" then
          warn(string.format(
            "fetch-events: feed '%s' exceeded MAX_FEED_BYTES (%d)", cal_name, M.MAX_FEED_BYTES))
        else
          error(msg or "fetch failed", 0)
        end
        return nil
      end
      content = body
    elseif path ~= nil and path ~= JSON_NULL then
      local expanded = expanduser(py_str(path))
      if file_exists(expanded) then
        local st = stat_info(expanded)
        if not st or st.type ~= "regular file" then
          warn(string.format("fetch-events: local feed '%s' is not a regular file", cal_name))
          return nil
        end
        if st.uid ~= ffi.C.getuid() then
          warn(string.format("fetch-events: local feed '%s' is not owned by current user", cal_name))
          return nil
        end
        local size = file_size(expanded) or 0
        if size > M.MAX_FEED_BYTES then
          warn(string.format(
            "fetch-events: local feed '%s' size (%d) exceeds MAX_FEED_BYTES (%d)",
            cal_name, size, M.MAX_FEED_BYTES))
          return nil
        end
        local data = read_file(expanded) or ""
        if #data > M.MAX_FEED_BYTES then
          warn(string.format(
            "fetch-events: local feed '%s' exceeded MAX_FEED_BYTES (%d)", cal_name, M.MAX_FEED_BYTES))
          return nil
        end
        content = data
      end
    end
    return true
  end)
  if not ok then
    warn(string.format("fetch-events: failed to fetch feed '%s': %s", cal_name, tostring(result)))
    return {}
  end
  if result == nil then return {} end
  if not content or content == "" then return {} end
  local ok2, raw_events = pcall(M.parse_ics_content, content, window_start, window_end, local_tz)
  if not ok2 then
    warn(string.format("fetch-events: error parsing feed '%s': %s", cal_name, tostring(raw_events)))
    return {}
  end
  for _, ev in ipairs(raw_events) do
    ev.account = account
    ev.calendar = cal_name
    ev.color = color
    ev.isLocal = path ~= nil and path ~= JSON_NULL
    if path ~= nil and path ~= JSON_NULL then
      ev.localPath = expanduser(py_str(path))
    end
  end
  return raw_events
end

function M.compute_next_event(events, now_ts, badge_minutes)
  badge_minutes = badge_minutes or 60
  local upcoming = {}
  for _, ev in ipairs(events) do
    if not ev.allDay then
      local start_ts, end_ts = ev.startTs, ev.endTs
      if start_ts <= now_ts and now_ts < end_ts then
        upcoming[#upcoming + 1] = { start_ts, ev, 0, true }
      elseif start_ts > now_ts then
        local diff_min = math.floor((start_ts - now_ts) / 60)
        if badge_minutes <= 0 or diff_min <= badge_minutes then
          upcoming[#upcoming + 1] = { start_ts, ev, diff_min, false }
        end
      end
    end
  end
  if #upcoming == 0 then return nil end
  table.sort(upcoming, function(a, b) return a[1] < b[1] end)
  local next_ev = upcoming[1][2]
  local diff_min = upcoming[1][3]
  local in_progress = upcoming[1][4]
  local summary = next_ev.summary or "Event"
  local badge_text
  if in_progress or diff_min <= 0 then
    badge_text = summary .. " now"
  else
    badge_text = string.format("%s in %dm", summary, diff_min)
  end
  return {
    summary = summary,
    start = next_ev.start,
    ["end"] = next_ev["end"],
    startTs = next_ev.startTs,
    endTs = next_ev.endTs,
    minutesUntil = in_progress and 0 or diff_min,
    inProgress = in_progress,
    badgeText = badge_text,
    color = next_ev.color or "#4285f4",
    account = next_ev.account or "",
  }
end

-- Ordered indent-2 JSON encoding matching Python json.dumps(payload, indent=2)
local EVENT_KEYS = {
  "id", "summary", "start", "end", "dateKey", "endDateKey", "timeStr",
  "startTs", "endTs", "allDay", "location", "description", "meetingUrl",
  "account", "calendar", "color", "isLocal", "localPath",
}
local NEXT_KEYS = {
  "summary", "start", "end", "startTs", "endTs", "minutesUntil",
  "inProgress", "badgeText", "color", "account",
}

local function encode_scalar(v)
  if v == nil or v == JSON_NULL then return "null" end
  if type(v) == "string" then return json_escape(v) end
  if type(v) == "boolean" then return v and "true" or "false" end
  if type(v) == "number" then return json_number(v) end
  return json_escape(tostring(v))
end

local function encode_object_in_order(obj, keys, level)
  local present = {}
  for _, k in ipairs(keys) do
    if obj[k] ~= nil then present[#present + 1] = k end
  end
  if #present == 0 then return "{}" end
  local pad = string.rep("  ", level)
  local pad2 = string.rep("  ", level + 1)
  local parts = {}
  for _, k in ipairs(present) do
    parts[#parts + 1] = pad2 .. json_escape(k) .. ": " .. encode_scalar(obj[k])
  end
  return "{\n" .. table.concat(parts, ",\n") .. "\n" .. pad .. "}"
end

function M.encode_payload(payload)
  local lines = {}
  lines[#lines + 1] = "{"
  lines[#lines + 1] = '  "updatedAt": ' .. encode_scalar(payload.updatedAt) .. ","
  local events = payload.events
  if #events == 0 then
    lines[#lines + 1] = '  "events": [],'
  else
    lines[#lines + 1] = '  "events": ['
    for i, ev in ipairs(events) do
      local s = encode_object_in_order(ev, EVENT_KEYS, 2)
      -- indent the object opening brace by 4 spaces
      s = "    " .. s
      if i < #events then s = s .. "," end
      lines[#lines + 1] = s
    end
    lines[#lines + 1] = "  ],"
  end
  if payload.nextEvent == nil then
    lines[#lines + 1] = '  "nextEvent": null'
  else
    lines[#lines + 1] = '  "nextEvent": ' .. encode_object_in_order(payload.nextEvent, NEXT_KEYS, 1)
  end
  lines[#lines + 1] = "}"
  return table.concat(lines, "\n")
end

-- Returns payload bytes string, applying the output-cap shedding rules.
function M.make_payload_bytes(now_ts, events, next_event)
  local payload = { updatedAt = now_ts, events = events, nextEvent = next_event }
  local bytes = M.encode_payload(payload)
  if #bytes > M.MAX_OUTPUT_BYTES then
    for _, ev in ipairs(events) do ev.description = "" end
    bytes = M.encode_payload(payload)
  end
  while #events > 0 and #bytes > M.MAX_OUTPUT_BYTES do
    events[#events] = nil
    bytes = M.encode_payload(payload)
  end
  return bytes
end

-- ---------------------------------------------------------------- main
local function load_feeds(config_path)
  local feeds = {}
  if not file_exists(config_path) then return feeds end
  local st = stat_info(config_path)
  if not st or st.type ~= "regular file" then
    warn(string.format("fetch-events: config %s is not a regular file", config_path))
    return feeds
  end
  if st.uid ~= ffi.C.getuid() then
    warn(string.format("fetch-events: config %s is not owned by current user", config_path))
    return feeds
  end
  local size = file_size(config_path) or 0
  if size > M.MAX_CONFIG_BYTES then
    warn(string.format("fetch-events: config %s size (%d) exceeds MAX_CONFIG_BYTES (%d)",
      config_path, size, M.MAX_CONFIG_BYTES))
    return feeds
  end
  local raw = read_file(config_path) or ""
  if #raw > M.MAX_CONFIG_BYTES then
    warn(string.format("fetch-events: config exceeds MAX_CONFIG_BYTES (%d)", M.MAX_CONFIG_BYTES))
    return feeds
  end
  local ok, loaded = pcall(json_decode, raw)
  if not ok then
    warn(string.format("fetch-events: failed to read config %s: %s", config_path, tostring(loaded)))
    return feeds
  end
  if not is_array(loaded) then
    warn("fetch-events: config must be a JSON list")
    return feeds
  end
  if #loaded > M.MAX_FEEDS then
    warn(string.format("fetch-events: config feeds (%d) exceeds MAX_FEEDS (%d), truncating",
      #loaded, M.MAX_FEEDS))
  end
  for i = 1, math.min(#loaded, M.MAX_FEEDS) do
    local raw_feed = loaded[i]
    if is_object(raw_feed) then
      local feed = {}
      local en = raw_feed.enabled
      feed.enabled = en == nil and true or py_bool(en)
      local acc = raw_feed.account
      feed.account = trunc_chars(py_str(acc ~= nil and acc or "Personal"), 128)
      local nm = raw_feed.name
      feed.name = trunc_chars(py_str(nm ~= nil and nm or "Calendar"), 128)
      local color = py_str(raw_feed.color ~= nil and raw_feed.color or "#4285f4")
      if not color:match("^#[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]$") then
        color = "#4285f4"
      end
      feed.color = color
      if raw_feed.url ~= nil then
        local raw_url = py_str(raw_feed.url)
        if raw_url:sub(1, 9) == "webcal://" then
          raw_url = "https://" .. raw_url:sub(10)
        end
        local scheme = raw_url:match("^([%w%+%.-]+)://")
        if not scheme or scheme:lower() ~= "https" then
          warn(string.format("fetch-events: refusing non-HTTPS feed URL: %s", raw_url))
        else
          feed.url = raw_url
        end
      end
      if raw_feed.path ~= nil then
        feed.path = py_str(raw_feed.path)
      end
      feeds[#feeds + 1] = feed
    end
  end
  return feeds
end
M._load_feeds = load_feeds

local USAGE = [[usage: fetch-events.lua [-h] [--config CONFIG] [--output OUTPUT]
                     [--badge-minutes BADGE_MINUTES] [--print] [--now NOW]
                     [--deadline DEADLINE] [--no-rlimits]

Fetch and cache calendar events for fred.clock

options:
  -h, --help            show this help message and exit
  --config CONFIG       Path to calendars.json
  --output OUTPUT       Path to write events.json cache
  --badge-minutes BADGE_MINUTES
                        Max minutes ahead for countdown badge
  --print               Print payload to stdout instead of writing file
  --now NOW             Override current epoch timestamp for testing
  --deadline DEADLINE   Self-imposed alarm deadline in seconds
  --no-rlimits          Disable resource rlimits
]]

local function parse_args(argv)
  local opts = {
    config = M.DEFAULT_CONFIG_PATH,
    output = M.DEFAULT_CACHE_PATH,
    badge_minutes = 60,
    print_payload = false,
    now = nil,
    deadline = M.DEADLINE_S,
    no_rlimits = false,
  }
  local i = 1
  local function need_value(name)
    i = i + 1
    if argv[i] == nil then
      io.stderr:write(USAGE)
      io.stderr:write(string.format("fetch-events: error: argument %s: expected one argument\n", name))
      os.exit(2)
    end
    return argv[i]
  end
  local function as_int(name, v)
    local n = tonumber(v)
    if not n or n ~= math.floor(n) then
      io.stderr:write(USAGE)
      io.stderr:write(string.format("fetch-events: error: argument %s: invalid int value: %q\n", name, v))
      os.exit(2)
    end
    return math.floor(n)
  end
  while i <= #argv do
    local a = argv[i]
    local name, inline_val = a, nil
    local eq = a:find("=", 1, true)
    if eq and a:sub(1, 2) == "--" then
      name, inline_val = a:sub(1, eq - 1), a:sub(eq + 1)
    end
    local function value()
      if inline_val ~= nil then return inline_val end
      return need_value(name)
    end
    if name == "-h" or name == "--help" then
      io.stdout:write(USAGE)
      os.exit(0)
    elseif name == "--config" then
      opts.config = value()
    elseif name == "--output" then
      opts.output = value()
    elseif name == "--badge-minutes" then
      opts.badge_minutes = as_int(name, value())
    elseif name == "--print" then
      opts.print_payload = true
    elseif name == "--now" then
      opts.now = as_int(name, value())
    elseif name == "--deadline" then
      opts.deadline = as_int(name, value())
    elseif name == "--no-rlimits" then
      opts.no_rlimits = true
    else
      io.stderr:write(USAGE)
      io.stderr:write(string.format("fetch-events: error: unrecognized arguments: %s\n", a))
      os.exit(2)
    end
    i = i + 1
  end
  return opts
end
M._parse_args = parse_args

local function apply_rlimits()
  local limits = {
    { "RLIMIT_CPU", 0, M.RLIMIT_CPU_SOFT, M.RLIMIT_CPU_HARD },
    { "RLIMIT_AS", 9, M.RLIMIT_AS_BYTES, M.RLIMIT_AS_BYTES },
    { "RLIMIT_FSIZE", 1, M.RLIMIT_FSIZE_BYTES, M.RLIMIT_FSIZE_BYTES },
    { "RLIMIT_NOFILE", 7, M.RLIMIT_NOFILE_COUNT, M.RLIMIT_NOFILE_COUNT },
  }
  for _, l in ipairs(limits) do
    local r = ffi.new("struct rlimit")
    r.rlim_cur = l[3]; r.rlim_max = l[4]
    if ffi.C.setrlimit(l[2], r) ~= 0 then
      warn(string.format("fetch-events: warning: failed to set %s: setrlimit failed", l[1]))
    end
  end
end

function M.main(argv)
  argv = argv or arg or {}
  local opts = parse_args(argv)
  if not opts.no_rlimits then apply_rlimits() end
  if opts.deadline and opts.deadline > 0 then
    ffi.C.signal(14, ffi.cast("void *", 0)) -- SIGALRM -> SIG_DFL
    ffi.C.alarm(opts.deadline)
  end
  local local_tz = get_local_timezone()
  local now_ts = opts.now
  if now_ts == nil then now_ts = math.floor(os.time()) end
  local now_dt = make_dt(now_ts, local_tz)
  local window_start = make_dt(now_ts - 86400, local_tz)
  local window_end = make_dt(now_ts + 30 * 86400, local_tz)
  local _ = now_dt
  local feeds = load_feeds(opts.config)
  local all_events = {}
  for _, feed in ipairs(feeds) do
    local ok, feed_events = pcall(M.fetch_feed, feed, window_start, window_end, local_tz)
    if ok then
      for _, ev in ipairs(feed_events) do all_events[#all_events + 1] = ev end
    else
      warn(string.format("fetch-events: feed worker failed: %s", tostring(feed_events)))
    end
  end
  -- stable sort by (startTs, summary)
  local decorated = {}
  for idx, ev in ipairs(all_events) do decorated[idx] = { idx = idx, ev = ev } end
  table.sort(decorated, function(a, b)
    if a.ev.startTs ~= b.ev.startTs then return a.ev.startTs < b.ev.startTs end
    local sa, sb = a.ev.summary or "", b.ev.summary or ""
    if sa ~= sb then return sa < sb end
    return a.idx < b.idx
  end)
  for idx, d in ipairs(decorated) do all_events[idx] = d.ev end
  if #all_events > M.MAX_EVENTS_TOTAL then
    warn(string.format(
      "fetch-events: total events (%d) exceeds MAX_EVENTS_TOTAL (%d), truncating",
      #all_events, M.MAX_EVENTS_TOTAL))
    while #all_events > M.MAX_EVENTS_TOTAL do all_events[#all_events] = nil end
  end
  local next_event = M.compute_next_event(all_events, now_ts, opts.badge_minutes)
  local payload_bytes = M.make_payload_bytes(now_ts, all_events, next_event)
  if opts.print_payload then
    io.stdout:write(payload_bytes)
    io.stdout:write("\n")
    return 0
  end
  local abs_output = abspath(expanduser(opts.output))
  local out_dir = dirname(abs_output)
  local out_name = basename(abs_output)
  local ok, err = pcall(write_private_file, out_dir, out_name, payload_bytes)
  if not ok then
    warn(string.format("fetch-events: error saving cache to %s: %s", opts.output, tostring(err)))
    return 1
  end
  return 0
end

local this_file = debug.getinfo(1, "S").source:match("^@(.*)$") or ""
if arg and arg[0] and this_file ~= ""
  and (arg[0] == this_file or arg[0]:match("fetch%-events%.lua$")) then
  os.exit(M.main(arg))
end

return M
