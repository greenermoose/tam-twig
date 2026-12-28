-- The workshop showcase in a tam-pane with three invisible displays: start,
-- switch, move, open the panel's window, and stop.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local S = T.suite("workshop-headless")
local root = D.command({ "realpath", here .. "/.." })
local showcase = root .. "/src/commands/tam-workshop-showcase/tam-workshop-showcase"

local function lines(text)
    local out = {}
    for line in text:gmatch("[^\n]+") do out[#out + 1] = line end
    return out
end

S.test("designs switch in place and the showcase leaves nothing behind", function()
    local runtime = D.command({ "mktemp", "-d", "/tmp/tws.XXXXXX" })
    local ok, err = pcall(D.headless, runtime, "tp.config{ focus_follows_mouse = false }\n", 3, function(env, _, pane)
        env.PATH = root .. "/build:" .. env.PATH
        local work = env.XDG_RUNTIME_DIR .. "/tam-workshop"
        local function run(...)
            return P.run({ "timeout", "30", showcase, ... }, { env = env, clear_env = true })
        end
        local function works(...)
            local r = run(...)
            T.eq(r.code, 0, table.concat({ ... }, " ") .. "\n" .. r.stderr)
            return r.stdout
        end
        local function windows(socket)
            return lines(D.checked({ pane, "msg", "-S", socket or env.TAM_PANE_SOCKET, "windows" }))
        end
        local function focused()
            return D.checked({ pane, "msg", "-S", env.TAM_PANE_SOCKET, "monitors" })
                :match("name=([^\t]+)[^\n]*\tfocused=1")
        end

        local names = lines(works("displays"))
        T.eq(#names, 3)
        local first = focused()
        works("check", root .. "/workshops/dock/quiet")

        works("show", "--display", names[2], root .. "/workshops/dock/today")
        T.eq(#windows(), 1)
        T.ok(windows()[1]:find("monitor=" .. names[2], 1, true), windows()[1])
        T.ok(windows()[1]:find("fullscreen=1", 1, true), windows()[1])
        T.eq(focused(), first, "the keyboard went back")
        local nested = P.read(work .. "/session"):match("\n(%S+)")
        T.ok(D.wait_until(function() return #windows(nested) == 2 end, 10), "two sample windows")
        local before = P.read(work .. "/pane.pid")

        works("show", "--display", names[2], root .. "/workshops/dock/quiet")
        T.eq(P.read(work .. "/pane.pid"), before, "the desktop inside keeps running")
        T.eq(#windows(nested), 2, "so do its windows")
        T.ok(D.command({ "readlink", work .. "/bin/tam-dock" }):find("tam-dock-designs", 1, true))

        works("move", "--display", names[3])
        T.ok(windows()[1]:find("monitor=" .. names[3], 1, true), windows()[1])
        T.eq(focused(), first)

        works("open", "--display", names[1], "--return", names[3], "--", "sleep", "30")
        T.eq(#windows(), 2)
        T.eq(focused(), names[3])
        T.neq(run("open", "--display", names[1], "--", "sleep", "30").code, 0, "one panel at a time")

        local said = P.run({ work .. "/bin/tam-system-reboot", "--status" }, { env = env, clear_env = true })
        T.eq(said.code, 1, "commands that change the computer are stand-ins")

        works("stop")
        T.eq(#windows(), 1, "only the panel's window is left")
        T.neq(P.run({ "test", "-e", work }).code, 0, "its folder is gone")
        D.checked({ "kill", (P.read(env.XDG_RUNTIME_DIR .. "/tam-workshop-panel/pid"):match("%d+")) })
    end, { wayland = false })
    P.run({ "rm", "-rf", runtime })
    if not ok then error(err, 0) end
end)

S.test("a broken design says what is wrong", function()
    local dir = D.command({ "mktemp", "-d", "/tmp/tws.XXXXXX" })
    local function problem(name, text)
        P.write(dir .. "/" .. name, text)
        local r = P.run({ showcase, "check", dir })
        T.eq(r.code, 1)
        return r.stderr
    end
    T.ok(problem("design.json", "{"):find("not a JSON object", 1, true))
    T.ok(problem("design.json", '{"name":"x","dock":"no-such-dock"}'):find("cannot find the dock", 1, true))
    T.ok(problem("design.json", '{"name":"x","env":{"PATH":"/"}}'):find("TAM_DOCK_", 1, true))
    P.write(dir .. "/design.json", '{"name":"x"}')
    T.ok(problem("pane.lua", "tp.config{"):find("pane.lua", 1, true))
    P.run({ "rm", "-rf", dir })
end)

local ok = S.run()
os.exit(ok and 0 or 1)
