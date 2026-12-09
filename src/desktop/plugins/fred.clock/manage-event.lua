#!/usr/bin/luajit
-- manage-event.lua — Local calendar event manager for fred.clock.
-- Adds, deletes events in a local .ics and registers the feed in calendars.json.

local M = {}

local script_path = debug.getinfo(1, "S").source:match("^@(.*)$") or ""
local script_dir = script_path:match("^(.*)/[^/]*$") or "."
local fetch_path
if arg and arg[0] and arg[0]:match("manage%-event%.lua$") and script_dir ~= "." then
  fetch_path = script_dir .. "/fetch-events.lua"
else
  -- fall back to the sibling of this file as loaded
  fetch_path = script_dir .. "/fetch-events.lua"
end
local fetch = dofile(fetch_path)

local write_private_file = fetch.write_private_file
M.MAX_SUMMARY = fetch.MAX_SUMMARY
M.MAX_LOCATION = fetch.MAX_LOCATION
M.MAX_DESCRIPTION = fetch.MAX_DESCRIPTION
M.MAX_FEED_BYTES = fetch.MAX_FEED_BYTES
M._fetch = fetch

local function home_dir()
  return os.getenv("HOME") or "/root"
end
local function default_config_path()
  return (os.getenv("XDG_CONFIG_HOME") or (home_dir() .. "/.config"))
    .. "/tamlinux/clock/calendars.json"
end
local function default_ics_path()
  return (os.getenv("XDG_CONFIG_HOME") or (home_dir() .. "/.config"))
    .. "/tamlinux/clock/local.ics"
end
M.DEFAULT_CONFIG_PATH = default_config_path()
M.DEFAULT_ICS_PATH = default_ics_path()

local function shell_q(s)
  return "'" .. tostring(s):gsub("'", "'\\''") .. "'"
end

function M.get_local_tz_name()
  local pipe = io.popen("readlink -f /etc/localtime 2>/dev/null")
  if pipe then
    local real = pipe:read("*l"); pipe:close()
    if real then
      local name = real:match("zoneinfo/(.*)$")
      if name and name ~= "" then return name end
    end
  end
  local f = io.open("/etc/timezone", "r")
  if f then
    local name = f:read("*a"); f:close()
    if name then
      name = name:gsub("^%s+", ""):gsub("%s+$", "")
      if name ~= "" then return name end
    end
  end
  local z = os.date("%Z")
  if z and z ~= "" then return z end
  return "UTC"
end

function M.escape_ics_text(text)
  if not text or text == "" then return "" end
  text = text:gsub("\\", "\\\\")
  text = text:gsub(";", "\\;")
  text = text:gsub(",", "\\,")
  text = text:gsub("\r\n", "\\n"):gsub("\n", "\\n"):gsub("\r", "\\n")
  return text
end

local function abspath(p) return fetch._abspath(p) end
local function expanduser(p) return fetch._expanduser(p) end
local function dirname(p)
  local d = p:match("^(.*)/[^/]*$")
  if d == "" then return "/" end
  return d or "."
end
local function basename(p) return p:match("[^/]+$") or p end

