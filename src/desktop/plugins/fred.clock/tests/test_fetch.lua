local H = require("harness")
local source = debug.getinfo(1, "S").source:match("^@(.*)$") or "."
local tests_dir = source:match("^(.*)/[^/]*$") or "."
local plugin_dir = tests_dir:match("^(.*)/[^/]*$") or "."
local fixtures = tests_dir .. "/fixtures"
local FETCH = plugin_dir .. "/fetch-events.lua"
local LUAJIT = H.which("luajit") or "/usr/bin/luajit"
local T = H.suite("fred_clock_fetch")

local function epoch_for(wall)
  local r = H.run({ "/usr/bin/date", "-d", wall, "+%s" },
    { env = H.full_env({ TZ = "America/New_York" }) })
  assert(r.code == 0, "date failed: " .. r.err)
  return tonumber(r.out:match("%d+"))
end

local function run_fetch(tmp, feeds, now_wall, extra)
  local cfg = tmp .. "/calendars.json"
  local out = tmp .. "/events.json"
  H.write(cfg, H.json_encode(feeds))
  local argv = { LUAJIT, FETCH, "--config", cfg, "--output", out,
    "--now", tostring(epoch_for(now_wall)) }
  if extra then
    for _, a in ipairs(extra) do argv[#argv + 1] = a end
  end
  local r = H.run(argv, { env = H.full_env({ TZ = "America/New_York" }), timeout = 30 })
  return r, out
end

T("recurring and exdate", function()
  local tmp = H.tmpdir("clockfetch")
  local feeds = { {
    account = "Work", name = "Syncs",
    path = fixtures .. "/recurring.ics", color = "#34a853", enabled = true,
  } }
  local r, out = run_fetch(tmp, feeds, "2026-09-10 12:00:00")
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(H.read(out))
  local dates = {}
  for _, e in ipairs(data.events) do
    dates[e.start:sub(1, 10)] = true
    H.eq(e.summary, "Team Sync")
  end
  H.eq(dates["2026-09-08"], nil, "EXDATE 2026-09-08 must be skipped")
  H.ok(dates["2026-09-15"], "2026-09-15 present")
  H.ok(dates["2026-09-22"], "2026-09-22 present")
  H.eq(H.stat_mode(out), "600")
end)

T("all day events", function()
  local tmp = H.tmpdir("clockfetch")
  local feeds = { {
    account = "Events", name = "Hackathons",
    path = fixtures .. "/all_day.ics", color = "#ea4335", enabled = true,
  } }
  local r, out = run_fetch(tmp, feeds, "2026-09-14 12:00:00")
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(H.read(out))
  H.eq(#data.events, 1)
  H.eq(data.events[1].summary, "Hackathon Day")
  H.eq(data.events[1].allDay, true)
  H.eq(data.nextEvent, nil)
end)

T("malformed feed resilience", function()
  local tmp = H.tmpdir("clockfetch")
  local feeds = {
    { account = "Bad", name = "Broken Feed", path = fixtures .. "/malformed.ics", enabled = true },
    { account = "Good", name = "Good Feed", path = fixtures .. "/all_day.ics", enabled = true },
  }
  local r, out = run_fetch(tmp, feeds, "2026-09-14 12:00:00")
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(H.read(out))
  H.eq(#data.events, 1)
  H.eq(data.events[1].summary, "Hackathon Day")
end)

T("next event countdown", function()
  local tmp = H.tmpdir("clockfetch")
  local feeds = { {
    account = "Work", name = "Syncs",
    path = fixtures .. "/recurring.ics", color = "#34a853", enabled = true,
  } }
  local r, out = run_fetch(tmp, feeds, "2026-09-15 09:48:00")
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(H.read(out))
  H.not_nil(data.nextEvent)
  H.eq(data.nextEvent.summary, "Team Sync")
  H.eq(data.nextEvent.minutesUntil, 12)
  H.eq(data.nextEvent.badgeText, "Team Sync in 12m")

  local r2 = H.run({ LUAJIT, FETCH, "--config", tmp .. "/calendars.json",
    "--output", out, "--now", tostring(epoch_for("2026-09-15 10:10:00")) },
    { env = H.full_env({ TZ = "America/New_York" }), timeout = 30 })
  H.eq(r2.code, 0, r2.err)
  local prog = H.json_decode(H.read(out))
  H.eq(prog.nextEvent.inProgress, true)
  H.eq(prog.nextEvent.badgeText, "Team Sync now")
end)

T("dst crossing", function()
  local tmp = H.tmpdir("clockfetch")
  local feeds = { {
    account = "Work", name = "DST Meetings",
    path = fixtures .. "/dst.ics", color = "#34a853", enabled = true,
  } }
  local r, out = run_fetch(tmp, feeds, "2026-10-19 12:00:00")
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(H.read(out))
  H.eq(#data.events, 4)
  local starts = {}
  for _, e in ipairs(data.events) do
    H.eq(e.timeStr, "10:00 \226\128\147 11:00")
    starts[e.dateKey] = e.start
  end
  H.ok(starts["2026-10-27"]:sub(-6) == "-04:00", "Oct 27 EDT suffix: " .. starts["2026-10-27"])
  H.ok(starts["2026-11-03"]:sub(-6) == "-05:00", "Nov 03 EST suffix: " .. starts["2026-11-03"])
end)

T("multi feed three accounts", function()
  local tmp = H.tmpdir("clockfetch")
  local feeds = {
    { account = "Work", name = "Work Syncs", path = fixtures .. "/recurring.ics",
      color = "#34a853", enabled = true },
    { account = "Personal", name = "Personal Days", path = fixtures .. "/all_day.ics",
      color = "#4285f4", enabled = true },
    { account = "Community", name = "Community Events", path = fixtures .. "/dst.ics",
      color = "#ea4335", enabled = true },
  }
  local r, out = run_fetch(tmp, feeds, "2026-09-14 12:00:00")
  H.eq(r.code, 0, r.err)
  local data = H.json_decode(H.read(out))
  local accounts, colors = {}, {}
  for _, e in ipairs(data.events) do
    accounts[e.account] = true
    colors[e.color] = true
  end
  H.ok(accounts.Work and accounts.Personal, "Work and Personal present")
  local color_list = {}
  for c in pairs(colors) do color_list[#color_list + 1] = c end
  table.sort(color_list)
  H.eq(color_list, { "#34a853", "#4285f4" })
end)
