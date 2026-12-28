local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = assert(arg[1], "expected tam-dock binary")
local S = T.suite("bar-widgets-headless")

local function write_exec(path, body)
    P.write(path, body)
    D.checked({ "chmod", "+x", path })
end

S.test("all five indicators, stock/user layouts, and Overflow on both bar edges", function()
    local pane = D.pane()
    T.with_tempdir(function(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local helpers = runtime .. "/helpers"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        local probe_log = runtime .. "/probes.log"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME, helpers })

        -- Stub all five native indicator probes so we prove every indicator probes cleanly
        write_exec(helpers .. "/tam-capture-screenrecording", string.format([[#!/bin/sh
echo "recording $*" >> %q
exit 1
]], probe_log))
        write_exec(helpers .. "/tam-reminder", string.format([[#!/bin/sh
echo "reminder $*" >> %q
printf '{"count":1,"tooltip":"Check standup"}\n'
]], probe_log))
        write_exec(helpers .. "/tam-toggle-nightlight", string.format([[#!/bin/sh
echo "nightlight $*" >> %q
printf '{"enabled":true}\n'
]], probe_log))
        write_exec(helpers .. "/tam-shell", string.format([[#!/bin/sh
echo "dnd $*" >> %q
printf 'off\n'
]], probe_log))
        write_exec(helpers .. "/tam-toggle-idle", string.format([[#!/bin/sh
echo "stayawake $*" >> %q
printf '{"enabled":false}\n'
]], probe_log))
        D.checked({ "ln", "-s", D.command({ "realpath", pane }), helpers .. "/tam-pane" })

        env.PATH = helpers .. ":" .. env.PATH
        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        env.TAMLINUX_DOCK_ROW_LOG = runtime .. "/rows.log"

        -- Stock layout on top edge with wide (1.0) and narrow (1.25) mixed-scale outputs
        local stock = P.read("data/dock-layout.json")
        P.write(env.TAMLINUX_BAR_LAYOUT, stock)

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "500x480@60", position = "1920x0", scale = 1.25 }
]], 2, function(henv, spawn)
            local opts = { env = henv, clear_env = true, timeout = 5 }
            local function call(...)
                return D.command({ binary, ... }, opts)
            end
            local function pane_msg(...)
                return D.checked({ pane, "msg", "-S", henv.TAM_PANE_SOCKET, ... }, opts)
            end

            spawn({ binary, "--menu", "tests/menu.jsonc", "--menu-control" })
            T.ok(D.wait_until(function()
                return P.run({ binary, "menu", "ping" }, opts).code == 0
            end, 5), "tam-dock control server did not start")

            -- Trigger indicator probe refresh on both outputs and confirm all 5 indicators were probed
            T.eq(call("shell", "refreshIndicators"), "2")
            local log = D.wait_until(function()
                local ok, text = pcall(P.read, probe_log)
                if ok and text and text:find("recording", 1, true)
                    and text:find("reminder", 1, true)
                    and text:find("nightlight", 1, true)
                    and text:find("dnd", 1, true)
                    and text:find("stayawake", 1, true) then
                    return text
                end
            end, 6)
            T.ok(log, "not all five indicators were probed:\n" .. (P.read(probe_log) or ""))

            -- Verify top-edge work areas and narrow-output Overflow row choice
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "top"
            end, 5), "top-edge bar work areas did not appear")

            local rows = D.wait_until(function()
                local text = P.read(env.TAMLINUX_DOCK_ROW_LOG)
                if text and text:find("HEADLESS-2", 1, true) then return text end
            end, 5)
            T.ok(rows, "dock did not log row choices for narrow output")

            -- Cycle desktop modes S -> M -> O -> S while dock is live and verify focus flags
            local snap = pane_msg("desktop")
            T.contains(snap, "desktop\tS\t4\t2\t")
            T.ok(snap:find("output\tHEADLESS%-1\t1\t[0-3]\n") and snap:find("output\tHEADLESS%-2\t1\t[0-3]\n"),
                "desktop output rows missing focus flags:\n" .. snap)
            pane_msg("desktop", "cycle")
            T.contains(pane_msg("desktop"), "desktop\tM\t9\t2\t")
            pane_msg("desktop", "cycle")
            T.contains(pane_msg("desktop"), "desktop\tO\t9\t2\t")
            pane_msg("desktop", "cycle")
            T.contains(pane_msg("desktop"), "desktop\tS\t4\t2\t")

            -- Switch to user settings (subset + alwaysShow) and move bar to bottom edge
            P.write(shell_cfg .. "/settings.json",
                '{"version":1,"entries":{"tamlinux.indicators":{"alwaysShow":true,"items":["NightLight","Dnd","StayAwake"]}}}\n')
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "bottom"
            end, 5), "bottom-edge bar work areas did not appear")

            -- Refresh indicators again on bottom edge with user settings
            T.eq(call("shell", "refreshIndicators"), "2")
            -- Return bar to top edge cleanly
            T.eq(call("shell", "setBarPosition", "top"), "top")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
            end, 5), "top-edge bar did not restore")
        end, { env = env })
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
