#!/usr/bin/lua5.5
-- Validate plugin manifests before the shell loads them.
--
-- As a command:
--     registry.lua validate <plugin-dir>   print the load record, or fail
--     registry.lua entries <plugins-dir>   print {id: entry file} for every
--                                        plugin there that validates
--
-- `entries` leaves a plugin that fails off the map and names it on stderr;
-- it never fails the shell for one bad plugin.

local _h = os.getenv("HOME") or ""; package.cpath = (_h ~= "" and (_h .. "/.local/lib/lua/5.5/?.so;") or "") .. "/usr/lib/lua/5.5/?.so;" .. package.cpath
local ffi = require("ffi")

ffi.cdef[[
typedef struct { uint64_t st_dev; uint64_t st_ino; uint64_t st_nlink;
  uint32_t st_mode; uint32_t st_uid; uint32_t st_gid; uint32_t st_pad0;
  uint64_t st_rdev; int64_t st_size; int64_t st_blksize; int64_t st_blocks;
  int64_t st_atime; uint64_t st_atime_nsec; int64_t st_mtime;
  uint64_t st_mtime_nsec; int64_t st_ctime; uint64_t st_ctime_nsec;
  int64_t st_reserved[3]; } TamRegStat;
typedef struct __dirstream TamRegDir;
typedef struct { uint64_t d_ino; uint64_t d_off; uint16_t d_reclen;
  uint8_t d_type; char d_name[256]; } TamRegDirent;
int stat(const char *path, TamRegStat *buf);
int lstat(const char *path, TamRegStat *buf);
char *realpath(const char *path, char *resolved_path);
void free(void *ptr);
TamRegDir *opendir(const char *name);
TamRegDirent *readdir(TamRegDir *dirp);
int closedir(TamRegDir *dirp);
unsigned int getpid(void);
]]
local C = ffi.C
local S_IFMT = 61440
local S_IFREG = 32768
local S_IFDIR = 16384
local S_IFLNK = 40960

local M = {}

local function reg_error(msg)
  error(msg, 0)
end

local function lstat_mode(path)
  local st = ffi.new("TamRegStat")
  if C.lstat(path, st) ~= 0 then return nil end
  return tonumber(st.st_mode)
end

local function stat_mode(path)
  local st = ffi.new("TamRegStat")
  if C.stat(path, st) ~= 0 then return nil end
  return tonumber(st.st_mode)
end

local function file_type(mode)
  return math.floor((mode % 65536) / 4096)
end

local function is_symlink(path)
  local mode = lstat_mode(path)
  return mode ~= nil and file_type(mode) == 10
end

local function lexists(path)
  return lstat_mode(path) ~= nil
end

local function is_file(path)
  local mode = stat_mode(path)
  return mode ~= nil and file_type(mode) == 8
end

local function is_dir(path)
  local mode = stat_mode(path)
  return mode ~= nil and file_type(mode) == 4
end

