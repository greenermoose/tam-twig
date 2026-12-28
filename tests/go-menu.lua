-- Headless verification of the Panes Go menu in tam-dock.
local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local S = T.suite("go-menu")
local root = D.command({ "realpath", here .. "/.." })
local dock = root .. "/build/tam-dock"

local function with_dock(fn)
    local runtime = D.command({ "mktemp", "-d", "/tmp/tgo-menu.XXXXXX" })
    local ok, err = pcall(D.headless, runtime, "tp.config{ focus_follows_mouse = false }\n", 1, function(env, spawn)
        env.TAMLINUX_MENU_DEFAULT = root .. "/src/desktop/menu/default.jsonc"
        env.TAMLINUX_MENU_EXTENSION = runtime .. "/none"
        env.TAMLINUX_BAR_LAYOUT = root .. "/data/dock-layout.json"
        env.TAM_SESSION_INIT = "openrc"
        local proc = spawn({ dock, "--menu-control" })
        local function go(...)
            return P.run({ dock, "menu", ... }, { env = env, clear_env = true })
        end
        T.ok(D.wait_until(function() return go("ping").code == 0 end, 10), "tam-dock starts")
        fn(go)
        T.eq(go("ping").code, 0, P.read(proc.err_path))
        T.eq(P.read(proc.err_path):match("[^\n]*[Ee]rror[^\n]*"), nil)
    end)
    P.run({ "rm", "-rf", runtime })
    if not ok then error(err, 0) end
end

S.test("panes go menu opens root, sections, providers, and closes cleanly", function()
    with_dock(function(go)
        T.eq(go("summon", "root").code, 0)
        P.sleep(0.2)
        T.eq(go("summon", "apps").code, 0)
        P.sleep(0.2)
        T.eq(go("summon", "setup").code, 0)
        P.sleep(0.2)
        T.eq(go("summon", "style.theme").code, 0)
        P.sleep(0.2)
        T.eq(go("close").code, 0)
        P.sleep(0.15)
        T.eq(go("toggle", "root").code, 0)
        P.sleep(0.15)
        T.eq(go("toggle", "root").code, 0)
    end)
end)

local ok = S.run({ filter = arg[1] })
os.exit(ok and 0 or 1)
