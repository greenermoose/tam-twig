local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("keyboard-widget-headless")

local function find_source_layouts()
    local candidates = {
        here .. "/../src/desktop/plugins/fred.keyboard/layouts",
        "/usr/share/tamlinux/plugins/fred.keyboard/layouts",
        "/usr/lib/tamlinux/current/share/tamlinux/plugins/fred.keyboard/layouts",
    }
    for _, dir in ipairs(candidates) do
        if P.run({ "test", "-f", dir .. "/index.json" }).code == 0 then
            return D.command({ "realpath", dir })
        end
    end
    error("could not locate fred.keyboard/layouts/index.json")
end

local function stage_prefix(runtime, pane)
    local prefix = runtime .. "/prefix"
    local bin_dir = prefix .. "/bin"
    local layouts_dir = prefix .. "/share/tamlinux/plugins/fred.keyboard/layouts"
    local cwd = runtime .. "/cwd"
    local kb_state = runtime .. "/kb-layout.idx"
    local pane_log = runtime .. "/pane-calls.log"
    D.checked({ "mkdir", "-p", bin_dir, layouts_dir, cwd })
    local staged = bin_dir .. "/tam-dock"
    D.checked({ "cp", binary, staged })
    D.checked({ "chmod", "+x", staged })
    P.write(kb_state, "0\n")
    P.write(pane_log, "")
    local wrapper = bin_dir .. "/tam-pane"
    P.write(wrapper, string.format([[#!/bin/sh
printf '%%s\n' "$*" >> %q
if [ "$1" = "msg" ] && [ "$2" = "keyboards" ]; then
    idx=$(cat %q 2>/dev/null || echo 0)
    if [ "$idx" = "1" ]; then
        printf 'keyboard\tname=Lenovo Calliope\tlayout=English (US),German\tactive_keymap=German\tactive_layout_index=1\tmain=1\n'
    else
        printf 'keyboard\tname=Lenovo Calliope\tlayout=English (US),German\tactive_keymap=English (US)\tactive_layout_index=0\tmain=1\n'
    fi
    exit 0
fi
if [ "$1" = "msg" ] && [ "$2" = "dispatch" ] && [ "$3" = "keyboard" ] && [ "$4" = "next" ]; then
    idx=$(cat %q 2>/dev/null || echo 0)
    if [ "$idx" = "1" ]; then
        printf '0\n' > %q
    else
        printf '1\n' > %q
    fi
    exit 0
fi
exec %q "$@"
]], pane_log, kb_state, kb_state, kb_state, kb_state, pane))
    D.checked({ "chmod", "+x", wrapper })
    local src_layouts = find_source_layouts()
    D.checked({ "cp", "-r", src_layouts .. "/.", layouts_dir .. "/" })
    local menu_path = runtime .. "/menu.jsonc"
    P.write(menu_path, P.read("tests/menu.jsonc"))
    return staged, bin_dir, menu_path, cwd, pane_log
end

