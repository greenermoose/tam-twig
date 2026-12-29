-- The bar marks the item whose panel is open, with Overflow standing in for
-- what a narrow bar displaced. Panels are opened by name here: the headless
-- compositor offers no virtual pointer.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local dock = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("selected-headless")

local RAISED, DANGER_BG = "#2a362d", "#40221c"
local LAYOUT = [[{"position":"top","centerAnchor":"fred.clock","layout":{"left":[],
  "center":["fred.clock"],
  "right":["fred.tides","tamlinux.tray","fred.tamversion","tamlinux.network","tamlinux.audio","fred.keyboard"]}}]]

local function with_dock(monitors, count, mode, fn)
    D.pane()
    T.with_tempdir(function(runtime)
        D.headless(runtime, monitors, count, function(env, spawn, pane)
            env.TAMLINUX_BIN = D.command({ "realpath", here .. "/bin" })
            env.PATH = "/usr/bin:/bin"
            env.TAMLINUX_BAR_LAYOUT = runtime .. "/layout.json"
            env.XDG_CONFIG_HOME = runtime .. "/config"
            D.checked({ "mkdir", "-p", runtime .. "/config/tamlinux/shell" })
            P.write(env.TAMLINUX_BAR_LAYOUT, LAYOUT)
            P.write(env.XDG_RUNTIME_DIR .. "/applet-mode", mode .. "\n")
            P.write(env.XDG_RUNTIME_DIR .. "/applet-log", "")
            local opts = { env = env, clear_env = true, timeout = 5 }
            D.checked({ here .. "/tray-fixture", runtime })
            env.TAMLINUX_TRAY_FIXTURE = runtime .. "/tray-fixture.json"
            local h = {}
            spawn({ dock, "--menu", here .. "/menu.jsonc", "--menu-control" })
            function h.shell(...) return D.command({ dock, "shell", ... }, opts) end
            function h.menu(...) return D.command({ dock, "menu", ... }, opts) end
            function h.selected() return h.shell("selected") end
            function h.wait(want)
                local ok = D.wait_until(function() return h.selected() == want end, 5)
                T.ok(ok, "wanted " .. want .. ", have " .. h.selected())
            end
            function h.idle() D.wait_until(function() return h.shell("idle") == "ok" end, 5) end
            function h.pixel(x, y)
                return D.command({ pane, "msg", "-S", env.TAM_PANE_SOCKET, "pixel",
                    tostring(x), tostring(y) }, opts):match("#%x%x%x%x%x%x")
            end
            -- Whether a colour appears in the bar's right group or at its
            -- middle, where the items with panels are.
            function h.bar_has(colour, width)
                for _, span in ipairs({ { width // 2 - 60, width // 2 + 60 }, { width - 600, width - 1 } }) do
                    for x = span[1], span[2], 6 do
                        if h.pixel(x, 8) == colour then return true end
                    end
                end
                return false
            end
            T.ok(D.wait_until(function()
                return P.run({ dock, "menu", "ping" }, opts).code == 0
            end, 5), "the dock did not start")
            h.idle()
            fn(h, env)
        end)
    end)
end

local WIDE = [[tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }]]

S.test("a panel opened by name marks its item, and closing clears it", function()
    with_dock(WIDE, 1, "good", function(h)
        T.eq(h.selected(), "HEADLESS-1=none")
        T.ok(not h.bar_has(RAISED, 1920), "something looks selected with nothing open")
        for id, name in pairs({ ["fred.tamversion"] = "version", ["tamlinux.network"] = "network",
            ["tamlinux.audio"] = "audio", ["tamlinux.tray"] = "tray",
            ["fred.keyboard"] = "keyboard",
            ["fred.clock"] = "clock", ["fred.tides"] = "fred.tides" }) do
            T.eq(h.shell("summon", id), "ok")
            h.wait("HEADLESS-1=" .. name)
            T.ok(D.wait_until(function() return h.bar_has(RAISED, 1920) end, 3), name .. " is not drawn selected")
            T.eq(h.shell("hide", id), "ok")
            h.wait("HEADLESS-1=none")
            T.ok(D.wait_until(function() return not h.bar_has(RAISED, 1920) end, 3), name .. " stayed selected")
        end
        h.menu("summon", "root")
        h.wait("HEADLESS-1=go")
        h.menu("toggle", "root")
        h.wait("HEADLESS-1=none")
    end)
end)

S.test("an alerting applet keeps its alert colour while selected", function()
    with_dock(WIDE, 1, "alert", function(h)
        T.ok(D.wait_until(function() return h.bar_has(DANGER_BG, 1920) end, 5), "no alert item")
        T.eq(h.shell("summon", "fred.tides"), "ok")
        h.wait("HEADLESS-1=fred.tides")
        T.ok(h.bar_has(DANGER_BG, 1920), "selection removed the alert colour")
        T.eq(h.shell("hide", "fred.tides"), "ok")
        h.wait("HEADLESS-1=none")
    end)
end)

S.test("Overflow is marked for displaced items, on the panel's display only", function()
    with_dock([[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "220x480@60", position = "1920x0", scale = 1.0 }
]], 2, "good", function(h)
        h.wait("HEADLESS-1=none HEADLESS-2=none")
        -- A panel opened by name lands on the focused display, the narrow one.
        T.eq(h.shell("summon", "fred.tamversion"), "ok")
        h.wait("HEADLESS-1=none HEADLESS-2=overflow")
        T.eq(h.shell("hide", "fred.tamversion"), "ok")
        h.wait("HEADLESS-1=none HEADLESS-2=none")
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
