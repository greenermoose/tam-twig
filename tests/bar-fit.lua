-- What the dock shows at each width, and that the gear's page has the rest.
-- usage: bar-fit.lua DOCK [WIDTHxHEIGHT ...]
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local dock = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("bar-fit")

local STOCK = P.read(here .. "/../data/dock-layout.json")
local NEVER_LEAVES = { "workspaces", "go", "clock", "version", "system" }
local CONTROLS = { "About this computer", "Network", "Bluetooth", "Sound", "Display",
    "Battery", "Keyboard", "Notifications", "Tray icons" }
local WIDGETS = { "weather", "tides", "agents", "sysinfo", "network", "bluetooth", "audio",
    "display", "tray", "power" }

local function change(path, from, to)
    local text = P.read(path)
    local a, b = text:find(from, 1, true)
    T.ok(a, path .. " has no " .. from)
    P.write(path, text:sub(1, a - 1) .. to .. text:sub(b + 1))
end

-- opts: size, edge, layout, lets (false: no applets), fixture (runtime)
local function with_dock(opts, fn)
    D.pane()
    T.with_tempdir(function(runtime)
        D.headless(runtime, ([[
tp.monitor{ output = "HEADLESS-1", mode = "%s@60", position = "0x0", scale = 1.0 }
]]):format(opts.size), 1, function(env, spawn)
            env.XDG_CONFIG_HOME, env.XDG_CACHE_HOME, env.XDG_STATE_HOME = runtime, runtime, runtime
            env.XDG_DATA_HOME = runtime
            for _, name in ipairs(WIDGETS) do
                D.checked({ here .. "/" .. name .. "-fixture", runtime })
                env["TAMLINUX_" .. name:upper() .. "_OFFLINE"] = "1"
                local fixture = runtime .. "/" .. name .. "-fixture.json"
                if P.run({ "test", "-f", fixture }).code == 0 then
                    env["TAMLINUX_" .. name:upper() .. "_FIXTURE"] = fixture
                end
            end
            if opts.fixture then opts.fixture(runtime) end
            env.PATH = "/usr/bin:/bin"
            env.TAMLINUX_VERSION = "0.9.3"
            -- A relative folder finds no program, whatever is installed here.
            env.TAMLINUX_BIN = opts.lets == false and "none" or D.command({ "realpath", D.lets() })
            env.TAMLINUX_BAR_LAYOUT = runtime .. "/layout.json"
            env.TAM_DOCK_COMPONENTS = opts.components
            P.write(env.TAMLINUX_BAR_LAYOUT, ((opts.layout or STOCK):gsub("^{",
                '{ "position": "' .. (opts.edge or "top") .. '",')))
            spawn({ dock, "--menu", here .. "/menu.jsonc", "--menu-control" })
            local run = { env = env, clear_env = true, timeout = 5 }
            local h = {}
            function h.shell(...)
                return (P.run({ dock, "shell", ... }, run).stdout:gsub("%s+$", ""))
            end
            function h.wait(what, check)
                T.ok(D.wait_until(check, 8), what .. ": " .. h.shell("barItems"))
            end
            function h.has(item)
                return (h.shell("barItems") .. " "):find(" " .. item .. " ", 1, true) ~= nil
            end
            function h.page()
                T.eq(h.shell("toggle", "tamlinux.system"), "ok")
                h.wait("no page", function() return h.shell("systemItems") ~= "" end)
                return ", " .. h.shell("systemItems") .. ", "
            end
            h.wait("the dock did not start", function()
                return h.shell("idle") == "ok" and h.has("system")
            end)
            fn(h, runtime)
        end, { wayland = false })
    end)
end

