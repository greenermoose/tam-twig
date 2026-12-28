local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("clock-widget-headless")

local function read_opt(path)
    local f = io.open(path, "r")
    if not f then return nil end
    local text = f:read("*a")
    f:close()
    return text
end

local function stage_prefix(runtime)
    local plugin_src = D.command({ "realpath", "src/desktop/plugins/fred.clock" })
    local prefix = runtime .. "/prefix"
    local bin_dir = prefix .. "/bin"
    local plugin_dir = prefix .. "/share/tamlinux/plugins/fred.clock"
    local cwd = runtime .. "/cwd"
    D.checked({ "mkdir", "-p", bin_dir, plugin_dir, cwd })
    local staged = bin_dir .. "/tam-dock"
    D.checked({ "cp", binary, staged })
    D.checked({ "chmod", "+x", staged })
    local manage_src = D.command({ "realpath",
        D.lets() .. "/../src/plugins/fred.clock/manage-event.lua" })
    for _, source in ipairs({ plugin_src .. "/fetch-events.lua", manage_src }) do
        local script = source:match("[^/]+$")
        D.checked({ "cp", source, plugin_dir .. "/" .. script })
        D.checked({ "chmod", "+x", plugin_dir .. "/" .. script })
    end
    -- The calendar is an applet of tam-lets, which also has the event helper.
    D.checked({ "cp", D.lets() .. "/tam-lets", bin_dir .. "/tam-lets" })
    local recorder = D.command({ "realpath", here .. "/clock-recorder" })
    for _, helper in ipairs({ "tam-launch-journal", "tam-notification-send" }) do
        D.checked({ "ln", "-s", recorder, bin_dir .. "/" .. helper })
    end
    local menu_path = runtime .. "/menu.jsonc"
    P.write(menu_path, P.read("tests/menu.jsonc"))
    return staged, plugin_dir, menu_path, cwd
end

local function seed_feeds(config_home, cache_home)
    local clock_cfg = config_home .. "/tamlinux/clock"
    local clock_cache = cache_home .. "/tamlinux/clock"
    D.checked({ "mkdir", "-p", clock_cfg, clock_cache })
    D.checked({ "chmod", "700", clock_cfg, clock_cache })
    local today = os.date("%Y%m%d")
    local tomorrow = os.date("%Y%m%d", os.time() + 86400)
    local local_ics = clock_cfg .. "/local.ics"
    local work_ics = clock_cfg .. "/work.ics"
    P.write(local_ics, table.concat({
        "BEGIN:VCALENDAR",
        "VERSION:2.0",
        "PRODID:-//tam-dock//test//EN",
        "BEGIN:VEVENT",
        "UID:local-1@test",
        "DTSTAMP:" .. today .. "T000000Z",
        "DTSTART:" .. today .. "T150000",
        "DTEND:" .. today .. "T153000",
        "SUMMARY:Dentist",
        "LOCATION:Main Street",
        "END:VEVENT",
        "END:VCALENDAR",
        "",
    }, "\r\n"))
    P.write(work_ics, table.concat({
        "BEGIN:VCALENDAR",
        "VERSION:2.0",
        "PRODID:-//tam-dock//test//EN",
        "BEGIN:VEVENT",
        "UID:work-1@test",
        "DTSTAMP:" .. today .. "T000000Z",
        "DTSTART:" .. today .. "T100000",
        "DTEND:" .. today .. "T103000",
        "RRULE:FREQ=DAILY;COUNT=2",
        "SUMMARY:Team standup",
        "LOCATION:https://meet.example.com/abc-defg-hij",
        "END:VEVENT",
        "BEGIN:VEVENT",
        "UID:work-2@test",
        "DTSTAMP:" .. today .. "T000000Z",
        "DTSTART;VALUE=DATE:" .. tomorrow,
        "DTEND;VALUE=DATE:" .. os.date("%Y%m%d", os.time() + 2 * 86400),
        "SUMMARY:Release Day",
        "END:VEVENT",
        "END:VCALENDAR",
        "",
    }, "\r\n"))
    P.write(clock_cfg .. "/calendars.json", string.format([[
[
  {"account": "Local", "name": "Local Events", "path": "%s", "color": "#fbbc05", "enabled": true},
  {"account": "Work", "name": "Work", "path": "%s", "color": "#34a853", "enabled": true}
]
]], local_ics, work_ics))
    D.checked({ "chmod", "600", local_ics, work_ics, clock_cfg .. "/calendars.json" })
    return clock_cache .. "/events.json"
end

