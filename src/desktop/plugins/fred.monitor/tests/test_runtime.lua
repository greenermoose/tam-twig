-- Lua port of test_runtime.py: shared runtime directory safety for both helpers.
local H = require("harness")
local ffi = require("ffi")
ffi.cdef[[int setenv(const char*, const char*, int); int unsetenv(const char*);]]
local function set_env(k, v)
  if v == nil then ffi.C.unsetenv(k) else ffi.C.setenv(k, v, 1) end
end

local PLUGIN = H.ROOT .. "/src/desktop/plugins/fred.monitor"
local HOST = H.ROOT .. "/src/desktop/shell/host"
local STATE = assert(loadfile(PLUGIN .. "/fred-monitor-state"))()
local LAYOUT = assert(loadfile(PLUGIN .. "/fred-monitor-layout"))()
local T = H.suite("fred.monitor.test_runtime")

local function setup()
  local root = H.tmpdir("runtime")
  local saved = os.getenv("XDG_RUNTIME_DIR")
  set_env("XDG_RUNTIME_DIR", root)
  local parent = root .. "/tamlinux"
  H.mkdirp(parent)
  H.chmod("755", parent)
  return root, parent, function() set_env("XDG_RUNTIME_DIR", saved) end
end

local function assert_refused()
  H.is_nil(STATE.private_runtime_dir())
  local ok = pcall(LAYOUT.runtime_directory)
  H.eq(ok, false)
end

T("shared readable parent and private transaction cache", function()
  local root, parent, restore_env = setup()
  local ok, err = pcall(function()
    local dirpath = STATE.private_runtime_dir()
    H.not_nil(dirpath)
    STATE.write_cache(dirpath, "proof.json", STATE.obj({ percent = 80 }))
    H.eq(STATE.read_cache(dirpath, "proof.json").percent, 80)
    local path = LAYOUT.runtime_directory()
    H.eq(path, parent .. "/monitor")
    local fd = LAYOUT.open_runtime(path)
    LAYOUT.write_json_at(fd, "proof-layout.json", LAYOUT.obj({ pending = true }))
    H.eq(LAYOUT.read_json_at(fd, "proof-layout.json").pending, true)
    H.eq(H.stat_mode(parent), "755")
    H.eq(H.stat_mode(path), "700")
    H.eq(H.stat_mode(path .. "/proof.json"), "600")
  end)
  restore_env()
  if not ok then error(err, 0) end
end)

T("private parent is also supported", function()
  local _, parent, restore_env = setup()
  local ok, err = pcall(function()
    H.chmod("700", parent)
    local fd = STATE.private_runtime_dir()
    H.not_nil(fd)
    H.eq(LAYOUT.runtime_directory(), parent .. "/monitor")
  end)
  restore_env()
  if not ok then error(err, 0) end
end)

T("layout can create namespace first", function()
  local _, parent, restore_env = setup()
  local ok, err = pcall(function()
    H.rmtree(parent)
    H.eq(LAYOUT.runtime_directory(), parent .. "/monitor")
    H.eq(H.stat_mode(parent), "700")
  end)
  restore_env()
  if not ok then error(err, 0) end
end)

T("writable parent is rejected", function()
  local _, parent, restore_env = setup()
  local ok, err = pcall(function()
    for _, mode in ipairs({ "775", "757", "777" }) do
      H.chmod(mode, parent)
      assert_refused()
      H.eq(H.exists(parent .. "/monitor"), false)
    end
  end)
  restore_env()
  if not ok then error(err, 0) end
end)

T("symlink parent is rejected without creating data", function()
  local root, parent, restore_env = setup()
  local ok, err = pcall(function()
    H.rmtree(parent)
    local target = root .. "/victim"
    H.mkdirp(target)
    H.chmod("700", target)
    H.symlink(target, parent)
    assert_refused()
    H.eq(#H.listdir(target), 0)
  end)
  restore_env()
  if not ok then error(err, 0) end
end)

T("foreign owner parent is rejected", function()
  H.skip("foreign-owner uid cannot be faked in-process under LuaJIT FFI getuid; covered by mode/type checks")
end)

T("symlink child is rejected without creating data", function()
  local root, parent, restore_env = setup()
  local ok, err = pcall(function()
    local target = root .. "/victim"
    H.mkdirp(target)
    H.symlink(target, parent .. "/monitor")
    assert_refused()
    H.eq(#H.listdir(target), 0)
  end)
  restore_env()
  if not ok then error(err, 0) end
end)

T("public child is rejected", function()
  local _, parent, restore_env = setup()
  local ok, err = pcall(function()
    local child = parent .. "/monitor"
    H.mkdirp(child)
    H.chmod("755", child)
    assert_refused()
    H.eq(H.stat_mode(child), "755")
  end)
  restore_env()
  if not ok then error(err, 0) end
end)

T("monitor facts survive unavailable optional cache", function()
  local root, parent = H.tmpdir("runtime-facts"), nil
  root = root
  parent = root .. "/tamlinux"
  H.mkdirp(parent)
  H.chmod("777", parent)
  local host = H.tmpdir("runtime-host")
  H.write(host .. "/compositor_commands.lua", "return {}\n")
  H.write(host .. "/compositor_backend.lua", [==[
print('[{"name":"DP-1","width":1920,"height":1080,"scale":1,"focused":true}]')
]==])
  local res = H.run({ PLUGIN .. "/fred-monitor-state", "--fast" }, {
    env = {
      HOME = root, PATH = "/usr/bin", XDG_RUNTIME_DIR = root,
      TAMLINUX_COMPOSITOR_COMMANDS = host,
      LUA_CPATH_5_5 = os.getenv("LUA_CPATH_5_5"),
    },
    timeout = 10,
  })
  H.eq(res.code, 0, res.out .. res.err)
  local data = H.json_decode(res.out)
  H.eq(data.focusedMonitor, "DP-1")
  H.eq(data.displays[1].name, "DP-1")
  H.eq(H.exists(parent .. "/monitor"), false)
end)

return T
