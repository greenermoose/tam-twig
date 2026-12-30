local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local mode, bin, prefix = arg[1], arg[2], arg[3]
assert(mode == "session", "expected session")
local binary = D.command({ "realpath", bin })
local S = T.suite(mode .. " rehearsal")

local function isfile(path) return P.run({ "test", "-f", path }).code == 0 end
local function executable(path) return path and path ~= "" and P.run({ "test", "-x", path }).code == 0 end

local function sources()
    if prefix and prefix ~= "" then
        return prefix .. "/share/tamlinux/shell", prefix .. "/bin/tam-shell", prefix .. "/bin/tam-menu",
            prefix .. "/share/tamlinux/menu/default.jsonc"
    end
    local root = D.command({ "realpath", "." })
    return root .. "/src/desktop/shell", root .. "/src/commands/tam-shell/tam-shell",
        root .. "/src/desktop/menu/tam-menu", D.command({ "realpath", "tests/menu.jsonc" })
end

S.test("start, switch controls and restore the session", function()
    D.pane()
    local shell, shell_bin, menu_bin, default = sources()
    local host = shell .. "/host"
    local dock_lua = isfile(host .. "/dock_start.lua")
    local have_host = dock_lua and executable(shell_bin) and executable(menu_bin)
    T.ok(have_host, "session host scripts unavailable")
    T.with_tempdir(function(dir)
        local env = D.env()
        local private_bin, config = dir .. "/bin", dir .. "/config/tamlinux/shell"
        env.HOME, env.XDG_CONFIG_HOME = dir .. "/home", dir .. "/config"
        env.TAMLINUX_SURFACE_OWNER = nil
        env.TAMLINUX_DOCK, env.TAMLINUX_MENU_DEFAULT = binary, default
        D.checked({ "mkdir", "-p", private_bin, config, env.HOME })
        local real_home = os.getenv("HOME")
        if real_home and real_home ~= "" and P.run({ "test", "-d", real_home .. "/.local/lib/lua/5.5" }).code == 0 then
            D.checked({ "mkdir", "-p", env.HOME .. "/.local/lib/lua" })
            D.checked({ "ln", "-sfn", real_home .. "/.local/lib/lua/5.5", env.HOME .. "/.local/lib/lua/5.5" })
        end
        for name, path in pairs({ ["tam-dock"] = binary, ["tam-shell"] = shell_bin, ["tam-menu"] = menu_bin }) do
            D.checked({ "ln", "-s", path, private_bin .. "/" .. name })
        end
        env.PATH = private_bin .. ":" .. env.PATH
        D.headless(dir, "", 1, function(_, spawn, pane)
            local opts = { env = env, clear_env = true, timeout = 5 }
            local layout, settings = config .. "/layout.json", config .. "/settings.json"
            local start = { "/usr/bin/lua5.5", "-E", host .. "/dock_start.lua" }
            local function shell_call(namespace, ...)
                return D.command({ "tam-shell", namespace, ... }, opts)
            end
            local function panel(owner_name, widget)
                T.eq(shell_call(owner_name, "toggle", widget), "ok")
                T.eq(shell_call(owner_name, "hide", widget), "ok")
            end
            local function ping()
                local r = P.run({ binary, "menu", "ping" }, opts)
                return r.code == 0
            end
            local function ready(proc)
                T.ok(D.wait_until(ping, 5), P.read(proc.err_path) .. P.read(proc.out_path))
            end
            local function area(wanted)
                local last
                T.ok(D.wait_until(function()
                    last = D.checked({ pane, "msg", "-S", env.TAM_PANE_SOCKET, "monitors" }, opts)
                    return D.work_area(last, "HEADLESS-1", 34) == wanted
                end, 5), ("expected %s work area\n%s"):format(wanted, last or ""))
            end
            local function position(edge)
                T.eq(shell_call("tamlinux-shell", "setBarPosition", edge), edge)
                area(edge)
            end
            local function no_dock()
                T.ok(P.run({ binary, "menu", "ping" }, opts).code ~= 0, "dock still responded")
            end

            local dock = spawn(start)
            ready(dock)
            T.ok(isfile(layout) and isfile(settings), "dock did not seed shared settings")
            area("top")
            T.eq(shell_call("menu", "ping"), "ok")
            T.contains(shell_call("menu", "status"), "owner=tam-dock")
            panel("tamlinux.panels", "fred.clock")
            position("bottom")
            position("top")
            local controls = ('"fred.keyboard",'):rep(31) .. '"fred.keyboard"'
            P.write(layout .. ".tmp", ([[{"layout":{"left":[%s],"center":[%s],"right":[%s]},
              "centerAnchor":"fred.keyboard","position":"top"}]]):format(controls, controls, controls))
            assert(os.rename(layout .. ".tmp", layout))
            for _, edge in ipairs({ "bottom", "top", "bottom", "top" }) do position(edge) end
            local expected_layout, expected_settings = P.read(layout), P.read(settings)
            local socket = D.command({ "find", env.XDG_RUNTIME_DIR .. "/tam-dock", "-name", "*.sock", "-type", "s", "-print", "-quit" })
            T.ok(socket ~= "", "dock had no control socket before SIGTERM")
            D.stop(dock, 0)
            T.eq(P.run({ "test", "-e", socket }).code, 1)
            no_dock()
            area("full")
            dock = spawn(start)
            ready(dock)
            T.eq(P.read(layout), expected_layout)
            T.eq(P.read(settings), expected_settings)
            area("top")
            T.eq(shell_call("menu", "ping"), "ok")
            panel("tamlinux.panels", "fred.clock")
            D.stop(dock, 0)
        end, { env = env })
    end)
end)

local ok = S.run({})
os.exit(ok and 0 or 1)
