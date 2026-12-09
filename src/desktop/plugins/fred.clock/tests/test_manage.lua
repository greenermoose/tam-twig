local H = require("harness")
local source = debug.getinfo(1, "S").source:match("^@(.*)$") or "."
local tests_dir = source:match("^(.*)/[^/]*$") or "."
local plugin_dir = tests_dir:match("^(.*)/[^/]*$") or "."
local MANAGE = plugin_dir .. "/manage-event.lua"
local LUAJIT = H.which("luajit") or "/usr/bin/luajit"
local T = H.suite("fred_clock_manage")

local function setup()
  local tmp = H.tmpdir("clockmanage")
  local ics = tmp .. "/local.ics"
  local cfg = tmp .. "/calendars.json"
  H.write(cfg, "[]")
  return tmp, ics, cfg
end

local function run_manage(args)
  local argv = { LUAJIT, MANAGE }
  for _, a in ipairs(args) do argv[#argv + 1] = a end
  return H.run(argv, { env = H.full_env({ TZ = "America/New_York" }), timeout = 30 })
end

T("add all day event", function()
  local _, ics, cfg = setup()
  local r = run_manage({ "add", "--date", "2026-09-20", "--summary", "Birthday Party",
    "--all-day", "--location", "City Park", "--ics", ics, "--config", cfg })
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(r.out)
  H.eq(data.status, "ok")
  H.eq(data.summary, "Birthday Party")
  H.eq(data.allDay, true)
  local content = H.read(ics)
  H.contains(content, "BEGIN:VCALENDAR")
  H.contains(content, "SUMMARY:Birthday Party")
  H.contains(content, "DTSTART;VALUE=DATE:20260920")
  H.contains(content, "DTEND;VALUE=DATE:20260921")
  H.contains(content, "LOCATION:City Park")
  H.contains(content, "END:VCALENDAR")
  local config = H.json_decode(H.read(cfg))
  H.eq(#config, 1)
  H.eq(config[1].account, "Local")
  H.eq(config[1].path, ics)
end)

T("add timed event", function()
  local _, ics, cfg = setup()
  local r = run_manage({ "add", "--date", "2026-09-21", "--summary", "Dentist Appointment",
    "--start-time", "14:30", "--end-time", "15:30", "--location", "Main St Dental",
    "--ics", ics, "--config", cfg })
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(r.out)
  H.eq(data.status, "ok")
  H.eq(data.allDay, false)
  local content = H.read(ics)
  H.contains(content, "SUMMARY:Dentist Appointment")
  H.contains(content, "20260921T143000")
  H.contains(content, "20260921T153000")
end)

T("delete event", function()
  local _, ics, cfg = setup()
  local function add(summary, date)
    local r = run_manage({ "add", "--date", date, "--summary", summary, "--all-day",
      "--ics", ics, "--config", cfg })
    H.eq(r.code, 0, r.err)
    return H.json_decode(r.out).uid
  end
  local uid1 = add("First Event", "2026-09-22")
  add("Second Event", "2026-09-23")
  local r = run_manage({ "delete", "--uid", uid1, "--ics", ics, "--config", cfg })
  H.eq(r.code, 0, r.err)
  H.eq(H.json_decode(r.out).status, "ok")
  local content = H.read(ics)
  H.not_contains(content, "First Event")
  H.contains(content, "Second Event")
end)