-- normalize a path lexically (like os.path.normpath for absolute paths)
local function normpath(p)
  local absolute = p:sub(1, 1) == "/"
  local parts = {}
  for part in p:gmatch("[^/]+") do
    if part == ".." then
      if #parts > 0 and parts[#parts] ~= ".." then parts[#parts] = nil
      elseif not absolute then parts[#parts + 1] = part end
    elseif part ~= "." then
      parts[#parts + 1] = part
    end
  end
  local joined = table.concat(parts, "/")
  if absolute then return "/" .. joined end
  return joined == "" and "." or joined
end

function M.ensure_ics_exists(ics_path)
  local abs = abspath(expanduser(ics_path))
  local f = io.open(abs, "rb")
  local size = 0
  if f then
    f:seek("end")
    size = f:seek()
    f:close()
  end
  if not f or size == 0 then
    local content = "BEGIN:VCALENDAR\r\n"
      .. "VERSION:2.0\r\n"
      .. "PRODID:-//Fred//fred.clock Local Calendar//EN\r\n"
      .. "CALSCALE:GREGORIAN\r\n"
      .. "METHOD:PUBLISH\r\n"
      .. "X-WR-CALNAME:Local Calendar\r\n"
      .. "END:VCALENDAR\r\n"
    write_private_file(dirname(abs), basename(abs), content)
  end
end

function M.ensure_config_registered(config_path, ics_path, account, color)
  account = account or "Local"
  color = color or "#fbbc05"
  local abs_config = abspath(expanduser(config_path))
  local abs_ics = abspath(expanduser(ics_path))
  local feeds = fetch.make_array()
  local f = io.open(abs_config, "rb")
  if f then
    local raw = f:read(M.MAX_FEED_BYTES + 1) or ""
    f:close()
    if #raw <= M.MAX_FEED_BYTES then
      local ok, loaded = pcall(fetch.json_decode, raw)
      if ok and fetch.json_is_array(loaded) then
        feeds = loaded
      end
    end
  end
  local norm_ics = normpath(abs_ics)
  for _, feed in ipairs(feeds) do
    if fetch.json_is_object(feed) and feed.path then
      if normpath(expanduser(tostring(feed.path))) == norm_ics then
        return false
      end
    end
  end
  local entry = fetch.make_object()
  entry.account = account
  entry.name = "Local Calendar"
  entry.path = abs_ics
  entry.color = color
  entry.enabled = true
  feeds[#feeds + 1] = entry
  local data = fetch.json_encode(feeds)
  write_private_file(dirname(abs_config), basename(abs_config), data)
  return true
end

function M.read_capped_file(path)
  local abs = abspath(expanduser(path))
  local f = io.open(abs, "rb")
  if not f then return "" end
  f:seek("end")
  local size = f:seek()
  f:seek("set")
  if size and size > M.MAX_FEED_BYTES then
    f:close()
    error(string.format("File %s size (%d) exceeds MAX_FEED_BYTES (%d)",
      path, size, M.MAX_FEED_BYTES), 2)
  end
  local chunks, total = {}, 0
  while true do
    local chunk = f:read(65536)
    if not chunk then break end
    total = total + #chunk
    if total > M.MAX_FEED_BYTES then
      f:close()
      error(string.format("File %s exceeded MAX_FEED_BYTES (%d)", path, M.MAX_FEED_BYTES), 2)
    end
    chunks[#chunks + 1] = chunk
  end
  f:close()
  return table.concat(chunks)
end

local function uuid4()
  local f = assert(io.open("/dev/urandom", "rb"))
  local b = f:read(16); f:close()
  local bytes = {}
  for i = 1, 16 do bytes[i] = b:byte(i) end
  bytes[7] = (bytes[7] % 16) + 0x40
  bytes[9] = (bytes[9] % 64) + 0x80
  local hex = {}
  for i = 1, 16 do hex[i] = string.format("%02x", bytes[i]) end
  return table.concat(hex, "", 1, 4) .. "-" .. table.concat(hex, "", 5, 6)
    .. "-" .. table.concat(hex, "", 7, 8) .. "-" .. table.concat(hex, "", 9, 10)
    .. "-" .. table.concat(hex, "", 11, 16)
end

local function fmt_wall(epoch_utc)
  local w = fetch.fields_from_epoch(epoch_utc)
  return string.format("%04d%02d%02dT%02d%02d%02d", w.year, w.month, w.day, w.hour, w.min, w.sec)
end

function M.add_event(opts)
  local ics_path = opts.ics_path
  local date_str = opts.date_str
  local summary = opts.summary
  local all_day = opts.all_day or false
  local start_time = opts.start_time or "09:00"
  local end_time = opts.end_time or "10:00"
  local location = opts.location or ""
  local description = opts.description or ""
  local config_path = opts.config_path or M.DEFAULT_CONFIG_PATH
  local account = opts.account or "Local"
  local color = opts.color or "#fbbc05"

  M.ensure_ics_exists(ics_path)
  M.ensure_config_registered(config_path, ics_path, account, color)

  local abs_ics = abspath(expanduser(ics_path))
  local event_uid = uuid4() .. "@fred.clock"
  local now_utc = fmt_wall(os.time())

  local y, mo, d = date_str:match("^(%d+)-(%d+)-(%d+)$")
  y, mo, d = tonumber(y), tonumber(mo), tonumber(d)

  local lines = {
    "BEGIN:VEVENT",
    "UID:" .. event_uid,
    "DTSTAMP:" .. now_utc,
    "CREATED:" .. now_utc,
    "LAST-MODIFIED:" .. now_utc,
    "SUMMARY:" .. M.escape_ics_text(summary),
  }
  if location ~= "" then
    lines[#lines + 1] = "LOCATION:" .. M.escape_ics_text(location)
  end
  if description ~= "" then
    lines[#lines + 1] = "DESCRIPTION:" .. M.escape_ics_text(description)
  end

  if all_day then
    local dtstart_val = string.format("%04d%02d%02d", y, mo, d)
    local nw = fetch.fields_from_epoch(fetch.timegm(y, mo, d) + 86400)
    local dtend_val = string.format("%04d%02d%02d", nw.year, nw.month, nw.day)
    lines[#lines + 1] = "DTSTART;VALUE=DATE:" .. dtstart_val
    lines[#lines + 1] = "DTEND;VALUE=DATE:" .. dtend_val
  else
    local tz_name = M.get_local_tz_name()
    local sh, sm = start_time:match("^(%d+):(%d+)")
    local eh, em = end_time:match("^(%d+):(%d+)")
    local start_wall = fetch.timegm(y, mo, d, tonumber(sh), tonumber(sm), 0)
    local end_wall = fetch.timegm(y, mo, d, tonumber(eh), tonumber(em), 0)
    if end_wall <= start_wall then end_wall = start_wall + 3600 end
    lines[#lines + 1] = "DTSTART;TZID=" .. tz_name .. ":" .. fmt_wall(start_wall)
    lines[#lines + 1] = "DTEND;TZID=" .. tz_name .. ":" .. fmt_wall(end_wall)
  end
  lines[#lines + 1] = "STATUS:CONFIRMED"
  lines[#lines + 1] = "END:VEVENT"
  local vevent_block = table.concat(lines, "\r\n") .. "\r\n"

  local existing = M.read_capped_file(abs_ics)
  local updated
  local idx = existing:find("END:VCALENDAR", 1, true)
  if idx then
    -- rfind in Python: find the last occurrence
    local last = idx
    while true do
      local nxt = existing:find("END:VCALENDAR", last + 1, true)
      if not nxt then break end
      last = nxt
    end
    updated = existing:sub(1, last - 1) .. vevent_block .. existing:sub(last)
  else
    updated = existing .. "\r\n" .. vevent_block .. "END:VCALENDAR\r\n"
  end
  write_private_file(dirname(abs_ics), basename(abs_ics), updated)

  local result = fetch.make_object()
  result.status = "ok"
  result.uid = event_uid
  result.summary = summary
  result.date = date_str
  result.allDay = all_day
  result.startTime = all_day and fetch.JSON_NULL or start_time
  result.endTime = all_day and fetch.JSON_NULL or end_time
  result.location = location
  return result
end

function M.delete_event(ics_path, event_uid)
  local abs_ics = abspath(expanduser(ics_path))
  local f = io.open(abs_ics, "rb")
  if not f then return false end
  f:close()
  local content = M.read_capped_file(abs_ics)
  -- split keeping line endings
  local lines = {}
  local pos = 1
  while pos <= #content do
    local nl = content:find("\n", pos, true)
    if nl then
      lines[#lines + 1] = content:sub(pos, nl)
      pos = nl + 1
    else
      lines[#lines + 1] = content:sub(pos)
      break
    end
  end
  local function stripped(line)
    return (line:gsub("^%s+", ""):gsub("%s+$", ""))
  end
  local new_lines = {}
  local in_target = false
  local current_block = nil
  local found = false
  for _, line in ipairs(lines) do
    local s = stripped(line)
    if s == "BEGIN:VEVENT" then
      in_target = false
      current_block = { line }
    elseif current_block then
      current_block[#current_block + 1] = line
      if s:sub(1, 4) == "UID:" and stripped(s:sub(5)) == stripped(event_uid) then
        in_target = true
      elseif s == "END:VEVENT" then
        if in_target then
          found = true
        else
          for _, l in ipairs(current_block) do new_lines[#new_lines + 1] = l end
        end
        current_block = nil
        in_target = false
      end
    else
      new_lines[#new_lines + 1] = line
    end
  end
  if found then
    write_private_file(dirname(abs_ics), basename(abs_ics), table.concat(new_lines))
    return true
  end
  return false
end

-- ---------------------------------------------------------------- validation
local function py_repr(s)
  s = tostring(s)
  if not s:find("'", 1, true) and not s:find("\\", 1, true) then
    return "'" .. s .. "'"
  end
  return '"' .. s:gsub("\\", "\\\\"):gsub('"', '\\"') .. '"'
end

local function clean_error(e)
  local msg = tostring(e)
  return (msg:gsub("^[^:]*:%d+:%s*", ""))
end

-- Returns list of error strings (empty when valid).
function M.validate(args)
  local errors = {}
  local function add(msg) errors[#errors + 1] = msg end
  if args.command == "add" then
    local date = args.date or ""
    if not date:match("^%d%d%d%d%-%d%d%-%d%d$") then
      add(string.format("Invalid date format: %s, expected YYYY-MM-DD", py_repr(date)))
    else
      local y, mo, d = date:match("^(%d+)-(%d+)-(%d+)$")
      y, mo, d = tonumber(y), tonumber(mo), tonumber(d)
      if mo < 1 or mo > 12 then
        add(string.format("Invalid calendar date: %s (month must be in 1..12)", date))
      elseif not fetch.valid_date(y, mo, d) then
        add(string.format("Invalid calendar date: %s (day is out of range for month)", date))
      end
    end
    if not args.summary or args.summary:gsub("^%s+", ""):gsub("%s+$", "") == "" then
      add("Summary cannot be empty")
    elseif #args.summary > M.MAX_SUMMARY then
      add(string.format("Summary exceeds MAX_SUMMARY (%d chars)", M.MAX_SUMMARY))
    end
    if not args.all_day then
      for _, pair in ipairs({ { "start-time", args.start_time }, { "end-time", args.end_time } }) do
        local label, val = pair[1], pair[2] or ""
        if not val:match("^%d%d:%d%d$") then
          add(string.format("Invalid %s format: %s, expected HH:MM", label, py_repr(val)))
        else
          local h, mi = val:match("^(%d+):(%d+)$")
          h, mi = tonumber(h), tonumber(mi)
          if h < 0 or h > 23 or mi < 0 or mi > 59 then
            add(string.format("Invalid %s: %s out of range (00:00-23:59)", label, py_repr(val)))
          end
        end
      end
    end
    if #(args.location or "") > M.MAX_LOCATION then
      add(string.format("Location exceeds MAX_LOCATION (%d chars)", M.MAX_LOCATION))
    end
    if #(args.description or "") > M.MAX_DESCRIPTION then
      add(string.format("Description exceeds MAX_DESCRIPTION (%d chars)", M.MAX_DESCRIPTION))
    end
    local color = args.color or ""
    if not color:match("^#[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]$") then
      add(string.format("Invalid color format: %s, expected #RRGGBB", py_repr(color)))
    end
  elseif args.command == "delete" then
    local uid = args.uid or ""
    if not uid:match("^[A-Za-z0-9@._%-]+$") or #uid > 255 then
      add(string.format("Invalid UID format: %s", py_repr(uid)))
    end
  end
  return errors
end

-- ---------------------------------------------------------------- main
local USAGE_ADD = [[usage: manage-event.lua add [-h] --date DATE --summary SUMMARY
                               [--all-day] [--start-time START_TIME]
                               [--end-time END_TIME] [--location LOCATION]
                               [--description DESCRIPTION] [--ics ICS]
                               [--config CONFIG] [--account ACCOUNT]
                               [--color COLOR]
]]
local USAGE_DELETE = [[usage: manage-event.lua delete [-h] --uid UID [--ics ICS]
                               [--config CONFIG]
]]

local function arg_error(usage, msg)
  io.stderr:write(usage)
  io.stderr:write(msg .. "\n")
  os.exit(2)
end

local function parse_sub_args(argv, usage, spec)
  -- spec: map name -> {dest=, takes_value=bool, required=bool, default=}
  local out = {}
  for _, s in pairs(spec) do
    if s.default ~= nil then out[s.dest] = s.default end
    if s.flag_default ~= nil then out[s.dest] = s.flag_default end
  end
  local i = 1
  while i <= #argv do
    local a = argv[i]
    if a == "-h" or a == "--help" then
      io.stdout:write(usage)
      os.exit(0)
    end
    local name, inline = a, nil
    local eq = a:find("=", 1, true)
    if eq and a:sub(1, 2) == "--" then
      name, inline = a:sub(1, eq - 1), a:sub(eq + 1)
    end
    local entry = spec[name]
    if not entry then
      arg_error(usage, string.format("manage-event: error: unrecognized arguments: %s", a))
    end
    if entry.takes_value then
      local v = inline
      if v == nil then
        i = i + 1
        v = argv[i]
        if v == nil then
          arg_error(usage, string.format(
            "manage-event: error: argument %s: expected one argument", name))
        end
      end
      out[entry.dest] = v
    else
      out[entry.dest] = true
    end
    i = i + 1
  end
  for name, entry in pairs(spec) do
    if entry.required and out[entry.dest] == nil then
      arg_error(usage, string.format(
        "manage-event: error: the following arguments are required: %s", name))
    end
  end
  return out
end

local function compact_error(msg)
  return '{"status": "error", "error": ' .. fetch.json_escape(msg) .. "}"
end

function M.main(argv)
  argv = argv or arg or {}
  local command = argv[1]
  if command == nil then
    io.stderr:write("usage: manage-event.lua [-h] {add,delete} ...\n")
    io.stderr:write("manage-event: error: the following arguments are required: command\n")
    os.exit(2)
  end
  local rest = {}
  for i = 2, #argv do rest[#rest + 1] = argv[i] end
  local args
  if command == "add" then
    args = parse_sub_args(rest, USAGE_ADD, {
      ["--date"] = { dest = "date", takes_value = true, required = true },
      ["--summary"] = { dest = "summary", takes_value = true, required = true },
      ["--all-day"] = { dest = "all_day", takes_value = false, flag_default = false },
      ["--start-time"] = { dest = "start_time", takes_value = true, default = "09:00" },
      ["--end-time"] = { dest = "end_time", takes_value = true, default = "10:00" },
      ["--location"] = { dest = "location", takes_value = true, default = "" },
      ["--description"] = { dest = "description", takes_value = true, default = "" },
      ["--ics"] = { dest = "ics", takes_value = true, default = M.DEFAULT_ICS_PATH },
      ["--config"] = { dest = "config", takes_value = true, default = M.DEFAULT_CONFIG_PATH },
      ["--account"] = { dest = "account", takes_value = true, default = "Local" },
      ["--color"] = { dest = "color", takes_value = true, default = "#fbbc05" },
    })
  elseif command == "delete" then
    args = parse_sub_args(rest, USAGE_DELETE, {
      ["--uid"] = { dest = "uid", takes_value = true, required = true },
      ["--ics"] = { dest = "ics", takes_value = true, default = M.DEFAULT_ICS_PATH },
      ["--config"] = { dest = "config", takes_value = true, default = M.DEFAULT_CONFIG_PATH },
    })
  else
    io.stderr:write("usage: manage-event.lua [-h] {add,delete} ...\n")
    io.stderr:write(string.format(
      "manage-event: error: argument command: invalid choice: %q (choose from 'add', 'delete')\n",
      command))
    os.exit(2)
  end
  args.command = command

  local errors = M.validate(args)
  if #errors > 0 then
    print(compact_error(table.concat(errors, "; ")))
    os.exit(2)
  end

  local ok, result = pcall(function()
    if command == "add" then
      return M.add_event({
        ics_path = args.ics, date_str = args.date, summary = args.summary,
        all_day = args.all_day, start_time = args.start_time, end_time = args.end_time,
        location = args.location, description = args.description,
        config_path = args.config, account = args.account, color = args.color,
      })
    else
      return M.delete_event(args.ics, args.uid)
    end
  end)
  if not ok then
    print(compact_error(clean_error(result)))
    os.exit(1)
  end
  if command == "add" then
    local function scalar(v)
      if v == fetch.JSON_NULL or v == nil then return "null" end
      if type(v) == "boolean" then return v and "true" or "false" end
      return fetch.json_escape(tostring(v))
    end
    print('{"status": "ok", "uid": ' .. fetch.json_escape(result.uid)
      .. ', "summary": ' .. fetch.json_escape(result.summary)
      .. ', "date": ' .. fetch.json_escape(result.date)
      .. ', "allDay": ' .. (result.allDay and "true" or "false")
      .. ', "startTime": ' .. scalar(result.startTime)
      .. ', "endTime": ' .. scalar(result.endTime)
      .. ', "location": ' .. fetch.json_escape(result.location) .. "}")
  else
    print('{"status": "' .. (result and "ok" or "not_found")
      .. '", "uid": ' .. fetch.json_escape(args.uid) .. "}")
  end
  return 0
end

local this_file = debug.getinfo(1, "S").source:match("^@(.*)$") or ""
if arg and arg[0] and this_file ~= ""
  and (arg[0] == this_file or arg[0]:match("manage%-event%.lua$")) then
  os.exit(M.main(arg))
end

return M
