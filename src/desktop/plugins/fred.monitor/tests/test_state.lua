-- Lua port of test_state.py: fred-monitor-state cache and brightness behaviour.
local H = require("harness")
local ffi = require("ffi")
ffi.cdef[[int setenv(const char*, const char*, int); int unsetenv(const char*);]]
local function set_env(k, v)
  if v == nil then ffi.C.unsetenv(k) else ffi.C.setenv(k, v, 1) end
end
local function with_env(map, fn)
  local saved = {}
  for k in pairs(map) do saved[k] = os.getenv(k) end
  for k, v in pairs(map) do set_env(k, v) end
  local ok, err = pcall(fn)
  for k, v in pairs(saved) do set_env(k, v) end
  if not ok then error(err, 0) end
end

local function trim(s) return (tostring(s):gsub("^%s+", ""):gsub("%s+$", "")) end
local PLUGIN = H.ROOT .. "/src/desktop/plugins/fred.monitor"
local STATE = assert(loadfile(PLUGIN .. "/fred-monitor-state"))()
local T = H.suite("fred.monitor.test_state")

local function stub(name, fn)
  local orig = STATE[name]
  STATE[name] = fn
  return function() STATE[name] = orig end
end

T("runtime cache is private, atomic, and does not follow symlinks", function()
  local tmp = H.tmpdir("state-cache")
  with_env({ XDG_RUNTIME_DIR = tmp }, function()
    local dirpath = STATE.private_runtime_dir()
    H.not_nil(dirpath)
    local runtime = tmp .. "/tamlinux/monitor"
    H.eq(H.stat_mode(runtime), "700")
    local filename = STATE.cache_name("DP-1")
    STATE.write_cache(dirpath, filename, STATE.obj({ percent = 75, available = true, timestamp = 1 }))
    H.eq(H.stat_mode(runtime .. "/" .. filename), "600")
    H.eq(STATE.read_cache(dirpath, filename).percent, 75)
    local victim = tmp .. "/victim.json"
    H.write(victim, H.json_encode({ untouched = true }))
    H.unlink(runtime .. "/" .. filename)
    H.symlink(victim, runtime .. "/" .. filename)
    H.is_nil(STATE.read_cache(dirpath, filename))
    STATE.write_cache(dirpath, filename, STATE.obj({ percent = 80 }))
    H.eq(H.json_decode(H.read(victim)).untouched, true)
    H.ok(not H.islink(runtime .. "/" .. filename))
  end)
end)

T("transient probe failure preserves last known brightness support", function()
  local tmp = H.tmpdir("state-stale")
  with_env({ XDG_RUNTIME_DIR = tmp }, function()
    local dirpath = STATE.private_runtime_dir()
    local filename = STATE.cache_name("HDMI-A-1")
    STATE.write_cache(dirpath, filename, STATE.obj({
      percent = 90, available = true, lastSuccess = true, timestamp = 1 }))
    local restore = stub("command_output", function() error("ddc timed out") end)
    local percent, available = STATE.get_brightness("HDMI-A-1", dirpath)
    restore()
    H.eq(percent, 90)
    H.eq(available, true)
    H.eq(STATE.read_cache(dirpath, filename).stale, true)
  end)
end)

