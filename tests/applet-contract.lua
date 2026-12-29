-- applet-contract.lua DOCK
-- What people, shortcuts, menus and saved files rely on in the six applets
-- (P15). An applet that moves to tam-lets keeps every name here. Change this
-- list only on purpose, with a plan for what already uses the old name.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local dock = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("applet-contract")

-- names are quoted strings in the code that runs the applet: files, settings
-- and test switches.
local applets = {
    { id = "fred.weather", calls = { "refresh" },
        names = { "weather.json", "weather-cache.json", "fred.weather", "unit", "refreshMinutes",
            "TAMLINUX_WEATHER_OFFLINE", "tam-notification-send" } },
    { id = "fred.tides", calls = {},
        names = { "tides.json", "weather.json", "tides-cache.json", "fred.tides", "latitude", "longitude",
            "unit", "region", "TAMLINUX_TIDES_OFFLINE", "tam-notification-send" } },
    { id = "fred.agents", calls = { "refresh", "next" },
        names = { "usage", "refreshIntervalSec", "providers", "syncMode", "syncEnabled", "syncDir",
            "syncFileName", "syncDeviceId", "TAMLINUX_AGENTS_OFFLINE" } },
    { id = "fred.sysinfo", calls = { "refresh" },
        names = { "static_cache.json", "cpu_stat.json", "network-counters.json", "TAMLINUX_SYSINFO_OFFLINE" } },
    -- The clock opens the calendar and shares its event files.
    { id = "fred.clock", calls = {},
        names = { "events.json", "calendars.json", "local.ics", "fetch-events.lua", "manage-event.lua" } },
    { id = "fred.monitor", calls = {},
        names = { "TAMLINUX_MONITOR_OFFLINE" } },
}

local shortcuts = {
    { "Ctrl+F3", "tam-shell tamlinux-shell toggle fred.weather" },
    { "Ctrl+F4", "tam-shell tamlinux-shell toggle fred.clock" },
    { "Meta+Ctrl+d", "tam-shell tamlinux-shell toggle fred.monitor" },
}

S.test("files, settings, shortcuts and the stock layout keep their names", function()
    local source = {}
    for _, folder in ipairs({ "src", "../tam-lets/src" }) do
        for path in P.run({ "find", folder, "-maxdepth", "1", "-name", "*.[ch]" }).stdout:gmatch("[^\n]+") do
            source[#source + 1] = P.read(path)
        end
    end
    source = table.concat(source)
    local stock = P.read("data/dock-layout.json")
    for _, applet in ipairs(applets) do
        -- The gear's page has these two; the bar has the others.
        if applet.id ~= "fred.sysinfo" and applet.id ~= "fred.monitor" then T.contains(stock, '"' .. applet.id .. '"') end
        for _, name in ipairs(applet.names) do
            T.ok(source:find('"' .. name .. '"', 1, true), applet.id .. " no longer uses " .. name)
        end
    end
    local session = P.read("src/desktop/session/tam-pane.lua")
    for _, bind in ipairs(shortcuts) do
        T.contains(session, ('tp.bind("%s", tp.dsp.spawn("%s")'):format(bind[1], bind[2]))
    end
end)

S.test("tam-shell opens, closes and calls each applet", function()
    local lets = D.lets()
    T.with_tempdir(function(runtime)
        D.headless(runtime, "", 1, function(env, spawn)
            env.TAMLINUX_BIN = lets
            local left = {}
            for i, applet in ipairs(applets) do left[i] = '"' .. applet.id .. '"' end
            env.TAMLINUX_BAR_LAYOUT = runtime .. "/layout.json"
            local function layout(entries)
                P.write(env.TAMLINUX_BAR_LAYOUT, '{"position":"top","layout":{"left":[' .. entries .. "]}}")
            end
            layout(table.concat(left, ","))
            spawn({ dock, "--menu", here .. "/menu.jsonc", "--menu-control" })
            local opts = { env = env, clear_env = true, timeout = 10 }
            local function shell(...) return D.command({ dock, "shell", ... }, opts) end
            T.ok(D.wait_until(function()
                return P.run({ dock, "menu", "ping" }, opts).code == 0
            end, 5), "the dock did not start")
            for i, applet in ipairs(applets) do
                T.eq(shell("togglePanelAt", "left", tostring(i)), applet.id)
                T.eq(shell("hide", applet.id), "ok")
                -- tam-lets lists its calls once it is running.
                T.ok(D.wait_until(function() return shell("idle") == "ok" end, 5), "not settled")
                for _, call in ipairs(applet.calls) do
                    T.eq(shell("call", applet.id, call), "ok")
                end
                T.eq(shell("call", applet.id, "nonsense"), "unknown")
            end
            -- A panel opens without a bar item too.
            layout('"fred.workspaces"')
            T.eq(shell("reload"), "ok")
            for _, applet in ipairs(applets) do
                T.eq(shell("toggle", applet.id), "ok")
                T.eq(shell("toggle", applet.id), "ok")
                T.eq(shell("summon", applet.id), "ok")
                T.eq(shell("hide", applet.id), "ok")
            end
        end)
    end)
end)

os.exit(S.run() and 0 or 1)
