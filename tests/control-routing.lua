local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = assert(arg[1], "expected tam-dock binary")
local S = T.suite("control-routing")
S.test("menu, panel, bar and indicator routing", function()
    T.with_tempdir(function(runtime)
        D.headless(runtime, "", 1, function(env, spawn)
            local config = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
            D.checked({ "mkdir", "-p", config })
            env.TAMLINUX_BIN = D.lets()
            env.TAMLINUX_BAR_LAYOUT = config .. "/layout.json"
            P.write(env.TAMLINUX_BAR_LAYOUT, [[{
  "centerAnchor": "fred.clock",
  "position": "top",
  "transparent": false,
  "layout": {
    "left": ["tamlinux.menu", "fred.weather"],
    "center": ["fred.clock"],
    "right": ["tamlinux.network", "tamlinux.audio", "tamlinux.power"]
  }
}
]])
            spawn({ binary, "--menu", "tests/menu.jsonc", "--menu-control" })
            local opts = { env = env, clear_env = true, timeout = 5 }
            local function call(...)
                return D.command({ binary, ... }, opts)
            end
            T.ok(D.wait_until(function()
                return P.run({ binary, "menu", "ping" }, opts).code == 0
            end, 5), "dock menu server did not start")
            T.eq(call("menu", "ping"), "ok")
            T.eq(call("menu", "refresh"), "ok")
            T.contains(call("menu", "status"), "owner=tam-dock")

            T.eq(call("menu", "summon", "root"), "ok")
            T.eq(call("menu", "toggle", "root"), "ok")
            T.eq(call("menu", "close"), "ok")

            T.eq(call("shell", "refreshIndicators"), "1")
            T.eq(call("shell", "toggle", "fred.clock"), "ok")
            T.eq(call("shell", "hide", "fred.clock"), "ok")
            T.eq(call("shell", "toggle", "fred.weather"), "ok")
            T.eq(call("shell", "hide", "fred.weather"), "ok")
            T.eq(call("shell", "call", "fred.weather", "refresh"), "ok")
            T.eq(call("shell", "call", "fred.weather", "nonsense"), "unknown")
            T.eq(call("shell", "toggle", "fred.tides"), "ok")
            T.eq(call("shell", "hide", "fred.tides"), "ok")
            T.eq(call("shell", "toggle", "fred.keyboard"), "ok")
            T.eq(call("shell", "hide", "fred.keyboard"), "ok")
            T.eq(call("shell", "toggle", "fred.agents"), "ok")
            T.eq(call("shell", "call", "fred.agents", "next"), "ok")
            T.eq(call("shell", "call", "fred.agents", "refresh"), "ok")
            T.eq(call("shell", "hide", "fred.agents"), "ok")
            T.eq(call("shell", "toggle", "fred.sysinfo"), "ok")
            T.eq(call("shell", "call", "fred.sysinfo", "refresh"), "ok")
            T.eq(call("shell", "hide", "fred.sysinfo"), "ok")
            T.eq(call("shell", "toggle", "fred.tamversion"), "ok")
            T.eq(call("shell", "hide", "fred.tamversion"), "ok")
            T.eq(call("shell", "toggle", "fred.monitor"), "ok")
            T.eq(call("shell", "hide", "fred.monitor"), "ok")
            T.eq(call("shell", "toggle", "tamlinux.display"), "ok")
            T.eq(call("shell", "hide", "tamlinux.display"), "ok")
            T.eq(call("shell", "summon", "tamlinux.disk-speedtest"), "ok")
            T.eq(call("shell", "hide", "tamlinux.disk-speedtest"), "ok")

            T.eq(call("shell", "togglePanelAt", "right", "1"), "tamlinux.network")
            T.eq(call("shell", "hide", "tamlinux.network"), "ok")
            T.eq(call("shell", "togglePanelAt", "right", "9"), "unknown")

            T.eq(call("shell", "call", "tamlinux.power", "togglePercentage"), "ok")
            T.eq(call("shell", "call", "tamlinux.network", "showQr"), "ok")
            T.eq(call("shell", "call", "tamlinux.network", "speedTest"), "ok")
            T.eq(call("shell", "hide", "tamlinux.network"), "ok")
            T.eq(call("shell", "call", "tamlinux.network", "bogus"), "unknown")

            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.contains(P.read(env.TAMLINUX_BAR_LAYOUT), '"position": "bottom"')
            T.eq(call("shell", "setBarPosition", "top"), "top")
            T.eq(call("shell", "setBarPosition", "left"), "unknown")
            -- A position that cannot be saved is an error, and the bar stays.
            local shell_dir = config
            D.checked({ "chmod", "500", shell_dir })
            local refused = P.run({ binary, "shell", "setBarPosition", "bottom" }, opts)
            D.checked({ "chmod", "700", shell_dir })
            T.ok(refused.code ~= 0, "a failed save must not report success")
            T.contains(P.read(env.TAMLINUX_BAR_LAYOUT), '"position": "top"')

            T.eq(call("shell", "toggleBarTransparency"), "transparent")
            T.contains(P.read(env.TAMLINUX_BAR_LAYOUT), '"transparent": true')
            T.eq(call("shell", "toggleBarTransparency"), "opaque")

            T.eq(call("shell", "setBar", "off"), "hidden")
            T.eq(P.run({ "test", "-f", env.HOME .. "/.local/state/tamlinux/toggles/bar-off" }).code, 0)
            T.eq(call("shell", "toggleBar"), "shown")
            T.eq(P.run({ "test", "-f", env.HOME .. "/.local/state/tamlinux/toggles/bar-off" }).code, 1)
        end)
    end)
end)
S.test("the first move saves a layout file", function()
    T.with_tempdir(function(runtime)
        D.headless(runtime, "", 1, function(env, spawn, pane)
            env.TAMLINUX_BAR_LAYOUT = runtime .. "/shell/layout.json"
            local opts = { env = env, clear_env = true, timeout = 5 }
            spawn({ binary, "--menu", "tests/menu.jsonc", "--menu-control" })
            T.ok(D.wait_until(function()
                return P.run({ binary, "menu", "ping" }, opts).code == 0
            end, 5), "dock menu server did not start")
            local function area()
                return D.work_area(D.checked({ pane, "msg", "-S", env.TAM_PANE_SOCKET, "monitors" }, opts),
                    "HEADLESS-1", 34)
            end
            T.ok(D.wait_until(function() return area() == "top" end, 5), "the dock did not start at the top")
            for _, edge in ipairs({ "bottom", "top" }) do
                T.eq(D.command({ binary, "shell", "setBarPosition", edge }, opts), edge)
                T.contains(P.read(env.TAMLINUX_BAR_LAYOUT), '"position": "' .. edge .. '"')
                T.ok(D.wait_until(function() return area() == edge end, 5), "the dock did not move to the " .. edge)
            end
        end)
    end)
end)
local ok = S.run()
os.exit(ok and 0 or 1)
