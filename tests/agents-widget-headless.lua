local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("agents-widget-headless")

local function find_updater()
    local candidates = {
        here .. "/../../tam-lets/src/plugins/fred.agents/bin/tam-agent-usage-update",
    }
    for _, path in ipairs(candidates) do
        if P.run({ "test", "-x", path }).code == 0 then
            return D.command({ "realpath", path })
        end
    end
    error("could not locate fred.agents/bin/tam-agent-usage-update")
end

local function stage_prefix(runtime)
    local prefix = runtime .. "/prefix"
    local bin_dir = prefix .. "/bin"
    local plugin_bin = prefix .. "/share/tamlinux/plugins/fred.agents/bin"
    local cwd = runtime .. "/cwd"
    local collector_log = runtime .. "/collectors.log"
    local launch_log = runtime .. "/launch.log"
    D.checked({ "mkdir", "-p", bin_dir, plugin_bin, cwd })
    local staged = bin_dir .. "/tam-dock"
    D.checked({ "cp", binary, staged })
    D.checked({ "chmod", "+x", staged })
    -- A copy, so the applet finds its collectors in this prefix.
    D.checked({ "cp", D.lets() .. "/tam-lets", bin_dir .. "/tam-lets" })
    P.write(collector_log, "")
    P.write(launch_log, "")

    -- Stage the real tam-agent-usage-update helper from this repository.
    local updater_src = find_updater()
    local updater_dst = plugin_bin .. "/tam-agent-usage-update"
    D.checked({ "cp", updater_src, updater_dst })
    D.checked({ "chmod", "+x", updater_dst })

    -- Stage stub collectors: succeeding claude and cursor, plus failing broken.
    P.write(plugin_bin .. "/tam-agent-usage-claude", string.format([[#!/bin/sh
printf 'claude %%s\n' "$*" >> %q
cat <<'EOF'
{"schemaVersion":1,"id":"claude","name":"Claude","ready":true,"tierLabel":"max","hasLocalStats":true,"hasPromptStats":true,"tokensAvailable":true,"todayPrompts":10,"todaySessions":2,"todayTotalTokens":1000,"totalPrompts":100,"totalSessions":20,"activeDays":2,"activeDates":["2026-11-29","2026-11-30"],"limits":[{"label":"Session (5-hour)","percent":0.42,"resetsAt":"2099-01-01T12:00:00Z"}],"balance":{"remaining":25.0,"funded":50.0,"spent":25.0,"currency":"USD"}}
EOF
]], collector_log))
    D.checked({ "chmod", "+x", plugin_bin .. "/tam-agent-usage-claude" })

    P.write(plugin_bin .. "/tam-agent-usage-cursor", string.format([[#!/bin/sh
printf 'cursor %%s\n' "$*" >> %q
cat <<'EOF'
{"schemaVersion":1,"id":"cursor","name":"Cursor","ready":true,"tierLabel":"pro","scope":"device","hasLocalStats":true,"hasPromptStats":true,"tokensAvailable":false,"todayPrompts":5,"todaySessions":1,"totalPrompts":20,"totalSessions":4,"activeDays":2}
EOF
]], collector_log))
    D.checked({ "chmod", "+x", plugin_bin .. "/tam-agent-usage-cursor" })

    P.write(plugin_bin .. "/tam-agent-usage-broken", string.format([[#!/bin/sh
printf 'broken %%s\n' "$*" >> %q
echo "simulated collector failure" >&2
exit 1
]], collector_log))
    D.checked({ "chmod", "+x", plugin_bin .. "/tam-agent-usage-broken" })

    P.write(bin_dir .. "/tam-agent", string.format([[#!/bin/sh
printf '%%s\n' "$*" >> %q
]], launch_log))
    D.checked({ "chmod", "+x", bin_dir .. "/tam-agent" })

    local menu_path = runtime .. "/menu.jsonc"
    P.write(menu_path, P.read("tests/menu.jsonc"))
    return staged, menu_path, cwd, collector_log, launch_log
end

