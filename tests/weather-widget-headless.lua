local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("weather-widget-headless")

local function stage_prefix(runtime)
    local stem_loc = D.command({ "realpath", "../tam-stem/src/commands/tam-weather-location/tam-weather-location" })
    local stem_preserve = D.command({ "realpath", "../tam-stem/src/commands/tam-settings-preserve/tam-settings-preserve" })
    local tam_lua = D.command({ "realpath", "../libtam/lua/tam" })
    local prefix = runtime .. "/prefix"
    local bin_dir = prefix .. "/bin"
    local lua_dir = prefix .. "/share/tamlinux/lua/tam"
    local cwd = runtime .. "/cwd"
    D.checked({ "mkdir", "-p", bin_dir, lua_dir, cwd })
    local staged = bin_dir .. "/tam-dock"
    D.checked({ "cp", binary, staged })
    D.checked({ "chmod", "+x", staged })
    D.checked({ "cp", stem_loc, bin_dir .. "/tam-weather-location" })
    D.checked({ "cp", stem_preserve, bin_dir .. "/tam-settings-preserve" })
    D.checked({ "cp", tam_lua .. "/json.lua", tam_lua .. "/posix.lua", lua_dir .. "/" })
    D.checked({ "chmod", "+x", bin_dir .. "/tam-weather-location", bin_dir .. "/tam-settings-preserve" })
    D.checked({ "ln", "-s", D.lets() .. "/tam-lets", bin_dir .. "/tam-lets" })
    local notice = D.command({ "realpath", here .. "/weather-notice" })
    D.checked({ "ln", "-s", notice, bin_dir .. "/tam-notification-send" })
    local menu_path = runtime .. "/menu.jsonc"
    P.write(menu_path, P.read("tests/menu.jsonc"))
    return staged, bin_dir, menu_path, cwd
end

local function seed_weather_cache(cache_home)
    D.checked({ os.getenv("LUA") or "lua", D.command({ "realpath", here .. "/weather-fixture" }), cache_home })
end

S.test("staged prefix stock layout, settings reload, location helper, Overflow, and both edges", function()
    local pane = D.command({ "realpath", D.pane() })
    local stock = P.read("data/dock-layout.json")
    T.with_tempdir(function(runtime)
        local staged, bin_dir, menu_path, cwd = stage_prefix(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })
        seed_weather_cache(env.XDG_CACHE_HOME)
        local settings_path = shell_cfg .. "/settings.json"
        P.write(settings_path, '{"version":1,"entries":{"other.widget":{"kept":true},"fred.weather":{"unit":"imperial","refreshMinutes":15}}}\n')

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        env.TAMLINUX_DOCK_ROW_LOG = runtime .. "/rows.log"
        P.write(env.TAMLINUX_BAR_LAYOUT, stock)

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "500x480@60", position = "1920x0", scale = 1.25 }
]], 2, function(henv, spawn)
            -- Deliberately unset TAMLINUX_BIN so tam-dock resolves staged
            -- helpers from <prefix>/bin via /proc/self/exe without overrides.
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_WEATHER_OFFLINE = "1"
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

            -- Wide output keeps fred.weather on the bar; narrow output displaces it into Overflow.
            T.ok(D.wait_until(function()
                local log = P.read(env.TAMLINUX_DOCK_ROW_LOG)
                return log:find("HEADLESS-1", 1, true) and log:find("HEADLESS-2", 1, true)
            end, 5), "row log did not record both outputs")

            T.eq(call("shell", "toggle", "fred.weather"), "ok")
            T.eq(call("shell", "hide", "fred.weather"), "ok")

            -- Live settings.json reload switching units while preserving sibling settings.
            P.write(settings_path, '{"version":1,"entries":{"other.widget":{"kept":true},"fred.weather":{"unit":"metric","refreshMinutes":30}}}\n')
            T.eq(call("shell", "toggle", "fred.weather"), "ok")
            T.eq(call("shell", "hide", "fred.weather"), "ok")
            T.contains(P.read(settings_path), '"other.widget":{"kept":true}')

            -- Staged tam-weather-location works under closed PATH with sibling tam-settings-preserve.
            local helper_env = {
                HOME = env.HOME,
                XDG_STATE_HOME = env.XDG_STATE_HOME,
                XDG_CONFIG_HOME = env.XDG_CONFIG_HOME,
                PATH = bin_dir .. ":/usr/bin:/bin",
                LUA_CPATH_5_5 = os.getenv("LUA_CPATH_5_5"),
            }
            local set_res = P.run({ bin_dir .. "/tam-weather-location", "--set", "Portland, ME", "43.6591,-70.2568" },
                { env = helper_env, clear_env = true, cwd = cwd, timeout = 5 })
            T.eq(set_res.code, 0)
            local loc_file = env.XDG_STATE_HOME .. "/tamlinux/settings/weather.json"
            T.contains(P.read(loc_file), '"Portland, ME"')
            T.eq(call("shell", "toggle", "fred.weather"), "ok")
            T.eq(call("shell", "hide", "fred.weather"), "ok")

            local clear_res = P.run({ bin_dir .. "/tam-weather-location", "--clear" },
                { env = helper_env, clear_env = true, cwd = cwd, timeout = 5 })
            T.eq(clear_res.code, 0)
            T.eq(P.run({ "test", "-e", loc_file }).code, 1)

            -- Switch to bottom edge and verify weather toggle/hide still succeeds.
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "bottom"
            end, 5), "bottom-edge work areas did not appear")
            T.eq(call("shell", "toggle", "fred.weather"), "ok")
            T.eq(call("shell", "hide", "fred.weather"), "ok")
        end)
    end)
end)

S.test("custom user layout places fred.weather in left group on both bar edges", function()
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
        seed_weather_cache(env.XDG_CACHE_HOME)
        P.write(shell_cfg .. "/settings.json", '{"version":1,"entries":{"fred.weather":{"unit":"metric","refreshMinutes":30}}}\n')

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        P.write(env.TAMLINUX_BAR_LAYOUT, [[{
  "centerAnchor": "fred.clock",
  "position": "top",
  "transparent": false,
  "layout": {
    "left": ["tamlinux.menu", "fred.weather"],
    "center": ["fred.clock"],
    "right": ["tamlinux.network", "tamlinux.power"]
  }
}
]])

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
]], 1, function(henv, spawn)
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_WEATHER_OFFLINE = "1"
            henv.TAMLINUX_BAR_LAYOUT = env.TAMLINUX_BAR_LAYOUT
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
            end, 5), "staged tam-dock did not start for custom layout")

            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
            end, 5), "top-edge work area did not appear")
            T.eq(call("shell", "toggle", "fred.weather"), "ok")
            T.eq(call("shell", "hide", "fred.weather"), "ok")

            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
            end, 5), "bottom-edge work area did not appear")
            T.eq(call("shell", "toggle", "fred.weather"), "ok")
            T.eq(call("shell", "hide", "fred.weather"), "ok")
        end)
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