S.test("staged prefix stock layout, live fetch/local.ics reactivity, Overflow, and both edges", function()
    local pane = D.command({ "realpath", D.pane() })
    local stock = P.read("data/dock-layout.json")
    T.with_tempdir(function(runtime)
        local staged, plugin_dir, menu_path, cwd = stage_prefix(runtime)
        local bin_dir = staged:match("^(.*)/")
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })
        local real_home = os.getenv("HOME")
        if real_home and real_home ~= "" and P.run({ "test", "-d", real_home .. "/.local/lib/lua/5.5" }).code == 0 then
            D.checked({ "mkdir", "-p", env.HOME .. "/.local/lib/lua" })
            D.checked({ "ln", "-sfn", real_home .. "/.local/lib/lua/5.5", env.HOME .. "/.local/lib/lua/5.5" })
        end
        local events_json = seed_feeds(env.XDG_CONFIG_HOME, env.XDG_CACHE_HOME)
        local settings_path = shell_cfg .. "/settings.json"
        P.write(settings_path, '{"version":1,"entries":{"other.widget":{"kept":true}}}\n')

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        env.TAMLINUX_DOCK_ROW_LOG = runtime .. "/rows.log"
        P.write(env.TAMLINUX_BAR_LAYOUT, stock)

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "500x480@60", position = "1920x0", scale = 1.25 }
]], 2, function(henv, spawn)
            -- Deliberately unset TAMLINUX_PLUGINS_DIR and TAMLINUX_BIN so tam-dock
            -- resolves <prefix>/share/tamlinux/plugins/fred.clock and <prefix>/bin
            -- via /proc/self/exe without checkout fallback.
            henv.TAMLINUX_PLUGINS_DIR = nil
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_CLOCK_OFFLINE = nil
            henv.TAMLINUX_BAR_LAYOUT = env.TAMLINUX_BAR_LAYOUT
            henv.TAMLINUX_DOCK_ROW_LOG = env.TAMLINUX_DOCK_ROW_LOG
            henv.HOME = env.HOME
            henv.XDG_CONFIG_HOME = env.XDG_CONFIG_HOME
            henv.XDG_CACHE_HOME = env.XDG_CACHE_HOME
            henv.XDG_STATE_HOME = env.XDG_STATE_HOME
            henv.XDG_DATA_HOME = env.XDG_DATA_HOME
            local opts = { env = henv, clear_env = true, cwd = cwd, timeout = 10 }
            local function call(...)
                return D.command({ staged, ... }, opts)
            end
            local function pane_msg(...)
                return D.checked({ pane, "msg", "-S", henv.TAM_PANE_SOCKET, ... }, opts)
            end

            spawn({ "/bin/sh", "-c", 'cd "$1" && shift && exec "$@"', "sh",
                cwd, staged, "--menu", menu_path, "--menu-control" }, henv)
            T.ok(D.wait_until(function()
                return P.run({ staged, "menu", "ping" }, opts).code == 0
            end, 5), "staged tam-dock did not start")

            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "top"
            end, 5), "top-edge work areas did not appear")

            -- Verify staged fetch-events.lua ran automatically and wrote private events.json
            local cached = D.wait_until(function()
                local text = read_opt(events_json)
                if text and text:find("Team standup", 1, true) and text:find("Dentist", 1, true) then
                    return text
                end
            end, 8)
            T.ok(cached, "staged fetch-events.lua did not populate events.json")
            T.contains(cached, '"meetingUrl": "https://meet.example.com/abc-defg-hij"')
            T.contains(cached, '"isLocal": true')
            T.contains(cached, '"Release Day"')

            -- Add a local event via staged manage-event.lua and verify tam-dock refreshes cache
            local today_iso = os.date("%Y-%m-%d")
            local manage_lua = plugin_dir .. "/manage-event.lua"
            D.checked({ "/usr/bin/lua", manage_lua, "add",
                "--date=" .. today_iso,
                "--summary=Staged Review",
                "--start-time=16:00",
                "--end-time=16:30",
                "--location=Room 2" }, opts)
            local refreshed = D.wait_until(function()
                local text = read_opt(events_json)
                if text and text:find("Staged Review", 1, true) then return text end
            end, 8)
            T.ok(refreshed, "tam-dock did not refresh events.json after local.ics add")

            -- Delete the added local event by UID and verify tam-dock refreshes cache
            local uid = refreshed:match('"id":%s*"([^"]+)"[^}]*"summary":%s*"Staged Review"')
                or refreshed:match('"summary":%s*"Staged Review"[^}]*"id":%s*"([^"]+)"')
            T.ok(uid, "could not find UID for Staged Review in events.json")
            D.checked({ "/usr/bin/lua", manage_lua, "delete", "--uid=" .. uid }, opts)
            local removed = D.wait_until(function()
                local text = read_opt(events_json)
                if text and not text:find("Staged Review", 1, true) then return text end
            end, 8)
            T.ok(removed, "tam-dock did not refresh events.json after local.ics delete")

            -- Exercise panel routing and live settings.json updates on top edge
            T.eq(call("shell", "toggle", "fred.clock"), "ok")
            T.eq(call("shell", "hide", "fred.clock"), "ok")
            T.eq(call("shell", "summon", "fred.clock"), "ok")
            T.ok(D.wait_until(function()
                return P.run({ "pgrep", "-f", bin_dir .. "/tam-lets calendar" }).code == 0
            end, 5), "the calendar applet did not start")
            T.eq(call("shell", "hide", "fred.clock"), "ok")

            for _, body in ipairs({
                '{"version":1,"entries":{"other.widget":{"kept":true},"fred.clock":{"format":"HH:mm","formatAlt":"yyyy-MM-dd HH:mm","badgeMinutes":30,"weekStartDay":"sunday","birthYear":1980,"lifeExpectancy":90,"showYearBar":true,"showLifeBar":true,"showWeekNumbers":true}}}\n',
                '{"version":1,"entries":{"other.widget":{"kept":true},"fred.clock":{"format":"ddd d MMM HH:mm","badgeMinutes":0,"weekStartDay":"monday","showYearBar":false,"showLifeBar":false,"showWeekNumbers":false}}}\n',
            }) do
                P.write(settings_path, body)
                T.eq(call("shell", "toggle", "fred.clock"), "ok")
                T.eq(call("shell", "hide", "fred.clock"), "ok")
            end

            -- Verify narrow-output Overflow row choice logged
            local rows = D.wait_until(function()
                local text = read_opt(henv.TAMLINUX_DOCK_ROW_LOG)
                if text and text:find("HEADLESS-2", 1, true) then return text end
            end, 5)
            T.ok(rows, "narrow output did not log Overflow row choice")

            -- Switch to bottom edge and verify clock panel routing again
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "bottom"
            end, 5), "bottom-edge work areas did not appear")
            T.eq(call("shell", "toggle", "fred.clock"), "ok")
            T.eq(call("shell", "hide", "fred.clock"), "ok")
            T.eq(call("shell", "setBarPosition", "top"), "top")
        end)
    end)
