-- applets-integration.lua DOCK
-- NB66c: exercises all six real tam-lets applets together from a staged
-- install (weather, tides, agents, sysinfo, monitor, and the clock's
-- calendar panel). Checks resident vs on-demand lifecycle, private memory
-- against P01's 3 MiB pre-open budget, stop/crash/hang isolation, retry
-- limit, reload recovery, layout preservation, and missing executable.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local dock = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local lets = os.getenv("TAM_LETS") or "../tam-lets/build/tam-lets"
assert(P.run({ "test", "-x", lets }).code == 0, "tam-lets binary unavailable: " .. lets)
lets = D.command({ "realpath", lets })
local lets_dir = assert(lets:match("^(.*)/"), "bad tam-lets path: " .. lets)

local S = T.suite("applets-integration")

local BUDGET_KIB = 3072 -- P01: under 3 MB private memory before panel opens
local STOCK_LAYOUT = P.read(here .. "/../data/dock-layout.json")
local ALL_SIX_LAYOUT = table.concat({
    '{"centerAnchor":"fred.clock","layout":{',
    '"left":["fred.workspaces"],',
    '"center":["fred.clock","fred.weather","fred.tides"],',
    '"right":["fred.agents","fred.sysinfo","fred.monitor","fred.tamversion","tamlinux.system"]',
    '}}',
})

local APPLETS = {
    { name = "weather", id = "fred.weather", resident = true },
    { name = "tides", id = "fred.tides", resident = true },
    { name = "agents", id = "fred.agents", resident = true },
    { name = "sysinfo", id = "fred.sysinfo", resident = true },
    { name = "monitor", id = "fred.monitor", resident = true },
    { name = "calendar", id = "fred.clock", resident = false },
}

local function read_file(path)
    local f = io.open(path)
    if not f then return "" end
    local s = f:read("*a")
    f:close()
    return s
end

local function private_kib(pid)
    local sum = 0
    for kib in read_file("/proc/" .. pid .. "/smaps_rollup"):gmatch("Private_%a+:%s*(%d+)") do
        sum = sum + tonumber(kib)
    end
    return sum
end

local function applet_pids(dock_pid)
    local found = {}
    for child in read_file("/proc/" .. dock_pid .. "/task/" .. dock_pid .. "/children"):gmatch("%d+") do
        local pid = tonumber(child)
        local comm = read_file("/proc/" .. pid .. "/comm"):match("^(tam%-%l+)\n")
        local cmd = read_file("/proc/" .. pid .. "/cmdline")
        if comm and cmd:find("tam-lets", 1, true) then
            found[comm:sub(5)] = pid
        end
    end
    return found
end

local function is_alive_pid(pid)
    if not pid then return false end
    local state = read_file("/proc/" .. pid .. "/stat"):match("%) (%S)")
    return state ~= nil and state ~= "Z"
end

local function with_dock(layout_text, fn, bin_override)
    T.with_tempdir(function(runtime)
        D.headless(runtime, "", 1, function(env, spawn)
            env.TAMLINUX_BIN = bin_override or lets_dir
            env.PATH = "/usr/bin:/bin"
            env.TAMLINUX_BAR_LAYOUT = runtime .. "/layout.json"
            env.XDG_CONFIG_HOME = runtime .. "/config"
            env.XDG_CACHE_HOME = runtime .. "/cache"
            env.XDG_STATE_HOME = runtime .. "/state"
            D.checked({ "mkdir", "-p", runtime .. "/config/tamlinux/shell",
                runtime .. "/cache", runtime .. "/state" })
            P.write(env.TAMLINUX_BAR_LAYOUT, layout_text)
            local proc = spawn({ dock, "--menu", here .. "/menu.jsonc", "--menu-control" })
            local opts = { env = env, clear_env = true, timeout = 8 }
            local h = { pid = proc.pid, layout_path = env.TAMLINUX_BAR_LAYOUT }
            function h.shell(...) return D.command({ dock, "shell", ... }, opts) end
            function h.shell_raw(...) return P.run({ dock, "shell", ... }, opts) end
            function h.errors() return P.read(proc.err_path) end
            function h.pids() return applet_pids(proc.pid) end
            function h.wait(what, attempt, secs)
                T.ok(D.wait_until(attempt, secs or 10), what .. "\n" .. h.errors())
            end
            function h.dock_alive(other_id)
                T.eq(proc:poll(), nil, "tam-dock exited unexpectedly")
                T.eq(h.shell("toggle", "fred.tamversion"), "ok")
                T.eq(h.shell("hide", "fred.tamversion"), "ok")
                if other_id then
                    T.eq(h.shell("toggle", other_id), "ok")
                    T.eq(h.shell("hide", other_id), "ok")
                end
            end
            function h.kill_pid(pid, sig)
                local r = P.run({ "/usr/bin/kill", "-" .. sig, tostring(pid) })
                T.eq(r.code, 0, "kill -" .. sig .. " " .. tostring(pid) .. ": " .. r.stderr)
            end
            h.wait("the dock did not start", function()
                return P.run({ dock, "menu", "ping" }, opts).code == 0
            end)
            fn(h, env)
        end)
    end)
