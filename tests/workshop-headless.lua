-- The workshop showcase in a tam-pane with three invisible displays: start,
-- switch, move, open the panel's window, and stop.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local S = T.suite("workshop-headless")
local root = D.command({ "realpath", here .. "/.." })
local showcase = root .. "/src/commands/tam-workshop-showcase/tam-workshop-showcase"

local function lines(text)
    local out = {}
    for line in text:gmatch("[^\n]+") do out[#out + 1] = line end
    return out
end

S.test("designs switch in place and the showcase leaves nothing behind", function()
    local runtime = D.command({ "mktemp", "-d", "/tmp/tws.XXXXXX" })
    local ok, err = pcall(D.headless, runtime, "tp.config{ focus_follows_mouse = false }\n", 3, function(env, _, pane)
        env.PATH = root .. "/build:" .. env.PATH
        local work = env.XDG_RUNTIME_DIR .. "/tam-workshop"
        local function run(...)
            return P.run({ "timeout", "30", showcase, ... }, { env = env, clear_env = true })
        end
        local function works(...)
            local r = run(...)
            T.eq(r.code, 0, table.concat({ ... }, " ") .. "\n" .. r.stderr)
            return r.stdout
        end
        local function windows(socket)
            return lines(D.checked({ pane, "msg", "-S", socket or env.TAM_PANE_SOCKET, "windows" }))
        end
        local function focused()
            return D.checked({ pane, "msg", "-S", env.TAM_PANE_SOCKET, "monitors" })
                :match("name=([^\t]+)[^\n]*\tfocused=1")
        end

        local names = lines(works("displays"))
        T.eq(#names, 3)
        local first = focused()
        works("check", root .. "/workshops/dock/essentials")

        works("show", "--display", names[2], root .. "/workshops/dock/today")
        T.eq(#windows(), 1)
        T.ok(windows()[1]:find("monitor=" .. names[2], 1, true), windows()[1])
        T.ok(windows()[1]:find("fullscreen=1", 1, true), windows()[1])
        T.eq(focused(), first, "the keyboard went back")
        local nested = P.read(work .. "/session"):match("\n(%S+)")
        T.ok(D.wait_until(function() return #windows(nested) == 2 end, 10), "two sample windows")
        local before = P.read(work .. "/pane.pid")

        works("show", "--display", names[2], root .. "/workshops/dock/essentials")
        T.eq(P.read(work .. "/pane.pid"), before, "the desktop inside keeps running")
        T.eq(#windows(nested), 2, "so do its windows")
        T.ok(D.command({ "readlink", work .. "/bin/tam-dock" }):find("tam-dock-designs", 1, true))

        works("move", "--display", names[3])
        T.ok(windows()[1]:find("monitor=" .. names[3], 1, true), windows()[1])
        T.eq(focused(), first)

        works("open", "--display", names[1], "--return", names[3], "--", "sleep", "30")
        T.eq(#windows(), 2)
        T.eq(focused(), names[3])
        T.neq(run("open", "--display", names[1], "--", "sleep", "30").code, 0, "one panel at a time")

        local said = P.run({ work .. "/bin/tam-system-reboot", "--status" }, { env = env, clear_env = true })
        T.eq(said.code, 1, "commands that change the computer are stand-ins")

        works("stop")
        T.eq(#windows(), 1, "only the panel's window is left")
        T.neq(P.run({ "test", "-e", work }).code, 0, "its folder is gone")
        D.checked({ "kill", (P.read(env.XDG_RUNTIME_DIR .. "/tam-workshop-panel/pid"):match("%d+")) })
    end, { wayland = false })
    P.run({ "rm", "-rf", runtime })
    if not ok then error(err, 0) end
end)

-- What every dock design promises: the five items at any width, and a System
-- item that opens each control.
local PROMISED = { "go", "workspaces", "clock", "version", "system" }
local CONTROLS = { "Network", "Bluetooth", "Sound", "Keyboard", "Display", "Weather", "Tides",
    "Agents", "System information", "Notifications", "Tray icons", "Battery" }

local function check_design(work, inner, name, size)
    local at = name .. " at " .. size .. ": "
    local function dock(...)
        return (P.run({ work .. "/bin/tam-dock", "shell", ... },
            { env = inner, clear_env = true, timeout = 5 }).stdout:gsub("%s+$", ""))
    end
    local items
    D.wait_until(function() items = dock("designItems"); return items:find("system", 1, true) end, 10)
    for _, item in ipairs(PROMISED) do
        T.ok((items .. " "):find(" " .. item .. " ", 1, true), at .. "no " .. item .. " in " .. items)
    end
    if name == "glance" then
        T.ok(items:find(" version system$"), at .. "the version, then System, end the bar: " .. items)
        T.ok(not items:find("network") and not items:find("sound"), at .. "only the gear has these: " .. items)
        dock("toggle", "fred.tamversion")
        T.ok(D.wait_until(function() return dock("designVersion", "0"):find("^Tamlinux %d") end, 5),
            at .. "the version opens the components")
        T.ok(dock("designVersion", "1"):find("^tam%-pane %d"), at .. "tam-pane is next")
        T.eq(dock("designVersion", "11"), "More programs", at .. "the end of the rail")
        T.eq(dock("designVersion", "99"), "More programs", at .. "nothing after it")
        dock("toggle", "fred.tamversion")
    end
    dock("toggle", "design.system")
    T.ok(D.wait_until(function() return dock("selected"):find("system", 1, true) end, 5), at .. "System opens")
    for _, control in ipairs(CONTROLS) do
        local shown = dock("designPick", control)
        if shown == "applet" then
            dock("toggle", "design.system")
        else
            -- Essentials shows it beside the list. The others go to a page.
            T.eq(shown, name == "essentials" and "page" or "item", at .. control)
            if shown == "item" then T.eq(dock("designBack"), "page", at .. "back from " .. control) end
        end
    end
end

for _, size in ipairs{ "2048x1152", "1280x720", "800x600" } do
    S.test("each dock design keeps its five items and opens every control at " .. size, function()
        local runtime = D.command({ "mktemp", "-d", "/tmp/tws.XXXXXX" })
        local ok, err = pcall(D.headless, runtime, ([[
tp.monitor{ output = "HEADLESS-1", mode = "%s@60", position = "0x0", scale = 1.0 }
]]):format(size), 1, function(env)
            env.PATH = root .. "/build:" .. D.command({ "realpath", D.lets() }) .. ":" .. env.PATH
            local work = env.XDG_RUNTIME_DIR .. "/tam-workshop"
            for _, name in ipairs{ "essentials", "glance", "windows" } do
                local r = P.run({ "timeout", "30", showcase, "show", "--display", "HEADLESS-1",
                    root .. "/workshops/dock/" .. name }, { env = env, clear_env = true })
                T.eq(r.code, 0, r.stderr)
                local inner = {}
                for key, value in pairs(env) do inner[key] = value end
                inner.WAYLAND_DISPLAY, inner.TAM_PANE_SOCKET = P.read(work .. "/session"):match("(%S+)\n(%S+)")
                check_design(work, inner, name, size)
            end
            P.run({ showcase, "stop" }, { env = env, clear_env = true })
        end, { wayland = false })
        P.run({ "rm", "-rf", runtime })
        if not ok then error(err, 0) end
    end)
end

S.test("the dock itself contains no design", function()
    T.ok(P.read(root .. "/build/tam-dock-designs"):find("design.system", 1, true))
    T.eq(P.read(root .. "/build/tam-dock"):find("design.system", 1, true), nil)
end)

S.test("a broken design says what is wrong", function()
    local dir = D.command({ "mktemp", "-d", "/tmp/tws.XXXXXX" })
    local function problem(name, text)
        P.write(dir .. "/" .. name, text)
        local r = P.run({ showcase, "check", dir })
        T.eq(r.code, 1)
        return r.stderr
    end
    T.ok(problem("design.json", "{"):find("not a JSON object", 1, true))
    T.ok(problem("design.json", '{"name":"x","dock":"no-such-dock"}'):find("cannot find the dock", 1, true))
    T.ok(problem("design.json", '{"name":"x","env":{"PATH":"/"}}'):find("TAM_DOCK_", 1, true))
    P.write(dir .. "/design.json", '{"name":"x"}')
    T.ok(problem("pane.lua", "tp.config{"):find("pane.lua", 1, true))
    P.run({ "rm", "-rf", dir })
end)

local ok = S.run()
os.exit(ok and 0 or 1)