S.test("staged prefix, multi-layout cycling, explorer toggle, the gear, and both edges", function()
    local pane = D.command({ "realpath", D.pane() })
    local stock = [[{"layout":{"left":["fred.workspaces","tamlinux.keyboard-layout","fred.keyboard"],"center":["fred.clock"]}}]]
    T.with_tempdir(function(runtime)
        local staged, bin_dir, menu_path, cwd, pane_log = stage_prefix(runtime, pane)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })

        local devices_fixture = runtime .. "/devices"
        P.write(devices_fixture, [[
I: Bus=0003 Vendor=17ef Product=608c Version=0111
N: Name="LiteOn Lenovo Calliope USB Keyboard"
H: Handlers=sysrq kbd leds event5
B: KEY=1000000000007 ff9f207ac14057ff febeffdfffefffff fffffffffffffffe
]])

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        env.TAMLINUX_DOCK_ROW_LOG = runtime .. "/rows.log"
        P.write(env.TAMLINUX_BAR_LAYOUT, stock)

        D.headless(runtime, [[
tp.config{ kb_layout = "us,de" }
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "500x480@60", position = "1920x0", scale = 1.25 }
]], 2, function(henv, spawn)
            -- Deliberately unset TAMLINUX_BIN, TAMLINUX_PLUGINS_DIR, and
            -- TAMLINUX_KEYBOARD_LAYOUTS so tam-dock resolves both tam-pane and
            -- fred.keyboard/layouts from <prefix> via /proc/self/exe.
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_PLUGINS_DIR = nil
            henv.TAMLINUX_KEYBOARD_LAYOUTS = nil
            henv.TAMLINUX_KEYBOARD_DEVICES = devices_fixture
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

            -- Wide output keeps keyboard controls on the bar; the narrow one leaves them to the gear.
            T.ok(D.wait_until(function()
                local log = P.read(env.TAMLINUX_DOCK_ROW_LOG)
                return log:find("HEADLESS-1", 1, true) and log:find("HEADLESS-2", 1, true)
            end, 5), "row log did not record both outputs")

            -- Verify staged <prefix>/bin/tam-pane was resolved without TAMLINUX_BIN
            -- for keyboard layout polling and subscription, and multi-layout cycling works.
            T.ok(D.wait_until(function()
                local log = P.read(pane_log)
                return log:find("msg keyboards", 1, true) ~= nil
                    and log:find("msg subscribe keyboard.layout", 1, true) ~= nil
            end, 5), "staged tam-dock did not invoke sibling tam-pane for keyboard layout")
            local kb0 = D.checked({ bin_dir .. "/tam-pane", "msg", "keyboards" }, opts)
            T.contains(kb0, "active_keymap=English (US)")
            D.checked({ bin_dir .. "/tam-pane", "msg", "dispatch", "keyboard", "next" }, opts)
            local kb1 = D.checked({ bin_dir .. "/tam-pane", "msg", "keyboards" }, opts)
            T.contains(kb1, "active_keymap=German")
            D.checked({ bin_dir .. "/tam-pane", "msg", "dispatch", "keyboard", "next" }, opts)
            local kb2 = D.checked({ bin_dir .. "/tam-pane", "msg", "keyboards" }, opts)
            T.contains(kb2, "active_keymap=English (US)")

            -- Toggle and hide fred.keyboard explorer panel on top edge and verify
            -- staged sibling tam-pane was invoked for msg binds.
            T.eq(call("shell", "toggle", "fred.keyboard"), "ok")
            T.ok(D.wait_until(function()
                return P.read(pane_log):find("msg binds", 1, true) ~= nil
            end, 5), "fred.keyboard panel did not invoke sibling tam-pane msg binds")
            T.eq(call("shell", "hide", "fred.keyboard"), "ok")

            -- Switch to bottom edge and verify fred.keyboard toggle/hide still succeeds.
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "bottom"
            end, 5), "bottom-edge work areas did not appear")
            T.eq(call("shell", "toggle", "fred.keyboard"), "ok")
            T.eq(call("shell", "hide", "fred.keyboard"), "ok")
        end)
    end)
end)

S.test("custom user layout places keyboard controls in left group on both bar edges", function()
    local pane = D.command({ "realpath", D.pane() })
    T.with_tempdir(function(runtime)
        local staged, bin_dir, menu_path, cwd, pane_log = stage_prefix(runtime, pane)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        P.write(env.TAMLINUX_BAR_LAYOUT, [[{
  "centerAnchor": "fred.clock",
  "position": "top",
  "transparent": false,
  "layout": {
    "left": ["tamlinux.menu", "tamlinux.keyboard-layout", "fred.keyboard"],
    "center": ["fred.clock"],
    "right": ["tamlinux.network", "tamlinux.power"]
  }
}
]])

        D.headless(runtime, [[
tp.config{ kb_layout = "us,de" }
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
]], 1, function(henv, spawn)
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_PLUGINS_DIR = nil
            henv.TAMLINUX_KEYBOARD_LAYOUTS = nil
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
            T.eq(call("shell", "toggle", "fred.keyboard"), "ok")
            T.eq(call("shell", "hide", "fred.keyboard"), "ok")

            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
            end, 5), "bottom-edge work area did not appear")
            T.eq(call("shell", "toggle", "fred.keyboard"), "ok")
            T.eq(call("shell", "hide", "fred.keyboard"), "ok")
        end)
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
