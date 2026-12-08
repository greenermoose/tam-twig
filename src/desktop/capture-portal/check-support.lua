local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local tests = here .. "/../../../tests"
package.path = tests .. "/lua/?.lua;" .. tests .. "/vendor/?.lua;" .. tests .. "/vendor/?/init.lua;" .. package.path
local C = require("command_test")
local T, P, H = C.T, C.P, C.H

local M = { C = C, T = T, P = P, H = H }

function M.is_socket(path)
  return P.run({ "test", "-S", path }).code == 0
end

function M.run(name, test)
  local suite = T.suite("capture portal")
  suite.test(name, function()
    T.with_tempdir(function(dir)
      local env = H.ambient_env()
      env.PIPEWIRE_REMOTE, env.WAYLAND_DISPLAY, env.WAYLAND_SOCKET = nil, nil, nil
      env.DISPLAY, env.TAM_PANE_SOCKET = nil, nil
      env.XDG_RUNTIME_DIR, env.PIPEWIRE_RUNTIME_DIR = dir, dir
      env.WLR_BACKENDS, env.WLR_RENDERER = "headless", "pixman"
      local children = {}
      local function start(...)
        local handle = P.spawn({ ... }, { env = env, clear_env = true })
        children[#children + 1] = handle
        return handle
      end
      local ok, err = pcall(test, dir, env, start)
      for i = #children, 1, -1 do
        local child = children[i]
        child:signal(15)
        local result = child:finish()
        if not ok then io.stderr:write(result.stdout, result.stderr) end
      end
      if not ok then error(err, 0) end
    end)
  end)
  local ok = suite.run()
  os.exit(ok and 0 or 1)
end

function M.ready(predicate, seconds, child)
  local deadline = P.now() + seconds
  repeat
    if predicate() then return true end
    if child and child:poll() ~= nil then return false end
    P.sleep(0.05)
  until P.now() >= deadline
  return false
end

return M
