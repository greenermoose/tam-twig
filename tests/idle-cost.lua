-- What a dock costs while nothing happens: CPU time and wakeups.
-- idle-cost.lua [SECONDS] NAME=DOCK=LAYOUT ...
-- Each dock runs in its own headless compositor with private state and no
-- provider requests, all at the same time so they share the same conditions.
-- Run it with tam-pane and tam-lets built; layouts are files like
-- shell/layout.json. The dock's row includes its applets, and each applet has
-- a row of its own, with the memory that only it uses.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local seconds, first = tonumber(arg[1]), 1
if seconds then first = 2 else seconds = 45 end

local function read(path)
    local f = io.open(path)
    if not f then return "" end
    local text = f:read("*a")
    f:close()
    return text
end

-- The dock and the helpers it keeps running, then helpers that have ended.
local function sample(pid)
    local ns, switches, helpers = 0, 0, 0
    local function add(p)
        ns = ns + (tonumber(read("/proc/" .. p .. "/schedstat"):match("^(%d+)")) or 0)
        for n in read("/proc/" .. p .. "/status"):gmatch("voluntary_ctxt_switches:%s*(%d+)") do
            switches = switches + tonumber(n)
        end
        for child in read("/proc/" .. p .. "/task/" .. p .. "/children"):gmatch("%d+") do
            helpers = helpers + 1
            add(child)
        end
    end
    add(pid)
    local fields = {}
    for word in (read("/proc/" .. pid .. "/stat"):match("%) (.*)$") or ""):gmatch("%S+") do
        fields[#fields + 1] = word
    end
    local ended = ((tonumber(fields[14]) or 0) + (tonumber(fields[15]) or 0)) * 10
    local rss = tonumber(read("/proc/" .. pid .. "/status"):match("VmRSS:%s*(%d+)")) or 0
    return { ms = ns / 1e6, switches = switches, helpers = helpers, ended = ended, rss = rss }
end

-- The applets a dock runs, by process name.
local function applets(pid)
    local found = {}
    for child in read("/proc/" .. pid .. "/task/" .. pid .. "/children"):gmatch("%d+") do
        local name = read("/proc/" .. child .. "/comm"):match("^(tam%-%l+)\n")
        if name and read("/proc/" .. child .. "/cmdline"):find("tam-lets", 1, true) then
            local own = 0
            for kib in read("/proc/" .. child .. "/smaps_rollup"):gmatch("Private_%a+:%s*(%d+)") do
                own = own + tonumber(kib)
            end
            found[name] = sample(child)
            found[name].own = own
        end
    end
    return found
end

-- One dock per process: D.headless owns its children.
if arg[first] == "--one" then
    local dock, layout = arg[first + 1], arg[first + 2]
    T.with_tempdir(function(dir)
        D.headless(dir, "", 1, function(env, spawn)
            env.TAMLINUX_BIN = D.lets()
            env.TAMLINUX_BAR_LAYOUT = dir .. "/layout.json"
            P.write(env.TAMLINUX_BAR_LAYOUT, read(layout))
            local proc = spawn({ dock, "--menu", here .. "/menu.jsonc", "--menu-control" })
            T.ok(D.wait_until(function()
                return P.run({ dock, "menu", "ping" }, { env = env, clear_env = true, timeout = 5 }).code == 0
            end, 10), "the dock did not start")
            P.sleep(8) -- start-up work is not idle cost
            local a, was = sample(proc.pid), applets(proc.pid)
            P.sleep(seconds)
            local b = sample(proc.pid)
            io.write(("%.2f %.2f %d %.0f %d\n"):format((b.ms - a.ms) / seconds,
                (b.switches - a.switches) / seconds, b.helpers, b.ended - a.ended, b.rss))
            for name, now in pairs(applets(proc.pid)) do
                local before = was[name] or now
                io.write(("%s %.3f %.3f %d\n"):format(name, (now.ms - before.ms) / seconds,
                    (now.switches - before.switches) / seconds, now.own))
            end
        end)
    end)
    os.exit(0)
end

local runs = {}
for i = first, #arg do
    local name, dock, layout = arg[i]:match("^([^=]+)=([^=]+)=(.+)$")
    assert(name, "expected NAME=DOCK=LAYOUT")
    runs[#runs + 1] = { name = name, proc = P.spawn({ arg[-1], arg[0], tostring(seconds), "--one", dock, layout },
        { env = D.env(), clear_env = true }) }
end
print(("%-22s %10s %10s %8s %12s %8s"):format("dock", "CPU ms/s", "wakeups/s", "helpers", "ended ms", "RSS KiB"))
for _, run in ipairs(runs) do
    D.wait_until(function() return run.proc:poll() end, seconds + 30)
    local result = run.proc:finish()
    local a, b, c, d, e = result.stdout:match("([%d.]+) ([%d.]+) (%d+) (%d+) (%d+)")
    print(a and ("%-22s %10s %10s %8s %12s %8s"):format(run.name, a, b, c, d, e) or
        run.name .. " failed, code " .. tostring(result.code) .. "\n" .. result.stdout .. result.stderr)
    for name, ms, wakeups, own in result.stdout:gmatch("(tam%-%l+) ([%d.]+) ([%d.]+) (%d+)") do
        print(("  %-20s %10s %10s %8s %12s %8s"):format(name, ms, wakeups, "", "", own))
    end
end