end

local function other_applet_id(skip_name)
    for _, a in ipairs(APPLETS) do
        if a.resident and a.name ~= skip_name then return a.id end
    end
    return "fred.tides"
end

S.test("stock layout keeps monitor and calendar on demand and reports memory", function()
    with_dock(STOCK_LAYOUT, function(h)
        h.wait("resident applets did not start", function()
            local p = h.pids()
            return p.weather and p.tides and p.agents
        end)
        P.sleep(1)
        local before = h.pids()
        T.eq(before.monitor, nil, "tam-monitor started before open in stock layout")
        T.eq(before.calendar, nil, "tam-calendar started before open in stock layout")
        print("MEM stock pre-open:")
        for _, name in ipairs({ "weather", "tides", "agents" }) do
            local kib = private_kib(before[name])
            print(("  resident tam-%-8s %d KiB"):format(name, kib))
            T.ok(kib < BUDGET_KIB, name .. " pre-open memory exceeded 3 MiB: " .. kib)
        end
        -- Open monitor on demand and verify exit on close.
        T.eq(h.shell("toggle", "fred.monitor"), "ok")
        h.wait("tam-monitor did not start on open", function() return h.pids().monitor ~= nil end)
        P.sleep(0.5)
        local mon_pid = h.pids().monitor
        print(("  on-demand tam-monitor  %d KiB (open)"):format(private_kib(mon_pid)))
        T.eq(h.shell("toggle", "fred.monitor"), "ok")
        h.wait("tam-monitor did not exit on close", function() return not is_alive_pid(mon_pid) end)
        -- Open calendar via fred.clock and verify it stays resident afterward.
        T.eq(h.shell("toggle", "fred.clock"), "ok")
        h.wait("tam-calendar did not start on open", function() return h.pids().calendar ~= nil end)
        P.sleep(0.5)
        local cal_pid = h.pids().calendar
        print(("  on-demand tam-calendar %d KiB (open)"):format(private_kib(cal_pid)))
        T.eq(h.shell("toggle", "fred.clock"), "ok")
        P.sleep(0.3)
        T.ok(is_alive_pid(cal_pid), "tam-calendar exited after closing its panel")
        h.dock_alive("fred.weather")
    end)
end)

S.test("all-six layout respects 3 MiB pre-open budget and reports post-open memory", function()
    with_dock(ALL_SIX_LAYOUT, function(h)
        h.wait("all five bar-item applets did not start", function()
            local p = h.pids()
            return p.weather and p.tides and p.agents and p.sysinfo and p.monitor
        end)
        P.sleep(1.5)
        local before = h.pids()
        T.eq(before.calendar, nil, "tam-calendar must not start before open")
        print("MEM all-six pre-open / post-open:")
        local pre = {}
        for _, a in ipairs(APPLETS) do
            if a.resident then
                pre[a.name] = private_kib(before[a.name])
                T.ok(pre[a.name] < BUDGET_KIB, a.name .. " pre-open memory exceeded 3 MiB: " .. pre[a.name])
            end
        end
        for _, a in ipairs(APPLETS) do
            T.eq(h.shell("toggle", a.id), "ok")
            h.wait(a.name .. " did not stay alive after open", function() return h.pids()[a.name] ~= nil end)
            P.sleep(0.4)
            local post = private_kib(h.pids()[a.name])
            if a.resident then
                print(("  resident tam-%-8s pre=%5d KiB  post=%5d KiB"):format(a.name, pre[a.name], post))
            else
                print(("  on-demand tam-%-7s pre=    0 KiB  post=%5d KiB"):format(a.name, post))
            end
            T.eq(h.shell("hide", a.id), "ok")
        end
        h.dock_alive()
    end)
end)

