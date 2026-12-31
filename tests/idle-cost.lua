-- What a dock costs while nothing happens (or during a refresh cycle):
-- CPU time, helper CPU, true kernel wakeups (optional --perf-wakeups via
-- pkexec /usr/bin/perf stat), and context switches reported separately.
--
-- Usage:
--   idle-cost.lua [OPTIONS] [SECONDS] NAME=DOCK=LAYOUT[@LETS_DIR] ...
-- Options:
--   --plugins-dir DIR    Mount DIR as TAMLINUX_PLUGINS_DIR for all docks.
--   --env KEY=VAL        Extra environment variable (repeatable).
--   --refresh            Trigger widget refreshes/reload when sampling starts.
--   --perf-wakeups       Count sched:sched_wakeup via one read-only pkexec
--                        /usr/bin/perf stat call filtered to the exact dock
--                        and resident-applet PIDs.
--   --baseline PREFIX    Declare noise allowance from runs starting with PREFIX.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P

local function read(path)
    local f = io.open(path)
    if not f then return "" end
    local text = f:read("*a")
    f:close()
    return text
end

local function write_file(path, text)
    local f = assert(io.open(path, "w"))
    f:write(text)
    f:close()
end

-- Sample one process tree: total CPU ns, live-child CPU ns, reaped helper
-- ticks (cutime+cstime), voluntary & nonvoluntary context switches, RSS KiB.
local function sample(pid)
    local total_ns, child_ns, vctx, nvctx, helpers = 0, 0, 0, 0, 0
    local pids = {}
    local function add(p, is_child)
        pids[#pids + 1] = p
        local ns = tonumber(read("/proc/" .. p .. "/schedstat"):match("^(%d+)")) or 0
        total_ns = total_ns + ns
        if is_child then child_ns = child_ns + ns end
        local st = read("/proc/" .. p .. "/status")
        vctx = vctx + (tonumber(st:match("voluntary_ctxt_switches:%s*(%d+)")) or 0)
        nvctx = nvctx + (tonumber(st:match("nonvoluntary_ctxt_switches:%s*(%d+)")) or 0)
        for child in read("/proc/" .. p .. "/task/" .. p .. "/children"):gmatch("%d+") do
            helpers = helpers + 1
            add(tonumber(child), true)
        end
    end
    add(pid, false)
    local fields = {}
    for word in (read("/proc/" .. pid .. "/stat"):match("%) (.*)$") or ""):gmatch("%S+") do
        fields[#fields + 1] = word
    end
    local ended_ms = ((tonumber(fields[14]) or 0) + (tonumber(fields[15]) or 0)) * 10
    local rss = tonumber(read("/proc/" .. pid .. "/status"):match("VmRSS:%s*(%d+)")) or 0
    return {
        ms = total_ns / 1e6,
        child_ms = child_ns / 1e6,
        ended_ms = ended_ms,
        vctx = vctx,
        nvctx = nvctx,
        helpers = helpers,
        rss = rss,
        pids = pids,
    }
end

local function applets(pid)
    local found = {}
    for child in read("/proc/" .. pid .. "/task/" .. pid .. "/children"):gmatch("%d+") do
        local name = read("/proc/" .. child .. "/comm"):match("^(tam%-%l+)\n")
        if name and read("/proc/" .. child .. "/cmdline"):find("tam-lets", 1, true) then
            local own = 0
            for kib in read("/proc/" .. child .. "/smaps_rollup"):gmatch("Private_%a+:%s*(%d+)") do
                own = own + tonumber(kib)
            end
            found[name] = sample(tonumber(child))
            found[name].own = own
        end
    end
    return found
end

local function wait_file(path, timeout_s)
    return D.wait_until(function()
        local f = io.open(path)
        if f then f:close(); return true end
        return false
    end, timeout_s)
end

-- Child mode: run one dock in its own headless compositor.
if arg[1] == "--one" then
    local seconds = assert(tonumber(arg[2]))
    local dock, layout = arg[3], arg[4]
    local lets_dir = arg[5] ~= "" and arg[5] or D.lets()
    local coord = arg[6] ~= "" and arg[6] or nil
    local idx = arg[7]
    local plugins_dir = arg[8] ~= "" and arg[8] or nil
    local do_refresh = arg[9] == "1"
    local extra_env = {}
    for i = 10, #arg do
        local k, v = arg[i]:match("^([^=]+)=(.*)$")
        if k then extra_env[#extra_env + 1] = { k, v } end
    end
    T.with_tempdir(function(dir)
        D.headless(dir, "", 1, function(env, spawn)
            env.TAMLINUX_BIN = lets_dir
            env.TAMLINUX_BAR_LAYOUT = dir .. "/layout.json"
            if plugins_dir then env.TAMLINUX_PLUGINS_DIR = plugins_dir end
            for _, kv in ipairs(extra_env) do env[kv[1]] = kv[2] end
            P.write(env.TAMLINUX_BAR_LAYOUT, read(layout))
            local proc = spawn({ dock, "--menu", here .. "/menu.jsonc", "--menu-control" })
            local opts = { env = env, clear_env = true, timeout = 5 }
            T.ok(D.wait_until(function()
                return P.run({ dock, "menu", "ping" }, opts).code == 0
            end, 10), "the dock did not start")
            P.sleep(8) -- start-up work is not steady-state cost
            local a, was = sample(proc.pid), applets(proc.pid)
            if coord then
                write_file(coord .. "/" .. idx .. ".ready", table.concat(a.pids, ",") .. "\n")
                T.ok(wait_file(coord .. "/go", 120), "timed out waiting for perf barrier")
                a, was = sample(proc.pid), applets(proc.pid)
            end
            if do_refresh then
                P.run({ dock, "shell", "call", "fred.agents", "refresh" }, opts)
                P.run({ dock, "shell", "call", "fred.sysinfo", "refresh" }, opts)
                P.run({ dock, "shell", "reload" }, opts)
            end
            P.sleep(seconds)
            local b = sample(proc.pid)
            local helper_ms = (b.child_ms - a.child_ms) + (b.ended_ms - a.ended_ms)
            io.write(("ROW %.2f %.2f %.2f %.2f %d %.0f %d\n"):format(
                (b.ms - a.ms) / seconds,
                helper_ms / seconds,
                (b.vctx - a.vctx) / seconds,
                (b.nvctx - a.nvctx) / seconds,
                b.helpers,
                b.ended_ms - a.ended_ms,
                b.rss))
            for name, now in pairs(applets(proc.pid)) do
                local before = was[name] or now
                io.write(("APP %s %.3f %.3f %.3f %d\n"):format(
                    name,
                    (now.ms - before.ms) / seconds,
                    (now.vctx - before.vctx) / seconds,
                    (now.nvctx - before.nvctx) / seconds,
                    now.own))
            end
        end)
    end)
    os.exit(0)
end

-- Parse options.
local seconds = 45
local plugins_dir = ""
local extra_env = {}
local do_refresh = false
local perf_wakeups = false
local baseline_prefix = nil
local specs = {}
local i = 1
while i <= #arg do
    local a = arg[i]
    if a == "--plugins-dir" then
        plugins_dir = assert(arg[i + 1], "--plugins-dir needs a path")
        i = i + 2
    elseif a == "--env" then
        extra_env[#extra_env + 1] = assert(arg[i + 1], "--env needs KEY=VAL")
        i = i + 2
    elseif a == "--refresh" then
        do_refresh = true
        i = i + 1
    elseif a == "--perf-wakeups" then
        perf_wakeups = true
        i = i + 1
    elseif a == "--baseline" then
        baseline_prefix = assert(arg[i + 1], "--baseline needs a prefix")
        i = i + 2
    elseif #specs == 0 and tonumber(a) then
        seconds = tonumber(a)
        i = i + 1
    else
        specs[#specs + 1] = a
        i = i + 1
    end
end
assert(#specs > 0, "expected at least one NAME=DOCK=LAYOUT[@LETS_DIR]")

local function parse_perf_csv(path, n)
    local out = {}
    local raw = read(path)
    local idx = 1
    for line in raw:gmatch("[^\n]+") do
        if line ~= "" and not line:match("^#") then
            local count = line:match("^([^,]*)")
            local num = tonumber(count)
            if num then
                out[idx] = num
                idx = idx + 1
            elseif count == "<not counted>" or count == "<not supported>" then
                out[idx] = false
                idx = idx + 1
            end
            if idx > n then break end
        end
    end
    return out
end

local function median(vals)
    local s = {}
    for _, v in ipairs(vals) do s[#s + 1] = v end
    table.sort(s)
    local m = #s
    if m == 0 then return 0 end
    if m % 2 == 1 then return s[(m + 1) // 2] end
    return (s[m // 2] + s[m // 2 + 1]) / 2
end

local function run_all(coord)
    local runs = {}
    for idx, spec in ipairs(specs) do
        local name, dock, rest = spec:match("^([^=]+)=([^=]+)=(.+)$")
        assert(name, "expected NAME=DOCK=LAYOUT[@LETS_DIR]: " .. spec)
        local layout, lets_dir = rest:match("^([^@]+)@(.*)$")
        if not layout then layout, lets_dir = rest, "" end
        local argv = {
            arg[-1], arg[0], "--one", tostring(seconds), dock, layout, lets_dir,
            coord or "", tostring(idx), plugins_dir, do_refresh and "1" or "0",
        }
        for _, kv in ipairs(extra_env) do argv[#argv + 1] = kv end
        runs[idx] = { name = name, proc = P.spawn(argv, { env = D.env(), clear_env = true }) }
    end

    local wakeups = {}
    if coord then
        local ready_pids = {}
        for idx = 1, #runs do
            local rpath = coord .. "/" .. idx .. ".ready"
            assert(wait_file(rpath, 40), "dock " .. runs[idx].name .. " did not reach barrier")
            ready_pids[idx] = read(rpath):gsub("%s+", "")
        end
        local csv = coord .. "/perf.csv"
        local perf_argv = { "/usr/bin/pkexec", "/usr/bin/perf", "stat", "-a", "-x", ",", "-o", csv }
        for idx = 1, #runs do
            local terms = {}
            for p in ready_pids[idx]:gmatch("%d+") do
                terms[#terms + 1] = "pid == " .. p
            end
            perf_argv[#perf_argv + 1] = "-e"
            perf_argv[#perf_argv + 1] = "sched:sched_wakeup"
            perf_argv[#perf_argv + 1] = "--filter"
            perf_argv[#perf_argv + 1] = table.concat(terms, " || ")
        end
        perf_argv[#perf_argv + 1] = "--pre"
        perf_argv[#perf_argv + 1] = "/usr/bin/touch " .. coord .. "/go"
        perf_argv[#perf_argv + 1] = "--timeout"
        perf_argv[#perf_argv + 1] = tostring(seconds * 1000)
        io.stderr:write("idle-cost: launching pkexec /usr/bin/perf stat (approve polkit prompt if shown)\n")
        io.stderr:flush()
        local perf_proc = P.spawn(perf_argv, { env = D.env(), clear_env = true })
        -- Docks wait on coord/go so sampling starts right after authentication.
        D.wait_until(function() return perf_proc:poll() end, seconds + 120)
        local pr = perf_proc:finish()
        -- Ensure docks never hang if perf exited before creating coord/go.
        if not wait_file(coord .. "/go", 0.1) then write_file(coord .. "/go", "go\n") end
        if pr.code ~= 0 then
            io.stderr:write("perf stat failed (code ", tostring(pr.code), "): ", pr.stderr, "\n")
        else
            wakeups = parse_perf_csv(csv, #runs)
        end
    end

    print(("%-22s %9s %11s %10s %9s %8s %7s %8s %8s"):format(
        "dock", "CPU ms/s", "helper ms/s", "wakeups/s", "vctx/s", "nvctx/s", "helpers", "end ms", "RSS KiB"))
    local rows = {}
    for idx, run in ipairs(runs) do
        D.wait_until(function() return run.proc:poll() end, seconds + 60)
        local result = run.proc:finish()
        local cpu, helper, vctx, nvctx, helpers, ended, rss =
            result.stdout:match("ROW ([-%d.]+) ([-%d.]+) ([-%d.]+) ([-%d.]+) (%d+) ([-%d]+) (%d+)")
        local wk = wakeups[idx]
        local wk_str = type(wk) == "number" and ("%.2f"):format(wk / seconds) or "n/a"
        if cpu then
            print(("%-22s %9s %11s %10s %9s %8s %7s %8s %8s"):format(
                run.name, cpu, helper, wk_str, vctx, nvctx, helpers, ended, rss))
            rows[#rows + 1] = {
                name = run.name,
                cpu = tonumber(cpu),
                helper = tonumber(helper),
                wakeups = type(wk) == "number" and (wk / seconds) or nil,
                vctx = tonumber(vctx),
                nvctx = tonumber(nvctx),
            }
        else
            print(run.name .. " failed, code " .. tostring(result.code) .. "\n" .. result.stdout .. result.stderr)
        end
        local apps = {}
        for name, ms, av, an, own in result.stdout:gmatch("APP (tam%-%l+) ([-%d.]+) ([-%d.]+) ([-%d.]+) (%d+)") do
            apps[#apps + 1] = { name = name, ms = ms, vctx = av, nvctx = an, own = own }
        end
        table.sort(apps, function(x, y) return x.name < y.name end)
        for _, ap in ipairs(apps) do
            print(("  %-20s %9s %11s %10s %9s %8s %7s %8s %8s"):format(
                ap.name, ap.ms, "", "", ap.vctx, ap.nvctx, "", "", ap.own))
        end
    end

    if baseline_prefix then
        local b_cpu, b_wk, b_vctx = {}, {}, {}
        for _, r in ipairs(rows) do
            if r.name:sub(1, #baseline_prefix) == baseline_prefix then
                b_cpu[#b_cpu + 1] = r.cpu
                if r.wakeups then b_wk[#b_wk + 1] = r.wakeups end
                b_vctx[#b_vctx + 1] = r.vctx
            end
        end
        if #b_cpu >= 2 then
            local function summarize(label, vals)
                if #vals == 0 then return end
                table.sort(vals)
                local spread = vals[#vals] - vals[1]
                print(("BASELINE %s (%s): min=%.2f max=%.2f median=%.2f spread=%.2f"):format(
                    baseline_prefix, label, vals[1], vals[#vals], median(vals), spread))
            end
            summarize("CPU ms/s", b_cpu)
            summarize("wakeups/s", b_wk)
            summarize("vctx/s", b_vctx)
        end
    end
end

if perf_wakeups then
    T.with_tempdir(run_all)
else
    run_all(nil)
end
