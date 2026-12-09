-- Lua port of test_reset.py: fred-monitor-reset against fake compositor backends.
local H = require("harness")
local PLUGIN = H.ROOT .. "/src/desktop/plugins/fred.monitor"
local RESET = PLUGIN .. "/fred-monitor-reset"
local T = H.suite("fred.monitor.test_reset")

local COMMANDS = 'return { MODESET = "Modesetting %s with %sHz" }\n'
local BACKEND = [==[
    local dir = arg[0]:match("^(.*)/[^/]+$") or "."
    package.path = dir .. "/?.lua"
    package.cpath = ""
    local compositor_commands = require("compositor_commands")

    local state = os.getenv("FAKE_STATE")
    local op = arg[1]
    if op == "monitors" or op == "monitors-all" then
        print('[{"name":"DP-2","width":1920,"height":1080,"refreshRate":60.0,"x":0,"y":288,"scale":1.25,"dpmsStatus":true,"disabled":false,"availableModes":["1920x1080@60.00Hz","1920x1080@59.94Hz"]}]')
        os.exit(0)
    elseif op == "monitor-rule" then
        local f = assert(io.open(state, "a"))
        f:write(string.format('["%s","%s","%s","%s"]\n', arg[2], arg[3], arg[4], arg[5]))
        f:close()
        os.exit(0)
    elseif op == "rollinglog" then
        local f = io.open(state, "r")
        if f then
            for line in f:lines() do
                local out, mode = line:match('^%["([^"]+)","([^"]+)"')
                if out and mode then
                    print(string.format(compositor_commands.MODESET, out, mode))
                end
            end
            f:close()
        end
        os.exit(0)
    end
    os.exit(2)
]==]

local function run_reset(host, state, extra_env)
  local env = {
    PATH = "/usr/bin",
    HOME = os.getenv("HOME") or "/tmp",
    TAMLINUX_COMPOSITOR_COMMANDS = host,
    FAKE_STATE = state,
  }
  if extra_env then for k, v in pairs(extra_env) do env[k] = v end end
  return H.run({ "/usr/bin/bash", RESET, "DP-2" }, { env = env, timeout = 30 })
end

T("reset imports the backend and retrains then restores", function()
  local tmp = H.tmpdir("reset")
  local host = tmp .. "/host"; H.mkdirp(host)
  H.write(host .. "/compositor_commands.lua", COMMANDS)
  H.write(host .. "/compositor_backend.lua", BACKEND)
  local state = tmp .. "/rules"
  local result = run_reset(host, state)
  H.eq(result.code, 0, result.out .. result.err)
  local rules = {}
  for line in H.read(state):gmatch("(.-)\n") do
    if line ~= "" then rules[#rules + 1] = H.json_decode(line) end
  end
  H.eq(rules, {
    { "DP-2", "1920x1080@59.94", "0x288", "1.25" },
    { "DP-2", "1920x1080@60.00", "0x288", "1.25" },
  })
end)

T("backend failure is not reported as a disconnected monitor", function()
  local tmp = H.tmpdir("reset-broken")
  local host = tmp .. "/host"; H.mkdirp(host)
  H.write(host .. "/compositor_commands.lua", 'error("broken")\n')
  H.write(host .. "/compositor_backend.lua", BACKEND)
  local result = run_reset(host, tmp .. "/rules")
  H.eq(result.code, 1)
  H.contains(result.err, "cannot read monitors")
  H.not_contains(result.err, "not connected")
end)

local function make_tam_pane_backend(host, mode)
  mode = mode or "ok"
  H.write(host .. "/compositor_commands.lua", "return {}\n")
  local backend = ([==[
            local MODE = %q
            local state_file = os.getenv("FAKE_STATE")
            local log_file = os.getenv("FAKE_LOG")
            local op = arg[1]

            local function load_dpms()
                local f = io.open(state_file, "r")
                if not f then return true end
                local v = (f:read("*a") or ""):match("^%%s*(.-)%%s*$")
                f:close()
                return v == "on"
            end

            if op == "monitors" or op == "monitors-all" then
                if MODE == "disconnected" then
                    print("[]")
                else
                    local dpms = load_dpms() and "true" or "false"
                    local disabled = (MODE == "disabled") and "true" or "false"
                    print(string.format(
                        '[{"name":"DP-2","width":1920,"height":1080,"refreshRate":60.0,"x":0,"y":0,"scale":1.0,"dpmsStatus":%%s,"disabled":%%s,"availableModes":["1920x1080@60.00Hz","1920x1080@59.94Hz"]}]',
                        dpms, disabled
                    ))
                end
                os.exit(0)
            elseif op == "dpms" then
                local action = arg[3]
                local lf = assert(io.open(log_file, "a"))
                lf:write(string.format("dpms %%s %%s\n", arg[2], action))
                lf:close()
                if MODE == "fail-off" and action == "off" then os.exit(1) end
                if MODE == "fail-on" and action == "on" then os.exit(1) end
                if MODE == "stuck-off" and action == "on" then os.exit(0) end
                local sf = assert(io.open(state_file, "w"))
                sf:write(action)
                sf:close()
                os.exit(0)
            elseif op == "monitor-rule" then
                io.stderr:write("monitor-rule unsupported on tam-pane\n")
                os.exit(2)
            end
            os.exit(2)
]==]):format(mode)
  H.write(host .. "/compositor_backend.lua", backend)
end

local function run_tam_pane_reset(host, state, log)
  return run_reset(host, state, {
    TAM_PANE_SOCKET = "/tmp/fake-tam-pane.sock",
    FAKE_LOG = log,
  })
end

T("tam pane retrain uses verified dpms power cycle", function()
  local tmp = H.tmpdir("reset-pane")
  local host = tmp .. "/host"; H.mkdirp(host)
  make_tam_pane_backend(host, "ok")
  local state, log = tmp .. "/dpms.state", tmp .. "/dpms.log"
  local result = run_tam_pane_reset(host, state, log)
  H.eq(result.code, 0, result.out .. result.err)
  H.eq(H.splitlines(H.read(log)), { "dpms DP-2 off", "dpms DP-2 on" })
  H.eq(trim_str(H.read(state)), "on")
end)

function trim_str(s) return (tostring(s):gsub("^%s*(.-)%s*$", "%1")) end

T("tam pane retrain rejects unavailable and failing hardware", function()
  for _, case in ipairs({
    { "disabled", "disabled" },
    { "disconnected", "not connected" },
    { "fail-off", "DPMS off failed" },
    { "fail-on", "DPMS wake failed" },
    { "stuck-off", "did not wake" },
  }) do
    local tmp = H.tmpdir("reset-pane-fail")
    local host = tmp .. "/host"; H.mkdirp(host)
    make_tam_pane_backend(host, case[1])
    local state, log = tmp .. "/dpms.state", tmp .. "/dpms.log"
    local result = run_tam_pane_reset(host, state, log)
    H.eq(result.code, 1, case[1] .. ": " .. result.out .. result.err)
    H.contains(result.err, case[2])
  end
end)

return T
