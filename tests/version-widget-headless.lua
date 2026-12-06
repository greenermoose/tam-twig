local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("version-widget-headless")

local function stage_prefix(runtime)
    local prefix = runtime .. "/prefix"
    local bin_dir = prefix .. "/bin"
    local share_dir = prefix .. "/share/tamlinux"
    local cwd = runtime .. "/cwd"
    D.checked({ "mkdir", "-p", bin_dir, share_dir, cwd })
    local staged = bin_dir .. "/tam-dock"
    D.checked({ "cp", binary, staged })
    D.checked({ "chmod", "+x", staged })
    P.write(share_dir .. "/version-notes.txt", table.concat({
        "Tamlinux 0.7.22-a version notes",
        "",
        "- Staged prefix notes resolved without TAMLINUX_VERSION_NOTES.",
        "- Second bullet item wrapped",
        "  across two lines.",
        "",
    }, "\n"))
    local menu_path = runtime .. "/menu.jsonc"
    P.write(menu_path, P.read("tests/menu.jsonc"))
    return staged, menu_path, cwd
end

S.test("staged prefix stock layout, milestone settings, and both bar edges", function()
    local pane = D.command({ "realpath", D.pane() })
    local stock = P.read("data/dock-layout.json")
    T.with_tempdir(function(runtime)
        local staged, menu_path, cwd = stage_prefix(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })

        -- Deliberately unset TAMLINUX_VERSION_NOTES so tam-dock resolves
        -- <prefix>/share/tamlinux/version-notes.txt via /proc/self/exe.
        env.TAMLINUX_VERSION_NOTES = nil
        env.TAMLINUX_VERSION = "0.7.22-a"
        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        env.TAMLINUX_DOCK_ROW_LOG = runtime .. "/rows.log"
        P.write(env.TAMLINUX_BAR_LAYOUT, stock)

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "500x480@60", position = "1920x0", scale = 1.25 }
]], 2, function(henv, spawn)
            henv.TAMLINUX_VERSION_NOTES = nil
            henv.TAMLINUX_VERSION = "0.7.22-a"
            henv.TAMLINUX_BAR_LAYOUT = env.TAMLINUX_BAR_LAYOUT
            henv.TAMLINUX_DOCK_ROW_LOG = env.TAMLINUX_DOCK_ROW_LOG
            henv.HOME = env.HOME
            henv.XDG_CONFIG_HOME = env.XDG_CONFIG_HOME
            henv.XDG_CACHE_HOME = env.XDG_CACHE_HOME
            henv.XDG_STATE_HOME = env.XDG_STATE_HOME
            henv.XDG_DATA_HOME = env.XDG_DATA_HOME
            local opts = { env = henv, clear_env = true, cwd = cwd, timeout = 5 }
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

            -- Panel routing on top edge with staged prefix notes
            T.eq(call("shell", "toggle", "fred.tamversion"), "ok")
            T.eq(call("shell", "hide", "fred.tamversion"), "ok")
            T.eq(call("shell", "summon", "fred.tamversion"), "ok")
            T.eq(call("shell", "hide", "fred.tamversion"), "ok")

            -- Exercise live settings.json updates: matching, non-matching, malformed, cleared
            local settings_path = shell_cfg .. "/settings.json"
            for _, body in ipairs({
                '{"version":1,"entries":{"fred.tamversion":{"milestoneVersion":"0.7.22"}}}\n',
                '{"version":1,"entries":{"fred.tamversion":{"milestoneVersion":"0.7.21"}}}\n',
                '{"version":1,"entries":{"fred.tamversion":{"milestoneVersion":123}}}\n',
                '{"version":1,"entries":{}}\n',
            }) do
                P.write(settings_path, body)
                T.eq(call("shell", "toggle", "fred.tamversion"), "ok")
                T.eq(call("shell", "hide", "fred.tamversion"), "ok")
            end

            -- Verify narrow-output Overflow row choice logged
            local rows = D.wait_until(function()
                local text = P.read(henv.TAMLINUX_DOCK_ROW_LOG)
                if text and text:find("HEADLESS-2", 1, true) then return text end
            end, 5)
            T.ok(rows, "narrow output did not log Overflow row choice")

            -- Switch to bottom edge and verify version panel routing again
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "bottom"
            end, 5), "bottom-edge work areas did not appear")
            T.eq(call("shell", "toggle", "fred.tamversion"), "ok")
            T.eq(call("shell", "hide", "fred.tamversion"), "ok")
            T.eq(call("shell", "setBarPosition", "top"), "top")
        end)
    end)
end)

S.test("existing user layout and unknown version identity fallback", function()
    local pane = D.command({ "realpath", D.pane() })
    T.with_tempdir(function(runtime)
        local staged, menu_path, cwd = stage_prefix(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })

        -- Existing custom user layout with fred.tamversion before fred.clock
        local layout_path = shell_cfg .. "/layout.json"
        P.write(layout_path, [[{
  "centerAnchor": "fred.clock",
  "position": "top",
  "layout": {
    "left": ["fred.workspaces"],
    "center": [{ "id": "fred.tamversion" }, { "id": "fred.clock" }],
    "right": ["tamlinux.network", "tamlinux.audio", "tamlinux.power"]
  }
}
]])
        P.write(shell_cfg .. "/settings.json",
            '{"version":1,"entries":{"fred.tamversion":{"milestoneVersion":"0.7.22"}}}\n')

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1280x720@60", position = "0x0", scale = 1.0 }
]], 1, function(henv, spawn)
            henv.TAMLINUX_VERSION = nil
            henv.TAMLINUX_VERSION_NOTES = nil
            henv.TAMLINUX_BAR_LAYOUT = layout_path
            henv.HOME = env.HOME
            henv.XDG_CONFIG_HOME = env.XDG_CONFIG_HOME
            henv.XDG_CACHE_HOME = env.XDG_CACHE_HOME
            henv.XDG_STATE_HOME = env.XDG_STATE_HOME
            henv.XDG_DATA_HOME = env.XDG_DATA_HOME
            local opts = { env = henv, clear_env = true, cwd = cwd, timeout = 5 }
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
            end, 5), "staged tam-dock did not start with user layout")

            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
            end, 5), "user layout top-edge work area did not appear")

            T.eq(call("shell", "toggle", "fred.tamversion"), "ok")
            T.eq(call("shell", "hide", "fred.tamversion"), "ok")
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
            end, 5), "user layout bottom-edge work area did not appear")
            T.eq(call("shell", "toggle", "fred.tamversion"), "ok")
            T.eq(call("shell", "hide", "fred.tamversion"), "ok")
        end)
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
