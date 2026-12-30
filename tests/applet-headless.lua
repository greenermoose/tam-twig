-- applet-headless.lua DOCK
-- The bar keeps working whatever an applet does (P15, "When an applet
-- fails"). tests/bin/tam-lets stands in for the applet.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local dock = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("applet")

-- Run the dock with one applet in mode and call fn with helpers.
local function with_applet(mode, fn, beside)
    T.with_tempdir(function(runtime)
        D.headless(runtime, "", 1, function(env, spawn, pane)
            local live = env.XDG_RUNTIME_DIR
            env.TAMLINUX_BIN = D.command({ "realpath", here .. "/bin" })
            -- A relative folder finds no program, whatever is installed here.
            if mode == "missing" then env.TAMLINUX_BIN = "missing" end
            env.PATH = "/usr/bin:/bin"
            env.TAMLINUX_BAR_LAYOUT = runtime .. "/layout.json"
            env.XDG_CONFIG_HOME = runtime .. "/config"
            D.checked({ "mkdir", "-p", runtime .. "/config/tamlinux/shell" })
            P.write(env.TAMLINUX_BAR_LAYOUT, '{"layout":{"left":["fred.tides"],"center":["fred.clock"]}}')
            P.write(live .. "/applet-mode", mode .. "\n")
            P.write(live .. "/applet-log", "")
            local opts = { env = env, clear_env = true, timeout = 5 }
            local h = {}
            -- Only the test's own copy of the program counts.
            local program = dock
            if beside then
                -- A dock installed with another tam-lets beside it, in a
                -- session that names the packaged commands. The stand-in is
                -- in ~/.local/bin.
                program = runtime .. "/beside/tam-dock"
                D.checked({ "mkdir", "-p", runtime .. "/beside", runtime .. "/home/.local/bin" })
                D.checked({ "cp", dock, program })
                D.checked({ "cp", here .. "/bin/tam-lets", runtime .. "/home/.local/bin/tam-lets" })
                P.write(runtime .. "/beside/tam-lets", "#!/bin/sh\nexit 2\n")
                D.checked({ "chmod", "+x", runtime .. "/beside/tam-lets" })
                env.HOME = runtime .. "/home"
                env.TAMLINUX_BIN = "/usr/bin/tamlinux"
            end
            local proc = spawn({ program, "--menu", here .. "/menu.jsonc", "--menu-control" })
            function h.shell(...) return D.command({ dock, "shell", ... }, opts) end
            function h.log() return P.read(live .. "/applet-log") end
            function h.errors() return P.read(proc.err_path) end
            function h.mode(next) P.write(live .. "/applet-mode", next .. "\n") end
            function h.wait(what, attempt) T.ok(D.wait_until(attempt, 8), what .. "\n" .. h.log() .. h.errors()) end
            function h.starts() return select(2, h.log():gsub("start tides", "")) end
            -- The stand-in's icon is a solid block; the bar is not.
            function h.shown()
                local row = {}
                for x = 60, 130, 3 do
                    row[#row + 1] = D.command({ pane, "msg", "-S", env.TAM_PANE_SOCKET, "pixel",
                        tostring(x), "17" }, opts):match("#?%x%x%x%x%x%x+") or "none"
                end
                for i = 2, #row do if row[i] ~= row[1] then return true end end
                return false
            end
            function h.alive()
                T.eq(proc:poll(), nil, "the dock stopped")
                -- A panel the dock draws itself; the clock's is an applet's.
                T.eq(h.shell("toggle", "fred.tamversion"), "ok")
                T.eq(h.shell("hide", "fred.tamversion"), "ok")
            end
            h.wait("the dock did not start", function()
                return P.run({ dock, "menu", "ping" }, opts).code == 0
            end)
            fn(h, env)
        end)
    end)
end

S.test("an applet shows its item, opens, takes calls and ends with the dock", function()
    with_applet("good", function(h)
        h.wait("no item", h.shown)
        T.contains(h.log(), "hello\tversion=1\tid=fred.tides")
        T.eq(h.shell("toggle", "fred.tides"), "ok")
        h.wait("no open", function() return h.log():find("open\toutput=HEADLESS-1\tedge=top\tbar=34", 1, true) end)
        T.ok(not h.log():match("\nopen[^\n]*\tx="), "a panel opened by a command is centered")
        T.eq(h.shell("toggle", "fred.tides"), "ok")
        h.wait("no close", function() return h.log():find("\nclose\n") end)
        T.eq(h.shell("call", "fred.tides", "next"), "ok")
        h.wait("no action", function() return h.log():find("action\tname=next", 1, true) end)
        T.eq(h.shell("call", "fred.tides", "nex"), "unknown")
        T.eq(h.shell("call", "fred.tides", "refresh,next"), "unknown")
        -- Moving the bar closes the panel; the next one opens at the new edge.
        T.eq(h.shell("summon", "fred.tides"), "ok")
        T.eq(h.shell("setBarPosition", "bottom"), "bottom")
        h.wait("no second close", function() return select(2, h.log():gsub("\nclose\n", "")) == 2 end)
        T.eq(h.shell("summon", "fred.tides"), "ok")
        h.wait("wrong edge", function() return h.log():find("edge=bottom", 1, true) end)
        T.eq(h.starts(), 1)
        -- The layout no longer names it: it ends, and comes back when asked.
        T.eq(h.shell("setBar", "off"), "hidden")
        T.eq(h.shell("hide", "fred.tides"), "ok")
        h.wait("it did not end", function() return h.log():find("\nend\n") end)
        T.eq(h.shell("setBar", "on"), "shown")
        h.wait("it did not start again", function() return h.starts() == 2 end)
        h.alive()
        T.eq(h.errors():match("applet[^\n]*"), nil)
    end)
end)

