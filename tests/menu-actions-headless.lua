-- What a menu entry starts: programs show their frame at once, and a capture
-- begins only when the menu is off the screen. The picker proof of smoke.lua
-- checks the pointer and the keyboard.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = assert(arg[1], "expected tam-dock binary")
local pane = D.pane()
local client = pane:match("^(.*)/") .. "/tests/launch-client"
local S = T.suite("menu-actions")

local function session(fn)
    T.with_tempdir(function(dir)
        dir = D.command({ "realpath", dir })
        local env = D.env()
        env.HOME, env.XDG_CONFIG_HOME = dir .. "/home", dir .. "/config"
        env.XDG_STATE_HOME, env.XDG_DATA_HOME = dir .. "/state", dir .. "/data"
        env.XDG_DATA_DIRS = dir .. "/data"
        env.TAM_SESSION_INIT = "openrc" -- there is no user manager to hold a scope
        env.TAM_LAUNCH_ID, env.XDG_ACTIVATION_TOKEN = nil, nil
        D.checked({ "mkdir", "-p", env.HOME, env.XDG_CONFIG_HOME, dir .. "/bin",
            dir .. "/data/applications" })
        -- A login shell may set PATH again, so its profile sets this one last.
        D.checked({ "ln", "-s", D.command({ "realpath", pane }), dir .. "/bin/tam-pane" })
        D.checked({ "ln", "-s", D.command({ "realpath", here .. "/../src/desktop/session/tam-app" }),
            dir .. "/bin/tam-app" })
        D.checked({ "ln", "-s", D.command({ "realpath", client }), dir .. "/bin/launch-client" })
        env.PATH = dir .. "/bin:" .. env.PATH
        P.write(env.HOME .. "/.bash_profile", "PATH=" .. env.PATH .. "\n")
        local function script(name, text)
            P.write(dir .. "/bin/" .. name, "#!/bin/sh\n" .. text)
            D.checked({ "chmod", "755", dir .. "/bin/" .. name })
        end
        local shot = "tam-pane msg dispatch capture \"grim -g '0,60 1280x600' -t ppm %s.part && mv %s.part %s\"\n"
        local function capture(path) return (shot:gsub("%%s", path)) end
        script("tam-capture-probe", capture(dir .. "/named.ppm"))
        script("own-probe", capture(dir .. "/marked.ppm"))
        script("plain-probe", capture(dir .. "/plain.ppm"))
        P.write(dir .. "/menu.jsonc", [[{
  "apps": {"label": "Apps", "provider": "apps"},
  "named": {"label": "Named", "action": "tam-capture-probe"},
  "marked": {"label": "Marked", "action": "own-probe", "capture": true},
  "program": {"label": "Program", "action": "tam-app -- launch-client --start 600 --app-id probe"}
}
]])
        P.write(dir .. "/data/applications/org.example.probe.desktop", "[Desktop Entry]\nType=Application\n" ..
            "Name=Probe Program\nExec=launch-client --app-id org.example.probe %U\n")
        D.headless(dir, "tp.config{wallpaper_builtin = false}\n", 1, function(e, spawn, _, server)
            local opts = { env = e, clear_env = true, timeout = 5 }
            local function msg(...) return D.checked({ pane, "msg", ... }, opts) end
            spawn({ binary, "--menu", dir .. "/menu.jsonc", "--menu-control" })
            T.ok(D.wait_until(function()
                return P.run({ binary, "menu", "ping" }, opts).code == 0
            end, 5), "the dock did not start")
            fn({ dir = dir, env = e, opts = opts, msg = msg, spawn = spawn, capture = capture, server = server,
                menu = function(route) T.eq(D.command({ binary, "menu", "summon", route }, opts), "ok") end,
                file = function(name)
                    return D.wait_until(function()
                        local f = io.open(dir .. "/" .. name, "rb")
                        if not f then return end
                        local text = f:read("a")
                        f:close()
                        return text ~= "" and text
                    end, 5)
                end })
        end, { env = env })
    end)
end

S.test("a capture never has the menu in it", function()
    session(function(s)
        local function shoot(name)
            P.run({ "sh", "-c", s.capture(s.dir .. "/" .. name) }, s.opts)
            return T.ok(s.file(name), name .. " was not taken")
        end
        shoot("empty.ppm")
        local empty = s.file("empty.ppm")
        for _, name in ipairs({ "named", "marked" }) do
            for round = 1, 5 do
                s.menu("root")
                T.ok(D.wait_until(function()
                    os.remove(s.dir .. "/open.ppm")
                    shoot("open.ppm")
                    return s.file("open.ppm") ~= empty
                end, 5), "the menu did not open")
                os.remove(s.dir .. "/" .. name .. ".ppm")
                s.menu(name)
                T.ok(s.file(name .. ".ppm") == empty, name .. " " .. round .. ": the menu is in the picture")
            end
        end
    end)
end)

S.test("a program shows its frame before it runs", function()
    session(function(s)
        s.menu("root")
        s.menu("program")
        local frame = D.wait_until(function() return s.msg("windows"):match("[^\n]*loading=1[^\n]*") end, 2)
        T.ok(frame, "no frame")
        T.ok(frame:find("pid=0\t") and frame:find("title=Probe Program"), frame)
        local id = frame:match("\tid=(0x%x+)")
        local window = D.wait_until(function() return s.msg("windows"):match("[^\n]*app_id=probe[^\n]*") end, 3)
        T.ok(window and window:find("\tid=" .. id .. "\t"), "the window did not take the frame")
        T.ok(D.wait_until(function()
            local f = io.open(s.env.XDG_STATE_HOME .. "/tamlinux/launch-times")
            local text = f and f:read("a") or ""
            if f then f:close() end
            return text:find("launch%-client\tlaunch%-client\tprobe\t")
        end, 3), "no time recorded")
    end)
end)

S.test("the programs are listed for tam-pane and tam-clam", function()
    session(function(s)
        T.eq(s.file("state/tamlinux/programs"), "launch-client\torg.example.probe\tProbe Program\n")
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
