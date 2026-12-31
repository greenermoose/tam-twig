local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("dock smoke")

-- smoke.lua DOCK [PART]: without a part, all but the input proofs. The
-- input proofs share nothing, so make runs each part beside the others.
local function fixture(file) return D.command({ "realpath", here .. "/" .. file }) end
local PROOFS = {
    { "base" },
    { "height", "TAM_DOCK_START_HEIGHT_PROOF", "1", "Start menu fits tall and short outputs" },
    { "prompt", "TAM_DOCK_PROMPT_PROOF", "1", "dock select and input return results and cancel on both edges" },
    { "drag", "TAM_DOCK_DRAG_PROOF", "1", "Meta+left drag moves the dock both ways" },
    { "picker", "TAM_DOCK_PICKER_PROOF", "1",
        "the region picker gets the pointer and keyboard from Go on both edges", "picker-menu.jsonc" },
    { "widgets", "TAM_DOCK_WIDGET_PROOF", "1", "workspaces and indicator hover on both edges" },
    { "agents", "TAM_DOCK_AGENTS_FIXTURE", fixture("agents-hover-fixture"),
        "agent rail hover on both edges" },
    { "version", "TAM_DOCK_VERSION_PROOF", "1", "dock version hover and notes on both edges" },
    { "clock", "TAM_DOCK_TEST_TIMEZONE", fixture("clock-timezone"), "dock clock gestures on both edges" },
    { "weather", "TAM_DOCK_WEATHER_FIXTURE", fixture("weather-fixture"),
        "dock weather hover, gestures and the gear on both edges" },
    { "tides", "TAM_DOCK_TIDES_FIXTURE", fixture("tides-fixture"),
        "dock tides hover, gestures, curve keys and the gear on both edges" },
    { "monitor", "TAM_DOCK_MONITOR_FIXTURE", fixture("monitor-sample.json"),
        "dock monitor panel, list and the gear on both edges" },
}
local part = arg[2]

S.test("version and invalid position", function()
    T.eq(D.command({ binary, "--version" }), "tam-dock " .. P.read("VERSION"):gsub("\n+$", ""))
    T.ok(P.run({ binary, "--position", "left" }).code ~= 0, "invalid position was accepted")
end)

local function input_proof(variable, value, line, menu)
    if variable == "TAM_DOCK_PICKER_PROOF" and P.run({ "sh", "-c", "command -v tam-pick" }).code ~= 0 then
        T.skip("tam-pick is not installed")
    end
    local pane = D.pane()
    local test = os.getenv("TAM_PANE_INPUT_TEST") or "../tam-pane/build/tests/test_input_headless"
    local runner = os.getenv("TAM_PANE_INPUT_RUNNER") or "../tam-pane/tests/run-input-headless.sh"
    if P.run({ "test", "-x", test }).code ~= 0 or P.run({ "test", "-f", runner }).code ~= 0 then
        T.skip("tam-pane input test unavailable")
    end
    T.with_tempdir(function(dir)
        local env = D.env()
        env.HOME, env.XDG_CONFIG_HOME = dir .. "/home", dir .. "/config"
        local helpers = dir .. "/helpers"
        D.checked({ "mkdir", "-p", env.HOME, env.XDG_CONFIG_HOME, helpers })
        for _, name in ipairs({ "tam-shell", "tam-pane" }) do
            D.checked({ "ln", "-s", fixture("widget-helper"), helpers .. "/" .. name })
        end
        D.checked({ "ln", "-s", fixture("weather-notice"), helpers .. "/tam-notification-send" })
        if variable == "TAM_DOCK_TIDES_FIXTURE" or variable == "TAM_DOCK_WEATHER_FIXTURE"
            or variable == "TAM_DOCK_AGENTS_FIXTURE" or variable == "TAM_DOCK_MONITOR_FIXTURE"
            or variable == "TAM_DOCK_TEST_TIMEZONE" then
            D.checked({ "ln", "-s", D.lets() .. "/tam-lets", helpers .. "/tam-lets" })
        end
        env.TAM_DOCK_WEATHER_BIN = helpers
        -- No user manager holds a scope for what the picker proof starts.
        if variable == "TAM_DOCK_PICKER_PROOF" then env.TAM_SESSION_INIT = "openrc" end
        -- The clock's panel is an applet's; an installed tam-lets may be older.
        if variable == "TAM_DOCK_TEST_TIMEZONE" then env.TAMLINUX_BIN = helpers end
        env.TAM_DOCK_TEST_PANE = D.command({ "realpath", pane })
        -- Go searches installed programs; keep this computer's out of the proofs.
        env.XDG_DATA_HOME, env.XDG_DATA_DIRS = dir .. "/data", dir .. "/data"
        env.PATH = helpers .. ":" .. env.PATH
        if variable then env[variable] = value end
        -- About must be longer than the display, on any computer.
        env["BASH_FUNC_tam-launch-about%%"] = "() { printf 'Fact %s\\n' {1..60}; }"
        local result = P.run({ "sh", runner, test, "--dock", binary, fixture(menu or "menu.jsonc"),
            fixture("../preview/tam-pane.lua") }, { env = env, clear_env = true })
        T.eq(result.code, 0, result.stdout .. result.stderr)
        if line then T.contains(result.stdout, "headless: " .. line) end
    end)