S.test("staged prefix stock layout, live updater, failed/disabled collectors, sync, the gear, and both edges", function()
    local pane = D.command({ "realpath", D.pane() })
    local stock = P.read("data/dock-layout.json")
    T.with_tempdir(function(runtime)
        local staged, menu_path, cwd, collector_log = stage_prefix(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        local usage_dir = env.XDG_STATE_HOME .. "/tamlinux/agents/usage"
        local sync_dir = runtime .. "/sync"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME, sync_dir })

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        env.TAMLINUX_DOCK_ROW_LOG = runtime .. "/rows.log"
        P.write(env.TAMLINUX_BAR_LAYOUT, stock)

        -- Pre-populate a peer snapshot and a hidden dotfile in sync_dir.
        P.write(sync_dir .. "/toughbook.json", [[{
  "deviceId": "toughbook",
  "providers": {
    "claude": {
      "providerName": "Claude",
      "scope": "device",
      "todayPrompts": 7,
      "todaySessions": 1,
      "todayTotalTokens": 500,
      "totalPrompts": 40,
      "totalSessions": 8,
      "activeDays": 2,
      "activeDates": ["2026-11-27", "2026-11-28"]
    },
    "antigravity": {
      "providerName": "Antigravity",
      "scope": "device",
      "tokensAvailable": false,
      "todayPrompts": 3,
      "todaySessions": 1,
      "totalPrompts": 12,
      "totalSessions": 4,
      "activeDays": 1
    }
  }
}
]])
        P.write(sync_dir .. "/.syncthing.ignored.json", '{"deviceId":"ghost","providers":{"ghost":{"todayPrompts":99}}}')

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "500x480@60", position = "1920x0", scale = 1.25 }
]], 2, function(henv, spawn)
            -- Deliberately unset TAMLINUX_BIN, TAMLINUX_PLUGINS_DIR, and
            -- TAMLINUX_AGENTS_OFFLINE so tam-dock resolves the staged plugin
            -- updater via /proc/self/exe and runs it live.
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_PLUGINS_DIR = nil
            henv.TAMLINUX_AGENTS_OFFLINE = nil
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

            -- Wait for staged tam-agent-usage-update to populate usage JSONs
            -- while tolerating the failing broken collector.
            T.ok(D.wait_until(function()
                return P.run({ "test", "-f", usage_dir .. "/claude.json" }).code == 0
                    and P.run({ "test", "-f", usage_dir .. "/cursor.json" }).code == 0
            end, 5), "staged tam-agent-usage-update did not write claude.json and cursor.json")
            T.eq(P.run({ "test", "-f", usage_dir .. "/broken.json" }).code, 1)

            T.ok(D.wait_until(function()
                local log = P.read(env.TAMLINUX_DOCK_ROW_LOG)
                return log:find("HEADLESS-1", 1, true) and log:find("HEADLESS-2", 1, true)
            end, 5), "row log did not record both wide and narrow outputs")

            -- Exercise fred.agents panel toggle, next, refresh, and hide on top edge.
            T.eq(call("shell", "toggle", "fred.agents"), "ok")
            T.ok(D.wait_until(function() return call("shell", "idle") == "ok" end, 5), "not settled")
            T.eq(call("shell", "call", "fred.agents", "next"), "ok")
            T.eq(call("shell", "hide", "fred.agents"), "ok")

            -- Enable sync settings and disable cursor in settings.json; verify
            -- local snapshot export (without limits/balance/disabled cursor)
            -- and --except cursor passed to the updater on forced refresh.
            P.write(collector_log, "")
            P.write(shell_cfg .. "/settings.json", string.format([[{
  "version": 1,
  "entries": {
    "fred.agents": {
      "refreshIntervalSec": 60,
      "syncMode": "On",
      "syncDir": %q,
      "syncFileName": "desktop-1",
      "syncDeviceId": "bosgame",
      "providers": {
        "cursor": { "enabled": false }
      }
    }
  }
}
]], sync_dir))

            local local_snap = sync_dir .. "/desktop-1.json"
            T.ok(D.wait_until(function()
                return P.run({ "test", "-f", local_snap }).code == 0
            end, 5), "sync did not write desktop-1.json")
            local snap_text = P.read(local_snap)
            T.contains(snap_text, '"deviceId":"bosgame"')
            T.contains(snap_text, '"claude"')
            T.eq(snap_text:find('"cursor"', 1, true), nil)
            T.eq(snap_text:find('"limits"', 1, true), nil)
            T.eq(snap_text:find('"balance"', 1, true), nil)

            T.eq(call("shell", "call", "fred.agents", "refresh"), "ok")
            T.ok(D.wait_until(function()
                return P.read(collector_log):find("claude --force", 1, true) ~= nil
            end, 5), "forced refresh did not invoke claude collector with --force")
            T.eq(P.read(collector_log):find("cursor --force", 1, true), nil)

            -- Switch to bottom edge and verify fred.agents toggle/hide still succeeds.
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "bottom"
            end, 5), "bottom-edge work areas did not appear")
            T.eq(call("shell", "toggle", "fred.agents"), "ok")
            T.eq(call("shell", "hide", "fred.agents"), "ok")
        end)
    end)
end)

S.test("custom user layout places fred.agents in left group on both bar edges", function()
    local pane = D.command({ "realpath", D.pane() })
    T.with_tempdir(function(runtime)
        local staged, menu_path, cwd = stage_prefix(runtime)
        -- A provider that answers slowly: the dock and the panel do not wait.
        local slow = runtime .. "/prefix/share/tamlinux/plugins/fred.agents/bin/tam-agent-usage-slow"
        P.write(slow, "#!/bin/sh\nexec sleep 6\n")
        D.checked({ "chmod", "+x", slow })
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        local usage_dir = env.XDG_STATE_HOME .. "/tamlinux/agents/usage"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        P.write(env.TAMLINUX_BAR_LAYOUT, [[{
  "centerAnchor": "fred.clock",
  "position": "top",
  "transparent": false,
  "layout": {
    "left": ["tamlinux.menu", "fred.agents"],
    "center": ["fred.clock"],
    "right": ["tamlinux.network", "tamlinux.power"]
  }
}
]])

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
]], 1, function(henv, spawn)
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_PLUGINS_DIR = nil
            henv.TAMLINUX_AGENTS_OFFLINE = nil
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
                    and P.run({ "test", "-f", usage_dir .. "/claude.json" }).code == 0
            end, 5), "top-edge work area and staged usage record did not appear")
            T.eq(call("shell", "toggle", "fred.agents"), "ok")
            T.ok(D.wait_until(function() return call("shell", "idle") == "ok" end, 2), "waited for a provider")
            T.eq(call("shell", "call", "fred.agents", "next"), "ok")
            T.eq(call("shell", "hide", "fred.agents"), "ok")

            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
            end, 5), "bottom-edge work area did not appear")
            T.eq(call("shell", "toggle", "fred.agents"), "ok")
            T.eq(call("shell", "hide", "fred.agents"), "ok")
        end)
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