S.test("a panel opens without a bar item, and its applet ends with it", function()
    with_applet("good", function(h, env)
        P.write(env.TAMLINUX_BAR_LAYOUT, '{"layout":{"center":["fred.clock"]}}')
        T.eq(h.shell("reload"), "ok")
        h.wait("it did not end", function() return h.log():find("\nend\n") end)
        T.eq(h.shell("toggle", "fred.tides"), "ok")
        h.wait("no open", function() return h.log():find("\nopen\t") end)
        T.eq(h.shell("toggle", "fred.tides"), "ok")
        h.wait("it did not end again", function() return select(2, h.log():gsub("\nend\n", "")) == 2 end)
        -- Monitor also ends on close when omitted from the layout (NB66b).
        T.ok(not h.log():find("start monitor", 1, true), "monitor started before its panel opened")
        T.eq(h.shell("toggle", "fred.monitor"), "ok")
        h.wait("no monitor open", function()
            return h.log():find("start monitor", 1, true) and select(2, h.log():gsub("\nopen\t", "")) == 2
        end)
        T.eq(h.shell("toggle", "fred.monitor"), "ok")
        h.wait("monitor did not end on close", function() return select(2, h.log():gsub("\nend\n", "")) == 3 end)
        h.alive()
    end)
end)

S.test("an applet hears its settings, and the dock saves its changes", function()
    with_applet("good", function(h, env)
        local path = env.XDG_CONFIG_HOME .. "/tamlinux/shell/settings.json"
        local other = '"other.widget":{"kept":true}'
        local function save(answer, count)
            T.eq(h.shell("call", "fred.tides", "next"), "ok")
            h.wait("no answer to save", function()
                return select(2, h.log():gsub("\nsaved\tok=" .. answer, "")) == count
            end)
        end
        local function saved()
            local text = P.read(path)
            T.contains(text:gsub("%s", ""), other)
            T.contains(text:gsub("%s", ""), '"id":"fred.tides"')
            T.contains(text:gsub("%s", ""), '"view":"week"')
            return text
        end
        h.wait("no item", h.shown)
        T.contains(h.log(), "hello\tversion=1\tid=fred.tides\n")
        -- A change made elsewhere arrives once; other widgets' do not.
        P.write(path, '{"version":1,"entries":{"other.widget":{"kept":false}}}\n')
        T.eq(h.shell("reload"), "ok")
        P.write(path, '{"version":1,"entries":{' .. other .. ',"fred.tides":{"id":"fred.tides","unit":"ft"}}}\n')
        T.eq(h.shell("reload"), "ok")
        h.wait("no settings", function() return h.log():find('settings\tjson={"id":"fred.tides","unit":"ft"}', 1, true) end)
        T.eq(select(2, h.log():gsub("\nsettings\t", "")), 1)
        -- What the applet saves comes back as its settings, then the answer.
        save(1, 1)
        T.contains(h.log(), 'settings\tjson={"id":"fred.tides","unit":"ft","view":"week"}\nsaved\tok=1\n')
        T.contains(saved():gsub("%s", ""), '"unit":"ft"')
        -- They are there from the first message when it starts again.
        T.eq(h.shell("setBar", "off"), "hidden")
        h.wait("it did not end", function() return h.log():find("\nend\n") end)
        T.eq(h.shell("setBar", "on"), "shown")
        h.wait("it did not get its settings", function()
            return h.log():find('hello\tversion=1\tid=fred.tides\tsettings={"id":"fred.tides","unit":"ft","view":"week"}', 1, true)
        end)
        h.wait("not settled", function() return h.shell("idle") == "ok" end)
        -- A file the dock cannot read is left alone.
        P.write(path, "not json\n")
        save(0, 1)
        T.eq(P.read(path), "not json\n")
        -- Without a file the dock makes one.
        D.checked({ "rm", path })
        save(1, 2)
        T.contains(P.read(path):gsub("%s", ""), '{"version":1,"entries":{"fred.tides":{"id":"fred.tides","view":"week"}}}')
        T.eq(h.starts(), 2)
        h.alive()
        T.eq(h.errors():match("applet[^\n]*"), nil)
    end)
end)

