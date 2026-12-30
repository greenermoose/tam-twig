-- The dock's notification server under a private session bus and a headless
-- compositor. Runs itself again under dbus-run-session, so it never touches
-- the desktop's own bus.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
if arg[2] ~= "--private-bus" then
    local r = P.run({ "dbus-run-session", "--", os.getenv("LUA") or "lua5.5", arg[0], binary, "--private-bus" },
        { timeout = 100 })
    io.stdout:write(r.stdout)
    io.stderr:write(r.stderr)
    os.exit(r.code == 0 and 0 or 1)
end

local NAME, PATH = "org.freedesktop.Notifications", "/org/freedesktop/Notifications"
local S = T.suite("notifications")

local function session(fn, count)
    T.with_tempdir(function(runtime)
        local env = D.env()
        env.TAMLINUX_NOTIFICATIONS_OFFLINE = nil
        env.HOME, env.XDG_CONFIG_HOME = runtime .. "/home", runtime .. "/config"
        D.checked({ "mkdir", "-p", env.HOME, env.XDG_CONFIG_HOME })
        D.headless(runtime, "", count or 1, function(henv, spawn, pane, server)
            local opts = { env = henv, clear_env = true, timeout = 5 }
            local s = { env = henv, opts = opts, runtime = runtime, pane = pane, server = server }
            function s.launch()
                return spawn({ binary, "--menu", "tests/menu.jsonc", "--menu-control" })
            end
            function s.start()
                local dock = s.launch()
                T.ok(D.wait_until(function() return s.shell("ping") == "ok" end, 5),
                    "the dock did not take the notification name")
                return dock
            end
            function s.shell(...)
                local r = P.run({ binary, "shell", "notifications", ... }, opts)
                return (r.stdout:gsub("\n+$", ""))
            end
            function s.run(argv) return P.run(argv, opts) end
            function s.call(method, signature, ...)
                return P.run({ "busctl", "--user", "--", "call", NAME, PATH, NAME, method, signature, ... }, opts)
            end
            -- Each hint is a list: key, type, then the value's words.
            function s.notify(o)
                local hints = o.hints or {}
                local argv = { o.app or "test", tostring(o.replaces or 0), "", o.summary or "Hello", o.body or "",
                    tostring(#(o.actions or {})) }
                for _, a in ipairs(o.actions or {}) do argv[#argv + 1] = a end
                argv[#argv + 1] = tostring(#hints)
                for _, hint in ipairs(hints) do table.move(hint, 1, #hint, #argv + 1, argv) end
                argv[#argv + 1] = tostring(o.timeout or -1)
                local r = s.call("Notify", "susssasa{sv}i", table.unpack(argv))
                T.eq(r.code, 0, r.stderr)
                return math.tointeger(tonumber(r.stdout:match("^u (%d+)")))
            end
            -- Signals the server sends, from a monitor on the same bus.
            local text = spawn({ "dbus-monitor", "--session", "type='signal',interface='" .. NAME .. "'" })
            T.ok(D.wait_until(function()
                return P.read(text.out_path):find("NameAcquired", 1, true)
            end, 5), "dbus-monitor did not start")
            function s.signal(member, id, value)
                return D.wait_until(function()
                    local out = P.read(text.out_path) .. "\nend"
                    return out:find("member=" .. member .. "\n   uint32 " .. id .. "\n   " .. value .. "\n", 1, true)
                end, 5)
            end
            fn(s)
        end, { env = env })
    end)
end

-- What the compositor logged for each toast: its layer and keyboard mode.
local function toasts(s, want)
    local list
    D.wait_until(function()
        list = {}
        for line in P.read(s.server.err_path):gmatch("layer surface mapped: tamlinux%-notifications ([^\n]+)") do
            list[#list + 1] = line
        end
        return #list >= want
    end, 5)
    T.eq(#list, want)
    for _, line in ipairs(list) do T.eq(line, "(layer 3, excl 0, kb 0)") end
end

S.test("server answers, shows, replaces, expires and closes", function()
    session(function(s)
        local dock = s.start()
        local info = s.call("GetServerInformation", "")
        T.contains(info.stdout, '"tam-dock" "Tamlinux"')
        T.contains(s.call("GetCapabilities", "").stdout, '"icon-static"')
        T.eq(s.run({ "gdbus", "introspect", "--session", "-d", NAME, "-o", PATH }).code, 0)

        local id = s.notify({ summary = "First", timeout = 0 })
        T.ok(id > 0)
        T.eq(s.notify({ summary = "Second", replaces = id, timeout = 0 }), id)
        T.eq(s.notify({ summary = "Brief", replaces = id, timeout = 150 }), id)
        T.ok(s.signal("NotificationClosed", id, "uint32 1"), "it did not expire")

        id = s.notify({ timeout = 0 })
        T.eq(s.call("CloseNotification", "u", tostring(id)).code, 0)
        T.ok(s.signal("NotificationClosed", id, "uint32 3"), "CloseNotification sent no signal")
        T.eq(s.call("CloseNotification", "u", "4000000").code, 0)

        id = s.notify({ summary = "Two words", timeout = 0 })
        T.eq(s.shell("dismiss", "Two words"), "ok")
        T.ok(s.signal("NotificationClosed", id, "uint32 2"), "dismiss sent no signal")
        id = s.notify({ timeout = 0 })
        T.eq(s.shell("dismissOne"), "ok")
        T.ok(s.signal("NotificationClosed", id, "uint32 2"), "dismissOne sent no signal")
        T.eq(s.shell("bogus"), "unknown")
        T.eq(dock:poll(), nil)
    end)
end)

S.test("limits and malformed input leave the dock running", function()
    session(function(s)
        local dock = s.start()
        local first = s.notify({ summary = "0", timeout = 0 })
        for i = 1, 5 do s.notify({ summary = tostring(i), timeout = 0 }) end
        T.ok(s.signal("NotificationClosed", first, "uint32 4"), "the oldest did not make way")
        -- Critical ones hold their places against ordinary ones.
        for _ = 1, 5 do s.notify({ summary = "critical", hints = { { "urgency", "y", "2" } } }) end
        local id = s.notify({ summary = "late", timeout = 0 })
        T.ok(s.signal("NotificationClosed", id, "uint32 4"), "an ordinary one displaced a critical one")
        T.eq(s.shell("dismissAll"), "ok")

        s.notify({ summary = ("x"):rep(20000), body = ("<b>y</b>\n"):rep(8000), timeout = 0 })
        s.notify({ summary = "", body = "\27[31m\u{202e}right to left\n\n\n", timeout = 0 })
        s.notify({ actions = { "odd" }, hints = { { "urgency", "s", "high" }, { "image-path", "i", "4" } }, timeout = 0 })
        s.notify({ hints = { { "image-data", "(iiibiiay)", "1000", "1000", "4000", "true", "8", "4", "3", "1", "2", "3" } } })
        s.notify({ hints = { { "image-data", "(iiibiiay)", "1", "2", "4", "true", "8", "4", "8",
            "255", "0", "0", "255", "0", "255", "0", "255" } }, timeout = 0 })
        s.notify({ hints = { { "image-data", "(iiibiiay)", "-1", "2147483647", "2147483647", "false", "8", "3", "0" } } })
        D.checked({ "mkfifo", s.runtime .. "/pipe" })
        s.notify({ hints = { { "image-path", "s", s.runtime .. "/pipe" } } })
        for _, json in ipairs({ "", "[", "{}", "[1]", '[""]', '["a\\u0000b"]', "[[]]", "[" .. ("9"):rep(20000) .. "]" }) do
            s.notify({ hints = { { "tamlinux-exec-argv", "s", json } } })
        end
        T.neq(s.call("Notify", "s", "x").code, 0)
        T.neq(s.call("CloseNotification", "s", "x").code, 0)
        T.neq(s.call("Missing", "").code, 0)
        T.eq(s.shell("ping"), "ok")
        T.eq(dock:poll(), nil)
    end)
end)

S.test("toasts stack without taking the keyboard", function()
    session(function(s)
        local dock = s.start()
        toasts(s, 0)
        s.notify({ summary = "One", timeout = 0 })
        s.notify({ summary = "Two", body = ("long body "):rep(30), actions = { "a", "Yes", "b", "No" }, timeout = 0 })
        toasts(s, 2)
        s.shell("dismissAll")
        T.eq(s.shell("ping"), "ok")
    end)
end)

S.test("a busy name is left alone and taken when it frees", function()
    session(function(s)
        local other = P.spawn({ "dbus-test-tool", "echo", "--name=" .. NAME }, s.opts)
        T.ok(D.wait_until(function()
            return s.run({ "busctl", "--user", "status", NAME }).code == 0
        end, 5), "the other owner did not start")
        local dock = s.launch()
        T.ok(D.wait_until(function()
            return P.read(dock.err_path):find("already owns", 1, true)
        end, 5), "the dock did not report the owner")
        T.eq(s.shell("ping"), "unknown")
        D.stop(other)
        T.ok(D.wait_until(function() return s.shell("ping") == "ok" end, 5),
            "the dock did not take the free name")
    end)
end)

S.test("dock restart takes the name again on both edges", function()
    session(function(s)
        for _, edge in ipairs({ "top", "bottom" }) do
            local dock = s.start()
            T.eq(s.run({ binary, "shell", "setBarPosition", edge }).stdout, edge .. "\n")
            s.notify({ summary = edge, timeout = 0 })
            toasts(s, edge == "top" and 1 or 2)
            D.stop(dock, 0)
        end
    end, 2)
end)

S.test("silencing, history panel and the bar entry", function()
    session(function(s)
        s.env.TAMLINUX_BAR_LAYOUT = "data/dock-layout.json"
        local dock = s.start()
        T.eq(s.shell("dndState"), "off")
        T.eq(s.shell("toggleDnd"), "on")
        local id = s.notify({ summary = "Held", timeout = 0 })
        T.ok(s.signal("NotificationClosed", id, "uint32 4"), "the held one sent no signal")
        toasts(s, 0)
        s.notify({ summary = "Urgent", hints = { { "urgency", "y", "2" } } })
        s.notify({ app = "tamlinux-action", summary = "Reply", hints = { { "urgency", "y", "0" } } })
        toasts(s, 2)
        local items = ""
        T.ok(D.wait_until(function()
            items = (s.run({ binary, "shell", "barItems" }).stdout:gsub("%s+$", ""))
            return items:find(" notifications ", 1, true) ~= nil
        end, 5), "notifications missing from barItems: " .. items)
        T.ok(items:find(" notifications .*version system$") ~= nil, "wrong barItems order: " .. items)
        local function panel(verb)
            return (s.run({ binary, "shell", verb, "tamlinux.notifications" }).stdout:gsub("\n", ""))
        end
        T.eq(panel("toggle"), "ok")
        -- Changes redraw the open panel.
        s.notify({ summary = "While open", timeout = 0 })
        T.eq(s.shell("toggleDnd"), "off")
        T.eq(s.shell("toggleDnd"), "on")
        T.eq(panel("hide"), "ok")
        T.eq(dock:poll(), nil)
        D.stop(dock, 0)
        s.start()
        T.eq(s.shell("dndState"), "on")
        T.eq(s.shell("setDnd", "off"), "off")
    end)
end)

S.test("tam-osd shows one display and it closes by itself", function()
    session(function(s)
        s.start()
        local bin = s.runtime .. "/bin"
        D.checked({ "mkdir", bin })
        for name, path in pairs({ ["tam-dock"] = binary, ["tam-shell"] = "src/commands/tam-shell/tam-shell",
            ["tam-osd"] = "src/commands/tam-osd/tam-osd" }) do
            D.checked({ "ln", "-s", D.command({ "realpath", path }), bin .. "/" .. name })
        end
        s.env.PATH = bin .. ":" .. s.env.PATH
        local function state() return (s.run({ "tam-shell", "osd", "state" }).stdout:gsub("\n", "")) end
        local function mapped()
            local list = {}
            for line in P.read(s.server.err_path):gmatch("layer surface mapped: tamlinux%-osd ([^\n]+)") do
                T.eq(line, "(layer 3, excl 0, kb 0)")
                list[#list + 1] = line
            end
            return #list
        end
        T.eq(state(), "closed")
        T.eq(s.run({ "tam-osd", "-i", "volume-high", "-p", "40", "-d", "20000" }).code, 0)
        T.eq(state(), "open")
        T.ok(D.wait_until(function() return mapped() == 1 end, 5), "no display appeared")
        T.eq(s.run({ "tam-osd", "-i", "volume-high", "-p", "45", "-d", "20000" }).code, 0)
        T.eq(s.run({ "tam-osd", "-m", "Speakers", "-d", "300" }).code, 0)
        T.eq(mapped(), 1)
        T.ok(D.wait_until(function() return state() == "closed" end, 5), "it did not close by itself")

        s.run({ binary, "shell", "setBarPosition", "bottom" })
        T.eq(s.run({ "tam-osd", "-i", "logout", "-m", "Logging out", "-d", "5000" }).code, 0)
        T.eq(state(), "open")
        T.eq(s.run({ "tam-shell", "osd", "close" }).code, 0)
        T.eq(state(), "closed")
        for _, bad in ipairs({ "{", "[]", "{}", '{"icon":3}', '{"message":"' .. ("x"):rep(131072) .. '"}' }) do
            T.neq(s.run({ binary, "osd", "show", bad }).code, 0)
        end
        T.eq(s.shell("ping"), "ok")
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