T("brightness runs the owned helper from tamlinux bin", function()
  local calls = {}
  local restore = stub("command_output", function(argv) calls[#calls + 1] = argv; return "" end)
  local tmp = H.tmpdir("state-bin")
  local ok, err = pcall(function()
    with_env({ XDG_RUNTIME_DIR = tmp }, function()
      with_env({ TAMLINUX_BIN = "/opt/tamlinux/bin" }, function()
        local ok1 = STATE.set_brightness("HDMI-A-1", "90")
        H.eq(ok1, true)
      end)
      with_env({ TAMLINUX_BIN = nil, HOME = "/home/someone" }, function()
        local ok2 = STATE.set_brightness("HDMI-A-1", "80")
        H.eq(ok2, true)
      end)
    end)
  end)
  restore()
  if not ok then error(err, 0) end
  H.eq(calls[1], { "/opt/tamlinux/bin/tam-brightness-display", "--no-osd", "--monitor", "HDMI-A-1", "90%" })
  H.eq({ calls[2][2], calls[2][3], calls[2][4], calls[2][5] },
    { "--no-osd", "--monitor", "HDMI-A-1", "80%" })
  local allowed = {
    ["/usr/bin/tamlinux/tam-brightness-display"] = true,
    ["/usr/lib/tamlinux/current/bin/tam-brightness-display"] = true,
    ["/usr/bin/tam-brightness-display"] = true,
    ["/home/someone/.local/bin/tam-brightness-display"] = true,
  }
  H.ok(allowed[calls[2][1]], "unexpected helper path " .. tostring(calls[2][1]))
end)

T("set brightness accepts silent success and updates cache", function()
  local tmp = H.tmpdir("state-set")
  with_env({ XDG_RUNTIME_DIR = tmp }, function()
    local restore = stub("command_output", function() return "" end)
    local ok, value = STATE.set_brightness("HDMI-A-1", "90")
    restore()
    H.eq(ok, true); H.eq(value, 90)
    local dirpath = STATE.private_runtime_dir()
    local entry = STATE.read_cache(dirpath, STATE.cache_name("HDMI-A-1"))
    H.eq(entry.percent, 90)
    H.eq(entry.available, true)
    H.eq(entry.lastSuccess, true)
  end)
end)

T("available and unavailable ddc fixtures and staged prefix", function()
  local root = H.tmpdir("state-stage")
  local stage = root .. "/stage"
  local stage_bin = stage .. "/bin"
  local stage_plugin = stage .. "/share/tamlinux/plugins/fred.monitor"
  local stage_host = stage .. "/share/tamlinux/shell/host"
  local run_dir, cwd = root .. "/run", root .. "/cwd"
  for _, d in ipairs({ stage_bin, stage_plugin, stage_host, run_dir, cwd }) do H.mkdirp(d) end
  H.chmod("700", run_dir)
  local staged_state = stage_plugin .. "/fred-monitor-state"
  H.write(staged_state, H.read(PLUGIN .. "/fred-monitor-state"))
  H.chmod("755", staged_state)
  H.write(stage_host .. "/compositor_commands.lua", "return {}\n")
  H.write(stage_host .. "/compositor_backend.lua", [==[
print('[{"id":0,"name":"DP-1","description":"Dell","width":2560,"height":1440,"refreshRate":60.0,"x":0,"y":0,"scale":1.0,"transform":0,"focused":true,"dpmsStatus":true,"disabled":false,"availableModes":[]},{"id":1,"name":"DP-2","description":"NoDDC","width":1920,"height":1080,"refreshRate":60.0,"x":2560,"y":0,"scale":1.0,"transform":0,"focused":false,"dpmsStatus":true,"disabled":false,"availableModes":[]}]')
]==])
  local log_file = root .. "/brightness.log"
  local fake_bright = stage_bin .. "/tam-brightness-display"
  H.write(fake_bright, "#!/bin/sh\n"
    .. "echo \"$*\" >> '" .. log_file .. "'\n"
    .. "mon=''\nval=''\n"
    .. "while [ $# -gt 0 ]; do\n"
    .. "  case \"$1\" in\n"
    .. "    --no-osd) shift ;;\n"
    .. "    --monitor) mon=\"$2\"; shift 2 ;;\n"
    .. "    *) val=\"$1\"; shift ;;\n"
    .. "  esac\n"
    .. "done\n"
    .. "if [ \"$mon\" = 'DP-1' ]; then\n"
    .. "  if [ -z \"$val\" ]; then echo 68; fi\n"
    .. "  exit 0\n"
    .. "fi\n"
    .. "exit 1\n")
  H.chmod("755", fake_bright)
  -- Run WITHOUT TAMLINUX_BIN from a separate cwd: must resolve <stage>/bin helper.
  local env = {
    HOME = root .. "/home", PATH = "/usr/bin",
    XDG_RUNTIME_DIR = run_dir, TAMLINUX_COMPOSITOR_COMMANDS = stage_host,
    LUA_CPATH_5_5 = os.getenv("LUA_CPATH_5_5"),
  }
  local res = H.run({ staged_state }, { env = env, cwd = cwd, timeout = 10 })
  H.eq(res.code, 0, res.out .. res.err)
  local doc = H.json_decode(res.out)
  local by_name = {}
  for _, d in ipairs(doc.displays) do by_name[d.name] = d end
  H.eq(by_name["DP-1"].brightnessAvailable, true)
  H.eq(by_name["DP-1"].brightness, 68)
  H.eq(by_name["DP-2"].brightnessAvailable, false)
  H.eq(by_name["DP-2"].brightness, 0)
  local set_ok = H.run({ staged_state, "--set-brightness", "DP-1", "82" },
    { env = env, cwd = cwd, timeout = 10 })
  H.eq(set_ok.code, 0, set_ok.out .. set_ok.err)
  H.eq(trim(set_ok.out), "82")
  local set_fail = H.run({ staged_state, "--set-brightness", "DP-2", "50" },
    { env = env, cwd = cwd, timeout = 10 })
  H.ok(set_fail.code ~= 0)
end)

return T