local function resolve_path(path)
  local resolved = C.realpath(path, nil)
  if resolved ~= nil then
    local s = ffi.string(resolved)
    C.free(resolved)
    return s
  end
  local absolute = path
  if path:sub(1, 1) ~= "/" then
    local cwd = io.popen("pwd"):read("*l")
    absolute = (cwd or ".") .. "/" .. path
  end
  local parts = {}
  for part in absolute:gmatch("[^/]+") do
    if part == ".." then
      if #parts > 0 then parts[#parts] = nil end
    elseif part ~= "." then
      parts[#parts + 1] = part
    end
  end
  return "/" .. table.concat(parts, "/")
end

local function basename(path)
  local clean = path:gsub("/+$", "")
  return clean:match("([^/]+)$") or clean
end

local function py_repr(s)
  local escaped = tostring(s):gsub("\\", "\\\\"):gsub("'", "\\'")
  return "'" .. escaped .. "'"
end

local function read_file(path)
  local f = io.open(path, "rb")
  if not f then return nil end
  local data = f:read("*a")
  f:close()
  return data
end

local function list_dir(path)
  local dir = C.opendir(path)
  if dir == nil then return nil end
  local names = {}
  while true do
    local ent = C.readdir(dir)
    if ent == nil then break end
    names[#names + 1] = ffi.string(ent.d_name)
  end
  C.closedir(dir)
  table.sort(names)
  return names
end

-- ------------------------------------------------------------------- JSON
local JSON_NULL = setmetatable({}, { __tostring = function() return "null" end })

local function utf8_encode(cp)
  if cp < 0x80 then return string.char(cp)
  elseif cp < 0x800 then return string.char(0xC0 + math.floor(cp / 0x40), 0x80 + (cp % 0x40))
  elseif cp < 0x10000 then
    return string.char(0xE0 + math.floor(cp / 0x1000), 0x80 + (math.floor(cp / 0x40) % 0x40),
      0x80 + (cp % 0x40))
  end
  return string.char(0xF0 + math.floor(cp / 0x40000), 0x80 + (math.floor(cp / 0x1000) % 0x40),
    0x80 + (math.floor(cp / 0x40) % 0x40), 0x80 + (cp % 0x40))
end

local function json_decode(s)
  local pos, len = 1, #s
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
      if c == '"' then pos = pos + 1 return table.concat(out)
      elseif c == "\\" then
        local e = s:sub(pos + 1, pos + 1)
        local simple = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b",
          f = "\f", n = "\n", r = "\r", t = "\t" }
        if simple[e] then out[#out + 1] = simple[e] pos = pos + 2
        elseif e == "u" then
          local hex = s:sub(pos + 2, pos + 5)
          if not hex:match("^%x%x%x%x$") then fail("bad \\u escape") end
          local cp = tonumber(hex, 16)
          pos = pos + 6
          if cp >= 0xD800 and cp <= 0xDBFF and s:sub(pos, pos + 1) == "\\u" then
            local lo = tonumber(s:sub(pos + 2, pos + 5), 16)
            if lo and lo >= 0xDC00 and lo <= 0xDFFF then
              cp = 0x10000 + (cp - 0xD800) * 0x400 + (lo - 0xDC00)
              pos = pos + 6
            end
          end
          out[#out + 1] = utf8_encode(cp)
        else fail("bad escape") end
      else out[#out + 1] = c pos = pos + 1 end
    end
    fail("unterminated string")
  end
  parse_value = function()
    ws()
    local c = s:sub(pos, pos)
    if c == "{" then
      pos = pos + 1
      local obj, order = {}, {}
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
        if obj[key] == nil then order[#order + 1] = key end
        obj[key] = parse_value()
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
    elseif c == '"' then return parse_string()
    elseif s:sub(pos, pos + 3) == "true" then pos = pos + 4 return true
    elseif s:sub(pos, pos + 4) == "false" then pos = pos + 5 return false
    elseif s:sub(pos, pos + 3) == "null" then pos = pos + 4 return JSON_NULL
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

local function is_array(v)
  if type(v) ~= "table" then return false end
  local mt = getmetatable(v)
  if mt and mt._json_array then return true end
  if mt and mt._json_object then return false end
  if next(v) == nil then return false end -- empty tables encode as objects
  local n = 0
  for k in pairs(v) do
    if type(k) ~= "number" then return false end
    n = math.max(n, k)
  end
  return n == #v
end

local function is_object(v)
  return type(v) == "table" and not is_array(v)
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
  if v ~= v or v == math.huge or v == -math.huge then error("non-finite JSON number", 0) end
  if v == math.floor(v) and math.abs(v) < 1e15 then
    return string.format("%.0f", v)
  end
  return tostring(v)
end

local function object_keys(v, sort_keys)
  local mt = getmetatable(v)
  if mt and mt._order and not sort_keys then return mt._order end
  local keys = {}
  for k in pairs(v) do keys[#keys + 1] = k end
  table.sort(keys)
  return keys
end

local json_encode
json_encode = function(v, sort_keys)
  if v == JSON_NULL then return "null" end
  local t = type(v)
  if t == "string" then return '"' .. json_escape(v) .. '"' end
  if t == "number" then return json_number(v) end
  if t == "boolean" then return v and "true" or "false" end
  if t == "table" then
    if is_array(v) then
      local parts = {}
      for i = 1, #v do parts[#parts + 1] = json_encode(v[i], sort_keys) end
      return "[" .. table.concat(parts, ", ") .. "]"
    end
    local parts = {}
    for _, k in ipairs(object_keys(v, sort_keys)) do
      parts[#parts + 1] = '"' .. json_escape(k) .. '": ' .. json_encode(v[k], sort_keys)
    end
    return "{" .. table.concat(parts, ", ") .. "}"
  end
  error("cannot JSON-encode " .. t, 0)
end

-- -------------------------------------------------------------- registry
local function contained_file(root, relative)
  if not relative or relative:sub(1, 1) == "/" or relative:find("\\", 1, true) then
    reg_error("entry point must be a relative path: " .. py_repr(relative))
  end
  local resolved_root = resolve_path(root)
  local parts = {}
  for part in relative:gmatch("[^/]*") do
    if part ~= "" and part ~= "." then parts[#parts + 1] = part end
  end
  if #parts == 0 then
    reg_error("entry point escapes the plugin root: " .. py_repr(relative))
  end
  for _, part in ipairs(parts) do
    if part == ".." then
      reg_error("entry point escapes the plugin root: " .. py_repr(relative))
    end
  end
  local current = resolved_root
  for _, part in ipairs(parts) do
    current = current .. "/" .. part
    if is_symlink(current) then
      reg_error("entry point contains a symlink: " .. relative)
    end
    if not lexists(current) then
      reg_error("entry point does not exist: " .. relative)
    end
  end
  if not is_file(current) then
    reg_error("entry point is not a file: " .. relative)
  end
  local resolved = resolve_path(current)
  if resolved ~= resolved_root and resolved:sub(1, #resolved_root + 1) ~= resolved_root .. "/" then
    reg_error("entry point resolves outside the plugin root: " .. relative)
  end
  return resolved
end

function M.validate_manifest(root, manifest, seen_ids)
  if not is_object(manifest) then
    reg_error("manifest must be an object")
  end
  if manifest.schemaVersion ~= 1 and manifest.schemaVersion ~= true then
    reg_error("schemaVersion must be 1")
  end
  local plugin_id = manifest.id
  if type(plugin_id) ~= "string" or plugin_id == "" or plugin_id:find("/", 1, true)
    or plugin_id == "." or plugin_id == ".." then
    reg_error("manifest id is missing or invalid")
  end
  local seen = seen_ids or {}
  if seen[plugin_id] then
    reg_error("duplicate plugin id: " .. plugin_id)
  end
  local kinds = manifest.kinds
  local has_bar = false
  if is_array(kinds) then
    for _, k in ipairs(kinds) do
      if k == "bar-widget" then has_bar = true end
    end
  end
  if not has_bar then
    reg_error("manifest must include bar-widget kind")
  end
  local points = manifest.entryPoints
  if not is_object(points) then
    reg_error("entryPoints must be an object")
  end
  local relative = points.barWidget
  if type(relative) ~= "string" then
    reg_error("entryPoints.barWidget must be a string")
  end
  local path = contained_file(root, relative)
  seen[plugin_id] = true
  local record = { id = plugin_id, root = resolve_path(root), entry = path }
  setmetatable(record, { _order = { "id", "root", "entry" } })
  return record
end

function M.load_manifest(path)
  local data = read_file(path)
  local decoded, err = nil, nil
  if data ~= nil then
    local ok, res = pcall(json_decode, data)
    if ok then decoded = res else err = res end
  else
    err = "unreadable"
  end
  if err ~= nil then
    reg_error("malformed manifest: " .. basename(path))
  end
  if not is_object(decoded) then
    reg_error("malformed manifest: not an object")
  end
  return decoded
end

function M.validate_directory(root, seen_ids)
  local manifest_path = root .. "/manifest.json"
  if not is_file(manifest_path) or is_symlink(manifest_path) then
    reg_error("manifest.json is missing")
  end
  return M.validate_manifest(root, M.load_manifest(manifest_path), seen_ids)
end

function M.validate_directories(roots)
  local seen = {}
  local records = {}
  for _, root in ipairs(roots) do
    records[#records + 1] = M.validate_directory(root, seen)
  end
  return records
end

function M.plugin_entries(plugins_dir)
  local entries, problems = {}, {}
  local seen = {}
  if not is_dir(plugins_dir) then
    return entries, { plugins_dir .. ": not a directory" }
  end
  for _, name in ipairs(list_dir(plugins_dir) or {}) do
    if name:sub(1, 1) ~= "." then
      local child = plugins_dir .. "/" .. name
      if is_dir(child) then
        local ok, res = pcall(M.validate_directory, child, seen)
        if not ok then
          problems[#problems + 1] = name .. ": " .. tostring(res)
        elseif res.id ~= name then
          seen[res.id] = nil
          problems[#problems + 1] = string.format("%s: manifest id %s is not the directory name",
            name, py_repr(res.id))
        else
          entries[res.id] = res.entry
        end
      end
    end
  end
  return entries, problems
end

function M.main(argv)
  argv = argv or {}
  if #argv ~= 2 or (argv[1] ~= "validate" and argv[1] ~= "entries") then
    io.stderr:write("usage: registry.py validate <plugin-dir> | entries <plugins-dir>\n")
    return 2
  end
  if argv[1] == "validate" then
    local ok, res = pcall(M.validate_directory, argv[2])
    if not ok then
      io.stderr:write("registry: " .. tostring(res) .. "\n")
      return 1
    end
    print(json_encode(res))
    return 0
  end
  local entries, problems = M.plugin_entries(argv[2])
  for _, problem in ipairs(problems) do
    io.stderr:write("registry: left off the bar: " .. problem .. "\n")
  end
  print(json_encode(entries, true))
  return 0
end

M._json_decode = json_decode
M._json_encode = json_encode
M._is_array = is_array
M._is_object = is_object
M._JSON_NULL = JSON_NULL

local function is_main_script()
  if not arg or not arg[0] then return false end
  local src = debug.getinfo(1, "S").source:sub(2)
  local function base(p) return p:match("([^/]+)$") or p end
  return base(arg[0]) == base(src)
end

if is_main_script() then
  os.exit(M.main(arg))
end

return M