local sizes = { table.unpack(arg, 2) } -- none: what does not depend on the width
for _, size in ipairs(sizes) do
    local width = tonumber(size:match("^%d+"))
    for _, edge in ipairs({ "top", "bottom" }) do
        S.test(size .. " " .. edge .. ": the five stay, and what leaves is on the gear's page", function()
            with_dock({ size = size, edge = edge }, function(h)
                local applets = { Weather = "fred.weather", Tides = "fred.tides", Agents = "fred.agents" }
                if width >= 1280 then
                    for _, id in pairs(applets) do
                        h.wait("no " .. id, function() return h.has(id) end)
                    end
                else
                    h.wait("tides stayed", function() return not h.has("fred.tides") end)
                end
                for _, item in ipairs(NEVER_LEAVES) do
                    T.ok(h.has(item), item .. " left: " .. h.shell("barItems"))
                end
                T.ok(h.shell("barItems"):find(" version system$"), "they end the bar: " .. h.shell("barItems"))
                local page = h.page()
                h.wait("the gear is not marked", function() return h.shell("selected") == "HEADLESS-1=system" end)
                for _, name in ipairs(CONTROLS) do T.contains(page, ", " .. name .. ", ") end
                T.ok(page:find("^, About this computer, ") ~= nil, "About this computer must be first in" .. page)
                T.ok(page:find("^, About this computer, System information, ") ~= nil,
                    "System information follows About this computer in" .. page)
                for name, id in pairs(applets) do
                    T.eq(page:find(", " .. name .. ", ", 1, true) ~= nil, not h.has(id), name .. " in" .. page)
                end
                for _, name in ipairs(CONTROLS) do
                    T.eq(h.shell("systemPick", name), "page", name)
                    T.eq(h.shell("selected"), "HEADLESS-1=system", name)
                end
                T.eq(h.shell("systemPick", "System information"), "applet")
                T.eq(h.shell("selected"), "HEADLESS-1=system")
            end)
        end)
    end
end