end)

S.test("existing custom user layout and both bar edges", function()
    local pane = D.command({ "realpath", D.pane() })
    T.with_tempdir(function(runtime)
        local staged, _, menu_path, cwd = stage_prefix(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })
        local real_home = os.getenv("HOME")
        if real_home and real_home ~= "" and P.run({ "test", "-d", real_home .. "/.local/lib/lua/5.5" }).code == 0 then
            D.checked({ "mkdir", "-p", env.HOME .. "/.local/lib/lua" })
            D.checked({ "ln", "-sfn", real_home .. "/.local/lib/lua/5.5", env.HOME .. "/.local/lib/lua/5.5" })
        end
        local events_json = seed_feeds(env.XDG_CONFIG_HOME, env.XDG_CACHE_HOME)

        local layout_path = shell_cfg .. "/layout.json"
        P.write(layout_path, [[{
  "centerAnchor": "fred.clock",
  "position": "top",
  "layout": {
    "left": ["fred.workspaces"],
    "center": [{ "id": "fred.tamversion" }, { "id": "fred.clock" }],
    "right": ["tamlinux.network", "tamlinux.audio", "tamlinux.power"]
  }
}
]])
        P.write(shell_cfg .. "/settings.json",
            '{"version":1,"entries":{"other.widget":{"kept":true},"fred.clock":{"format":"HH:mm","weekStartDay":"sunday","badgeMinutes":45}}}\n')

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1280x720@60", position = "0x0", scale = 1.0 }
]], 1, function(henv, spawn)
            henv.TAMLINUX_PLUGINS_DIR = nil
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_CLOCK_OFFLINE = nil
            henv.TAMLINUX_BAR_LAYOUT = layout_path
            henv.HOME = env.HOME
            henv.XDG_CONFIG_HOME = env.XDG_CONFIG_HOME
            henv.XDG_CACHE_HOME = env.XDG_CACHE_HOME
            henv.XDG_STATE_HOME = env.XDG_STATE_HOME
            henv.XDG_DATA_HOME = env.XDG_DATA_HOME
            local opts = { env = henv, clear_env = true, cwd = cwd, timeout = 10 }
            local function call(...)
                return D.command({ staged, ... }, opts)
            end
            local function pane_msg(...)
                return D.checked({ pane, "msg", "-S", henv.TAM_PANE_SOCKET, ... }, opts)
            end

            spawn({ "/bin/sh", "-c", 'cd "$1" && shift && exec "$@"', "sh",
                cwd, staged, "--menu", menu_path, "--menu-control" }, henv)
            T.ok(D.wait_until(function()
                return P.run({ staged, "menu", "ping" }, opts).code == 0
            end, 5), "staged tam-dock did not start with user layout")

            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
            end, 5), "user layout top-edge work area did not appear")

            local cached = D.wait_until(function()
                local text = read_opt(events_json)
                if text and text:find("Dentist", 1, true) then return text end
            end, 8)
            T.ok(cached, "user layout did not trigger staged fetch-events.lua")
            P.sleep(1.2)

            T.eq(call("shell", "toggle", "fred.clock"), "ok")
            T.eq(call("shell", "hide", "fred.clock"), "ok")
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
            end, 5), "user layout bottom-edge work area did not appear")
            T.eq(call("shell", "toggle", "fred.clock"), "ok")
            T.eq(call("shell", "hide", "fred.clock"), "ok")
        end)
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