end

if part then
    for _, proof in ipairs(PROOFS) do
        if proof[1] == part then
            S.test("input proof: " .. part, function() input_proof(proof[2], proof[3], proof[4], proof[5]) end)
            os.exit(S.run() and 0 or 1)
        end
    end
    error("unknown part: " .. part)
end

S.test("live reload, selection, visibility and output return", function()
    T.with_tempdir(function(dir)
        D.headless(dir, 'tp.monitor{ output = "HEADLESS-2", scale = 1.25 }\n', 2, function(env, spawn, pane, server)
            local opts = { env = env, clear_env = true, timeout = 5 }
            local function pane_msg(...)
                return D.checked({ pane, "msg", "-S", env.TAM_PANE_SOCKET, ... }, opts)
            end
            local function work_area(target)
                return D.work_area(pane_msg("monitors"), target, 34)
            end
            local function expect(target, area)
                T.ok(D.wait_until(function() return work_area(target) == area end, 5),
                    ("expected %s on %s\n%s"):format(area, target, pane_msg("monitors")))
            end
            -- The dock has read its files again and has nothing left to do.
            local function settled()
                T.eq(D.command({ binary, "shell", "reload" }, opts), "ok")
                T.eq(D.command({ binary, "shell", "themeReload" }, opts), "ok")
                T.ok(D.wait_until(function()
                    return D.command({ binary, "shell", "idle" }, opts) == "ok"
                end, 5), "the dock stayed busy")
            end
            local function stable()
                settled()
                T.eq(work_area("HEADLESS-2"), "bottom", "invalid layout changed work area")
            end
            local config = dir .. "/layout.json"
            env.TAMLINUX_BAR_LAYOUT = config
            local function start(output, exclusive)
                env.TAMLINUX_OUTPUT, env.TAMLINUX_BAR_EXCLUSIVE = output, exclusive
                return spawn({ binary, "--menu", "tests/menu.jsonc", "--menu-control" })
            end
            P.write(config, '{"position":"top","layout":{"center":["fred.clock"]}}\n')
            local dock = start("HEADLESS-2", "1")
            expect("HEADLESS-2", "top")
            expect("HEADLESS-1", "full")
            P.write(config .. ".next", '{"position":"bottom","layout":{"center":[{"id":"fred.clock"}]}}\n')
            assert(os.rename(config .. ".next", config))
            expect("HEADLESS-2", "bottom")
            P.write(config, '{"position":"top"} trailing garbage\n')
            stable()
            P.write(config, '{"position":"top","layout":[]}\n')
            stable()
            assert(os.remove(config))
            stable()
            P.write(config, '{"position":"top"}\n')
            expect("HEADLESS-2", "top")
            local state = env.HOME .. "/.local/state/tamlinux/toggles"
            D.checked({ "mkdir", "-p", state })
            P.write(state .. "/bar-off", "")
            expect("HEADLESS-2", "full")
            assert(os.remove(state .. "/bar-off"))
            expect("HEADLESS-2", "top")
            pane_msg("dispatch", "monitor", "disable", "HEADLESS-2")
            expect("HEADLESS-2", "disabled")
            settled()
            T.eq(dock:poll(), nil, "dock exited when its output was disabled")
            pane_msg("dispatch", "monitor", "enable", "HEADLESS-2")
            expect("HEADLESS-2", "top")
            dock:signal(15)
            expect("HEADLESS-2", "full")
            local overlay = start("first", "0")
            local line = "layer surface mapped: org.tamlinux.dock (layer 2, excl 0, kb 0)"
            local function count()
                local log = P.read(server.out_path) .. P.read(server.err_path)
                local _, instances = log:gsub(line:gsub("%p", "%%%0"), "")
                return instances
            end
            T.ok(D.wait_until(function() return count() > 0 end, 5), "overlay surface failed to map")
            T.eq(count(), 1)
            expect("HEADLESS-1", "full")
            expect("HEADLESS-2", "full")
            overlay:signal(15)
        end)
    end)
end)

S.test("preview opens Quick Launch by alias", function()
    T.with_tempdir(function(dir)
        local env = D.env()
        env.HOME, env.XDG_CONFIG_HOME = dir .. "/home", dir .. "/config"
        env.PATH = binary:match("^(.*)/[^/]+$") .. ":" .. env.PATH
        env.TAMLINUX_MENU_DEFAULT = D.command({ "realpath", "tests/menu.jsonc" })
        D.checked({ "mkdir", "-p", env.HOME, env.XDG_CONFIG_HOME })
        D.headless(dir, "", 1, function(_, _, _, server)
            local opts = { env = env, clear_env = true, timeout = 5 }
            T.ok(D.wait_until(function()
                return P.run({ binary, "menu", "toggle", "quick" }, opts).code == 0
            end, 5), "preview did not respond to Quick Launch")
            local detail = "layer surface mapped: org.tamlinux.dock.menu (layer 3, excl -1, kb 1)"
            T.ok(D.wait_until(function()
                local log = P.read(server.out_path) .. P.read(server.err_path)
                return log:find(detail, 1, true)
            end, 5), "Quick Launch surface did not map")
        end, { env = env, config_path = D.command({ "realpath", "preview/tam-pane.lua" }) })
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
