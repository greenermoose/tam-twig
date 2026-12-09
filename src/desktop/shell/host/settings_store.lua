-- Settings document for the clock proof host.
-- Errors raise error("SettingsError: ...") so pcall callers can match them.

local ffi = require("ffi")

ffi.cdef[[
typedef struct { uint64_t st_dev; uint64_t st_ino; uint64_t st_nlink;
  uint32_t st_mode; uint32_t st_uid; uint32_t st_gid; uint32_t st_pad0;
  uint64_t st_rdev; int64_t st_size; int64_t st_blksize; int64_t st_blocks;
  int64_t st_atime; uint64_t st_atime_nsec; int64_t st_mtime;
  uint64_t st_mtime_nsec; int64_t st_ctime; uint64_t st_ctime_nsec;
  int64_t st_reserved[3]; } TamRegStat;
int stat(const char *path, TamRegStat *buf);
int lstat(const char *path, TamRegStat *buf);
unsigned int getuid(void);
int mkstemp(char *template);
int fchmod(int fd, unsigned int mode);
int chmod(const char *path, unsigned int mode);
long write(int fd, const void *buf, unsigned long count);
int fsync(int fd);
int close(int fd);
int unlink(const char *path);
char *strerror(int errnum);
]]
local C = ffi.C

local M = {}
M.MAX_STRING = 512

local function settings_error(msg)
  error("SettingsError: " .. msg, 0)
end

-- JSON helpers come from the sibling registry module, installed beside
-- this file; fall back to a plain require when loaded by module name.
local function load_json()
  local src = debug.getinfo(1, "S").source
  if src and src:sub(1, 1) == "@" then
    local sibling = src:sub(2):match("^(.*)/[^/]*$")
    if sibling then
      local ok, reg = pcall(dofile, sibling .. "/registry.lua")
      if ok and type(reg) == "table" and reg._json_decode then return reg end
    end
  end
  return require("registry")
end
local reg = load_json()
local json_decode = reg._json_decode
local is_array = reg._is_array
local is_object = reg._is_object
local JSON_NULL = reg._JSON_NULL

local function stat_of(path, follow)
  local st = ffi.new("TamRegStat")
  local rc = follow and C.stat(path, st) or C.lstat(path, st)
  if rc ~= 0 then return nil end
  return {
    mode = tonumber(st.st_mode),
    uid = tonumber(st.st_uid),
    size = tonumber(st.st_size),
  }
end

local function file_type(mode)
  return math.floor((mode % 65536) / 4096)
end

-- allowed_ids may be a set map ({id=true}) or an array list of ids.
local function allowed_set(allowed_ids)
  local set = {}
  if type(allowed_ids) ~= "table" then return set end
  if is_array(allowed_ids) then
    for _, id in ipairs(allowed_ids) do set[id] = true end
  else
    for k, v in pairs(allowed_ids) do
      if v then set[k] = true end
    end
  end
  return set
end

local function json_escape(s)
  return (tostring(s):gsub('[%z\1-\31\\"]', function(c)
    if c == '"' then return '\\"'
    elseif c == "\\" then return "\\\\"
    elseif c == "\n" then return "\\n"
    elseif c == "\t" then return "\\t"
    elseif c == "\r" then return "\\r"
    elseif c == "\b" then return "\\b"
    elseif c == "\f" then return "\\f"
    else return string.format("\\u%04x", c:byte()) end
  end))
end

local function json_number(v)
  if v == math.floor(v) and math.abs(v) < 1e15 then
    return string.format("%.0f", v)
  end
  return tostring(v)
end

