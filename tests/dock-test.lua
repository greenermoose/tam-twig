local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
package.path = here .. "/vendor/?/init.lua;" .. here .. "/vendor/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local ffi = require("ffi")
ffi.cdef("int tam_dock_test_prctl(int option, unsigned long value, ...) __asm__(\"prctl\");")
local M = { T = T, P = P }

function M.checked(argv, opts)
    local r = P.run(argv, opts)
    T.eq(r.code, 0, table.concat(argv, " ") .. "\n" .. r.stderr)
    return r.stdout
end

function M.command(argv, opts)
    return (M.checked(argv, opts):gsub("\n+$", ""))
end

function M.env()
    local env = {}
    for entry in M.checked({ "env", "-0" }):gmatch("([^%z]+)%z") do
        local key, value = entry:match("^([^=]+)=(.*)$")
        env[key] = value
    end
    for _, key in ipairs({ "DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "TAM_PANE_SOCKET", "TAM_PANE_BIN",
        "TAMLINUX_MENU_DEFAULT", "TAMLINUX_MENU_EXTENSION", "TAMLINUX_OUTPUT",
        "TAMLINUX_BAR_EXCLUSIVE", "TAMLINUX_BAR_LAYOUT", "TAMLINUX_TRAY_FIXTURE" }) do
        env[key] = nil
    end
    for _, widget in ipairs({ "CLOCK", "WEATHER", "TIDES", "AGENTS", "NETWORK", "BLUETOOTH",
        "AUDIO", "DISPLAY", "MONITOR", "TRAY", "POWER", "DISK_SPEEDTEST" }) do
        env["TAMLINUX_" .. widget .. "_OFFLINE"] = "1"
        env["TAMLINUX_" .. widget .. "_FIXTURE"] = nil
        env["TAMLINUX_" .. widget .. "_SPAWN_COUNT"] = nil
    end
    -- Only a test on its own private bus may claim org.freedesktop.Notifications.
    env.TAMLINUX_NOTIFICATIONS_OFFLINE = "1"
    return env
end

function M.pane()
    local path = os.getenv("TAM_PANE") or "../tam-pane/build/tam-pane"
    if P.run({ "test", "-x", path }).code ~= 0 then T.skip("tam-pane build unavailable") end
    return path
end

-- The folder of the tam-lets to test with, made like an installed bin.
function M.lets()
    local path = os.getenv("TAM_LETS") or "../tam-lets/build/tam-lets"
    if P.run({ "test", "-x", path }).code ~= 0 then T.skip("tam-lets build unavailable") end
    return (M.command({ "realpath", path }):match("^(.*)/"))
end

function M.wait_until(attempt, seconds)
    local deadline = P.now() + seconds
    repeat
        local value = attempt()
        if value then return value end
        P.sleep(0.01)
    until P.now() >= deadline
end

-- Direct children of this process, exited ones included.
local function child_pids()
    local list = P.read("/proc/thread-self/children")
    local pids = {}
    for pid in list:gmatch("%d+") do pids[#pids + 1] = tonumber(pid) end
    return pids
end

-- The dock runs its helpers in process groups of their own, so signalling
-- the dock's group misses them. As child subreaper (prctl 36) this process
-- inherits each helper when its parent exits. Kill and collect them until
-- none is left; after that nothing can write below the test directory.
local function adopt_orphans()
    assert(ffi.C.tam_dock_test_prctl(36, ffi.cast("unsigned long", 1)) == 0, "cannot become a child subreaper")
    local known = {}
    for _, pid in ipairs(child_pids()) do known[pid] = true end
    return function()
        local found
        repeat
            found = false
            for _, pid in ipairs(child_pids()) do
                if not known[pid] then
                    found = true
                    ffi.C.kill(pid, 9)
                    ffi.C.waitpid(pid, nil, 0)
                end
            end
        until not found
    end
end

function M.headless(runtime, config, count, fn, opts)
    opts = opts or {}
    local pane, env = M.pane(), opts.env or M.env()
    local live = runtime .. "/live"
    M.checked({ "mkdir", "-m", "700", live })
    if not env.HOME or not opts.env then
        env.HOME, env.XDG_CONFIG_HOME = runtime .. "/home", runtime .. "/config"
        M.checked({ "mkdir", "-p", env.HOME, env.XDG_CONFIG_HOME })
    end
    env.XDG_RUNTIME_DIR = live
    env.WLR_BACKENDS, env.WLR_RENDERER, env.WLR_HEADLESS_OUTPUTS = "headless", "pixman", tostring(count)
    P.write(live .. "/init.lua", config)
    local argv = { pane, "-c", opts.config_path or live .. "/init.lua" }
    if not opts.wayland then table.insert(argv, 2, "-d") end
    local stop_orphans = adopt_orphans()
    local server = P.spawn(argv, { env = env, clear_env = true })
    local children = {}
    local function spawn(args, e)
        local proc = P.spawn(args, { env = e or env, clear_env = true })
        children[#children + 1] = proc
        return proc
    end
    local ok, err = pcall(function()
        local directory = opts.wayland and live or live .. "/tam-pane"
        local socket = M.wait_until(function()
            local query = P.run({ "find", directory, "-maxdepth", "1", "-type", "s",
                "-name", opts.wayland and "wayland-*" or "*.sock", "-print", "-quit" })
            return query.stdout:match("^([^\n]+)")
        end, 5)
        T.ok(socket, P.read(server.out_path) .. P.read(server.err_path))
        env.WAYLAND_DISPLAY = socket:match("/([^/]+)$"):gsub("%.sock$", "")
        if not opts.wayland then env.TAM_PANE_SOCKET = socket end
        fn(env, spawn, pane, server)
    end)
    for j = #children, 1, -1 do
        children[j]:signal(15)
        children[j]:finish()
    end
    server:signal(15)
    local result = server:finish()
    stop_orphans()
    if not ok then
        io.stderr:write(result.stdout, result.stderr)
        error(err, 0)
    end
end

function M.work_area(monitor_lines, target, bar_size)
    for line in monitor_lines:gmatch("[^\n]+") do
        local fields = {}
        for key, value in line:gmatch("([%w_]+)=([^\t]+)") do fields[key] = value end
        if fields.name == target then
            if not fields.enabled or fields.enabled == "0" then return "disabled" end
            local inset = tonumber(fields.usable_y) - tonumber(fields.y)
            local reserved = tonumber(fields.h) - tonumber(fields.usable_h)
            if inset == 0 and reserved == 0 then return "full" end
            if bar_size and reserved ~= bar_size then return end
            if reserved > 0 and reserved <= 64 then
                if inset == reserved then return "top" end
                if inset == 0 then return "bottom" end
            end
        end
    end
end

function M.stop(handle, expected)
    handle:signal(15)
    local code = M.wait_until(function() return handle:poll() end, 5)
    T.ok(code ~= nil, "process did not stop after SIGTERM")
    if expected ~= nil then T.eq(code, expected, P.read(handle.err_path)) end
end

return M