-- The rest does not depend on the width.
if not arg[2] then
    S.test("pinned programs leave before the weather, and the gear's page has them", function()
        with_dock({ size = "880x600", layout = [[{ "centerAnchor": "fred.clock", "layout": {
            "left": ["fred.workspaces"], "center": ["fred.clock", "fred.weather"],
            "right": ["app:one.desktop", "app:two.desktop", "tamlinux.network", "fred.tamversion"] } }]],
            fixture = function(runtime)
                D.checked({ "mkdir", "-p", runtime .. "/applications" })
                for _, name in ipairs({ "one", "two" }) do
                    P.write(runtime .. "/applications/" .. name .. ".desktop",
                        "[Desktop Entry]\nType=Application\nExec=true\nName=Program " .. name .. "\n")
                end
            end }, function(h)
            h.wait("no weather", function() return h.has("fred.weather") end)
            T.ok(not h.has("network") and not h.has("app:two.desktop"), h.shell("barItems"))
            local page = h.page()
            T.contains(page, ", Program two, ")
            T.eq(page:find("Program one", 1, true) ~= nil, not h.has("app:one.desktop"))
            T.eq(page:find("Weather", 1, true), nil)
        end)
    end)

    S.test("attention icons show left of agents only while needed", function()
        with_dock({ size = "1280x720", fixture = function(runtime)
            change(runtime .. "/network-fixture.json", '"kind": "wifi"', '"kind": "disconnected"')
        end }, function(h)
            h.wait("no sign of the lost network", function() return h.has("network") and h.has("fred.agents") end)
            T.ok(not h.has("audio"), "the sound is on")
            local items = h.shell("barItems")
            T.ok(items:find(" network fred%.agents "), items)
            T.ok(items:find(" version system$"), items)
        end)
        with_dock({ size = "1280x720" }, function(h)
            h.wait("no fred.agents", function() return h.has("fred.agents") end)
            T.ok(not h.has("network") and not h.has("audio") and not h.has("power") and not h.has("notifications"),
                h.shell("barItems"))
            T.eq(h.shell("summon", "tamlinux.notifications"), "ok")
            h.wait("no notifications icon", function() return h.has("notifications") end)
            local items = h.shell("barItems")
            T.ok(items:find(" notifications fred%.agents "), items)
            T.ok(items:find(" version system$"), items)
            T.eq(h.shell("hide", "tamlinux.notifications"), "ok")
            h.wait("notifications stayed", function() return not h.has("notifications") end)
        end)
    end)

    S.test("a layout that names the network keeps it, and the gear still ends the bar", function()
        with_dock({ size = "1280x720", layout = [[{ "layout": { "left": ["fred.workspaces"],
            "center": ["fred.clock"], "right": ["tamlinux.network", "fred.tamversion"] } }]] }, function(h)
            T.ok(h.shell("barItems"):find(" network version system$"), h.shell("barItems"))
            T.eq(h.shell("summon", "tamlinux.audio"), "ok")
            h.wait("the gear stands in for the sound", function()
                return h.shell("selected") == "HEADLESS-1=audio" or h.shell("selected") == "HEADLESS-1=system"
            end)
        end)
    end)

    S.test("without tam-lets the bar and the gear's page still work", function()
        with_dock({ size = "1280x720", lets = false }, function(h)
            for _, item in ipairs(NEVER_LEAVES) do T.ok(h.has(item), h.shell("barItems")) end
            T.ok(not h.has("fred.weather"))
            local page = h.page()
            T.contains(page, ", Network, ")
            T.contains(page, ", About this computer, ")
            T.ok(page:find("^, About this computer, ") ~= nil, "About this computer must be first in" .. page)
            T.eq(page:find("System information", 1, true), nil)
            T.eq(h.shell("systemPick", "Display"), "page")
            T.eq(h.shell("systemPick", "About this computer"), "page")
            -- Find input filters by section name and keywords, and clears cleanly.
            T.eq(h.shell("systemFilter", "volume"), "Sound")
            T.eq(h.shell("systemFilter", "wifi"), "Network")
            T.eq(h.shell("systemFilter", "hostname"), "About this computer")
            T.eq(h.shell("systemFilter", "zzz-no-match"), "")
            T.contains(", " .. h.shell("systemFilter") .. ", ", ", About this computer, ")
        end)
    end)

    S.test("the version shows the components, or the notes for want of a list", function()
        local list = [[{ "version": "0.9.3", "components": [
            { "name": "Tamlinux", "version": "0.9.3", "about": "", "changed": false, "more": false },
            { "name": "tam-pane", "version": "0.9.24", "about": "The desktop.", "changed": true,
              "more": false, "notes": [{ "release": "0.9.3", "version": "0.9.24", "text": "Faster." }] },
            { "name": "libtam", "version": "0.57.0", "about": "Shared library.", "changed": false, "more": false },
            { "name": "tam knowledge", "version": "0.191.3", "changed": true },
            { "name": "tam-clam", "version": "0.5.3", "about": "", "changed": false, "more": false },
            { "name": "tam-view", "version": "0.4.24", "about": "", "changed": false, "more": true },
            { "name": "tam-lets", "version": "0.4.4", "about": "", "changed": false, "more": true }] }]]
        T.with_tempdir(function(dir)
            P.write(dir .. "/components.json", list)
            with_dock({ size = "1280x720", components = dir .. "/components.json" }, function(h)
                T.eq(h.shell("toggle", "fred.tamversion"), "ok")
                h.wait("no components", function() return h.shell("versionPick", "0") == "Tamlinux 0.9.3" end)
                T.eq(h.shell("versionPick", "1"), "User Guide 0.191.3")
                -- System Software sorted alphabetically: libtam, tam-clam, tam-pane
                T.eq(h.shell("versionPick", "2"), "libtam 0.57.0")
                T.eq(h.shell("versionPick", "3"), "tam-clam 0.5.3")
                T.eq(h.shell("versionPick", "4"), "tam-pane 0.9.24")
                -- Applications listed individually and sorted alphabetically: tam-lets before tam-view
                T.eq(h.shell("versionPick", "5"), "tam-lets 0.4.4")
                T.eq(h.shell("versionPick", "6"), "tam-view 0.4.24")
                T.eq(h.shell("versionPick", "9"), "")
            end)
            with_dock({ size = "1280x720", components = dir .. "/none.json" }, function(h)
                T.eq(h.shell("toggle", "fred.tamversion"), "ok")
                h.wait("no notes", function() return h.shell("selected") == "HEADLESS-1=version" end)
                T.eq(h.shell("versionPick", "0"), "")
            end)
        end)
    end)
end

local ok = S.run()
os.exit(ok and 0 or 1)