-- Match Python json.dumps(value, indent=2): 2-space indent, ": " separators.
local function encode_indent(v, indent, out)
  indent = indent or 0
  out = out or {}
  local pad = string.rep("  ", indent)
  local inner = string.rep("  ", indent + 1)
  if v == JSON_NULL then
    out[#out + 1] = "null"
  elseif type(v) == "string" then
    out[#out + 1] = '"' .. json_escape(v) .. '"'
  elseif type(v) == "number" then
    out[#out + 1] = json_number(v)
  elseif type(v) == "boolean" then
    out[#out + 1] = v and "true" or "false"
  elseif type(v) == "table" and is_array(v) then
    if #v == 0 then
      out[#out + 1] = "[]"
    else
      out[#out + 1] = "[\n"
      for i, item in ipairs(v) do
        out[#out + 1] = inner
        encode_indent(item, indent + 1, out)
        if i < #v then out[#out + 1] = "," end
        out[#out + 1] = "\n"
      end
      out[#out + 1] = pad .. "]"
    end
  elseif type(v) == "table" then
    local mt = getmetatable(v)
    local keys = (mt and mt._order) or {}
    if not (mt and mt._order) then
      for k in pairs(v) do keys[#keys + 1] = k end
      table.sort(keys)
    end
    if #keys == 0 then
      out[#out + 1] = "{}"
    else
      out[#out + 1] = "{\n"
      for i, k in ipairs(keys) do
        if v[k] ~= nil then
          out[#out + 1] = inner .. '"' .. json_escape(k) .. '": '
          encode_indent(v[k], indent + 1, out)
          if i < #keys then out[#out + 1] = "," end
          out[#out + 1] = "\n"
        end
      end
      out[#out + 1] = pad .. "}"
    end
  else
    error("cannot JSON-encode " .. type(v), 0)
  end
  return out
end

function M.validate_document(document, allowed_ids)
  if not is_object(document) or (document.version ~= 1 and document.version ~= true) then
    settings_error("settings version must be 1")
  end
  local entries = document.entries
  if not is_object(entries) then
    settings_error("settings entries must be an object")
  end
  local allowed = allowed_set(allowed_ids)
  local clean_entries = {}
  -- Preserve document key order when the decoder recorded it.
  local mt = getmetatable(entries)
  local ids = (mt and mt._order) or {}
  if not (mt and mt._order) then
    for k in pairs(entries) do ids[#ids + 1] = k end
    table.sort(ids)
  end
  for _, plugin_id in ipairs(ids) do
    local entry = entries[plugin_id]
    if not allowed[plugin_id] then
      settings_error("unknown plugin id: " .. tostring(plugin_id))
    end
    if not is_object(entry) or entry.id ~= plugin_id then
      settings_error("entry id does not match " .. tostring(plugin_id))
    end
    local clean = { id = plugin_id }
    local order = { "id" }
    local emt = getmetatable(entry)
    local keys = (emt and emt._order) or {}
    if not (emt and emt._order) then
      for k in pairs(entry) do keys[#keys + 1] = k end
      table.sort(keys)
    end
    for _, key in ipairs(keys) do
      if key ~= "id" then
        local value = entry[key]
        local tv = type(value)
        if tv ~= "string" and tv ~= "number" and tv ~= "boolean" then
          settings_error("unsupported setting type for " .. tostring(key))
        end
        if tv == "string" and #value > M.MAX_STRING then
          settings_error("setting " .. tostring(key) .. " is too long")
        end
        if tv == "number" and value ~= value then
          settings_error("setting " .. tostring(key) .. " is not finite")
        end
        clean[key] = value
        order[#order + 1] = key
      end
    end
    setmetatable(clean, { _order = order })
    clean_entries[plugin_id] = clean
  end
  local result = { version = 1, entries = clean_entries }
  setmetatable(result, { _order = { "version", "entries" } })
  setmetatable(clean_entries, { _order = ids })
  return result
end

function M.write_settings(directory, document, allowed_ids)
  local cleaned = M.validate_document(document, allowed_ids)
  local dir_stat = stat_of(directory, false)
  if dir_stat and file_type(dir_stat.mode) == 10 then
    settings_error("settings directory is not a real directory")
  end
  local follow_stat = stat_of(directory, true)
  if not follow_stat or file_type(follow_stat.mode) ~= 4 then
    settings_error("settings directory is not a real directory")
  end
  if follow_stat.uid ~= tonumber(C.getuid()) or (follow_stat.mode % 64) ~= 0 then
    settings_error("settings directory must be private to the current user")
  end
  local payload = table.concat(encode_indent(cleaned)) .. "\n"
  local tmpl_str = directory .. "/.settings.XXXXXX"
  local tmpl = ffi.new("char[?]", #tmpl_str + 1, tmpl_str)
  local fd = C.mkstemp(tmpl)
  if fd < 0 then
    local e = ffi.errno()
    error(ffi.string(C.strerror(e)), 0)
  end
  local temporary = ffi.string(tmpl)
  local ok, err = pcall(function()
    if C.fchmod(fd, 384) ~= 0 then
      local e = ffi.errno()
      error(ffi.string(C.strerror(e)), 0)
    end
    local ptr = ffi.cast("const char *", payload)
    local off = 0
    while off < #payload do
      local n = tonumber(C.write(fd, ptr + off, #payload - off))
      if n <= 0 then
        local e = ffi.errno()
        error(ffi.string(C.strerror(e)), 0)
      end
      off = off + n
    end
    if C.fsync(fd) ~= 0 then
      local e = ffi.errno()
      error(ffi.string(C.strerror(e)), 0)
    end
  end)
  if not ok then
    C.close(fd)
    C.unlink(temporary)
    error(err, 0)
  end
  C.close(fd)
  local destination = directory .. "/settings.json"
  if not os.rename(temporary, destination) then
    C.unlink(temporary)
    error("cannot replace settings file: " .. destination, 0)
  end
  C.chmod(destination, 384)
  return destination
end

function M.read_settings(path, allowed_ids)
  local link_stat = stat_of(path, false)
  if link_stat and file_type(link_stat.mode) == 10 then
    settings_error("settings file is missing")
  end
  local st = stat_of(path, true)
  if not st or file_type(st.mode) ~= 8 then
    settings_error("settings file is missing")
  end
  local parent = path:match("^(.*)/[^/]+$") or "."
  if parent == "" then parent = "/" end
  local parent_stat = stat_of(parent, true)
  local uid = tonumber(C.getuid())
  local private_dir = parent_stat ~= nil and parent_stat.uid == uid
    and (parent_stat.mode % 64) == 0
  local private_file = st.uid == uid and (st.mode % 64) == 0
  if file_type(st.mode) ~= 8 or st.uid ~= uid or not (private_dir or private_file) then
    settings_error("settings file is not a private regular file")
  end
  if st.size > 64 * 1024 then
    settings_error("settings file is too large")
  end
  local f = io.open(path, "rb")
  local data = f and f:read("*a") or nil
  if f then f:close() end
  local ok, document = false, nil
  if data ~= nil then
    ok, document = pcall(json_decode, data)
  end
  if not ok then
    settings_error("settings file is malformed")
  end
  return M.validate_document(document, allowed_ids)
end

return M