S.test("an applet that saves nonsense is ended, and the settings stay", function()
    with_applet("badsave", function(h, env)
        local path = env.XDG_CONFIG_HOME .. "/tamlinux/shell/settings.json"
        P.write(path, '{"version":1,"entries":{}}\n')
        h.wait("no item", h.shown)
        T.eq(h.shell("call", "fred.tides", "next"), "ok")
        h.wait("it was not ended", function() return h.errors():find("sent settings that are not valid", 1, true) end)
        T.eq(P.read(path), '{"version":1,"entries":{}}\n')
        h.alive()
    end)
end)

S.test("a late message about an older panel is ignored", function()
    with_applet("stale", function(h)
        h.wait("no item", h.shown)
        T.eq(h.shell("summon", "fred.tides"), "ok")
        h.wait("not settled", function() return h.shell("idle") == "ok" end)
        -- Still open for the dock, so toggle closes it.
        T.eq(h.shell("toggle", "fred.tides"), "ok")
        h.wait("no close", function() return h.log():find("\nclose\n") end)
    end)
end)

for _, case in ipairs({
    { "exit", "stops", "stopped" },
    { "nonsense", "sends nonsense", "sent a message that is not valid" },
    { "version", "speaks another version", "speaks another version" },
    { "flood", "floods", "sent too many messages" },
    { "long", "sends a long label", "sent a label that is too long" },
}) do
    S.test("an applet that " .. case[2] .. " is started once more, then left out", function()
        with_applet(case[1], function(h, env)
            h.wait("it was not left out", function() return h.errors():find("leaving it out", 1, true) end)
            T.contains(h.errors(), case[3])
            T.eq(h.starts(), 2)
            T.ok(not h.shown(), "its item is still in the bar")
            T.eq(h.shell("toggle", "fred.tides"), "unknown")
            T.contains(P.read(env.TAMLINUX_BAR_LAYOUT), "fred.tides")
            h.alive()
            -- A reload tries again.
            h.mode("good")
            T.eq(h.shell("reload"), "ok")
            h.wait("no item after a reload", h.shown)
            T.eq(h.starts(), 3)
        end)
    end)
end

S.test("an applet that stops as its panel opens is started again", function()
    with_applet("exit-on-open", function(h)
        h.wait("no item", h.shown)
        T.eq(h.shell("summon", "fred.tides"), "ok")
        h.wait("no failure", function() return h.errors():find("starting it again", 1, true) end)
        h.mode("good")
        h.wait("not started again", function() return h.starts() == 2 end)
        T.eq(h.shell("summon", "fred.tides"), "ok")
        h.wait("no second panel", function() return select(2, h.log():gsub("\nopen\t", "")) == 2 end)
        h.alive()
    end)
end)

S.test("a press replaces an applet that hangs", function()
    with_applet("hang", function(h)
        h.wait("no item", h.shown)
        T.eq(h.shell("toggle", "fred.tides"), "ok")
        T.eq(h.shell("idle"), "busy")
        h.alive()
        h.mode("good")
        -- Asked again within a second it may still be busy; after that it hangs.
        h.wait("not replaced", function()
            h.shell("summon", "fred.tides")
            return h.errors():find("does not answer", 1, true)
        end)
        h.wait("the panel did not open", function() return h.log():find("\nopen\t") end)
        T.eq(h.starts(), 2)
        h.alive()
    end)
end)

S.test("the clock opens the calendar applet, which may save its settings", function()
    with_applet("good", function(h)
        h.wait("no item", h.shown)
        T.ok(not h.log():find("start calendar", 1, true), "started before its panel opened")
        T.eq(h.shell("toggle", "fred.clock"), "ok")
        h.wait("no calendar panel", function()
            return h.log():find("start calendar", 1, true) and h.log():find("\nopen\t")
        end)
        T.contains(h.log(), "id=fred.clock")
        T.eq(h.shell("toggle", "fred.clock"), "ok")
        h.wait("no close", function() return h.log():find("\nclose\n") end)
        -- It stays running for the next opening.
        T.eq(h.shell("toggle", "fred.clock"), "ok")
        h.wait("no second open", function() return select(2, h.log():gsub("\nopen\t", "")) == 2 end)
        T.eq(select(2, h.log():gsub("start calendar", "")), 1)
    end)
end)

S.test("tam-lets in ~/.local/bin comes before the one beside the dock", function()
    with_applet("good", function(h)
        h.wait("no item", h.shown)
        T.contains(h.log(), "start tides")
    end, true)
end)

S.test("without tam-lets the bar has no item and keeps its layout", function()
    with_applet("missing", function(h, env)
        T.eq(h.shell("toggle", "fred.tides"), "unknown")
        T.eq(h.shell("toggle", "fred.clock"), "unknown")
        T.ok(not h.shown(), "an item without an applet")
        T.contains(P.read(env.TAMLINUX_BAR_LAYOUT), "fred.tides")
        h.alive()
    end)
end)

os.exit(S.run() and 0 or 1)