for _, a in ipairs(APPLETS) do
    S.test("failure isolation for real tam-" .. a.name .. " (SIGTERM, SIGKILL retry limit, reload, SIGSTOP hang)", function()
        with_dock(ALL_SIX_LAYOUT, function(h)
            h.wait("all five resident applets did not start", function()
                local p = h.pids()
                return p.weather and p.tides and p.agents and p.sysinfo and p.monitor
            end)
            local other = other_applet_id(a.name)
            local function ensure_running()
                if not h.pids()[a.name] then
                    T.eq(h.shell("toggle", a.id), "ok")
                    h.wait(a.name .. " did not start", function() return h.pids()[a.name] ~= nil end)
                    T.eq(h.shell("hide", a.id), "ok")
                end
                return h.pids()[a.name]
            end

            -- 1. SIGTERM stop: dock & other applet stay alive; layout intact.
            local pid1 = ensure_running()
            h.kill_pid(pid1, "TERM")
            h.wait(a.name .. " SIGTERM not handled", function() return not is_alive_pid(pid1) end)
            h.dock_alive(other)
            T.eq(P.read(h.layout_path), ALL_SIX_LAYOUT)
            T.ok(h.errors():find("applet " .. a.name .. " ", 1, true), "missing failure log for " .. a.name)

            -- 2. Second failure (SIGKILL crash) hits retry limit: left out until reload.
            local pid2 = ensure_running()
            h.kill_pid(pid2, "KILL")
            h.wait(a.name .. " did not hit retry limit after SIGKILL", function()
                return h.errors():match("applet " .. a.name .. " [^;\n]+; leaving it out") ~= nil
            end)
            T.eq(h.pids()[a.name], nil, a.name .. " still running after retry limit")
            if a.resident then
                T.eq(h.shell("toggle", a.id), "unknown")
            else
                -- Calendar failure leaves fred.clock unavailable to open the calendar panel.
                h.shell("toggle", a.id)
                T.eq(h.pids()[a.name], nil, "tam-calendar restarted despite retry limit")
            end
            h.dock_alive(other)
            T.eq(P.read(h.layout_path), ALL_SIX_LAYOUT)

            -- 3. Reload forgives failures and restores the applet.
            T.eq(h.shell("reload"), "ok")
            local pid3 = ensure_running()
            T.ok(pid3 and pid3 ~= pid2, a.name .. " did not start fresh after reload")

            -- 4. SIGSTOP hang: ask() > 1 s kills and replaces it without freezing the dock.
            h.kill_pid(pid3, "STOP")
            T.eq(h.shell("toggle", a.id), "ok")
            h.dock_alive(other)
            P.sleep(1.2)
            T.eq(h.shell("summon", a.id), "ok")
            h.wait(a.name .. " hang was not detected", function()
                return h.errors():find("applet " .. a.name .. " does not answer", 1, true)
            end)
            T.eq(h.shell("hide", a.id), "ok")
            h.wait(a.name .. " hung process was not reaped", function() return not is_alive_pid(pid3) end)
            T.eq(P.read(h.layout_path), ALL_SIX_LAYOUT)
            h.dock_alive(other)
            print(("ISOLATION ok tam-%s (stop, crash+limit, reload, hang)"):format(a.name))
        end)
    end)
end

S.test("missing tam-lets leaves dock usable and layout intact", function()
    -- A relative TAMLINUX_BIN refuses fallback to packaged/beside-dock tam-lets.
    with_dock(ALL_SIX_LAYOUT, function(h)
        for _, a in ipairs(APPLETS) do
            if a.resident then T.eq(h.shell("toggle", a.id), "unknown") end
        end
        T.eq(h.shell("toggle", "fred.clock"), "unknown")
        T.eq(P.read(h.layout_path), ALL_SIX_LAYOUT)
        h.dock_alive()
    end, "missing")
end)

os.exit(S.run() and 0 or 1)
