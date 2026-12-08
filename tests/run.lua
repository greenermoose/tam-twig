#!/usr/bin/env luajit
--- LuaJIT test runner: luajit tests/run.lua tests/test_foo.lua [...]
--- Prints "<name> ... ok|FAIL|skipped 'reason'" per test and a final
--- "OK (skipped=N)" / "FAILED (...)" summary (parsed by tests/check-all).
local script_path = debug.getinfo(1, "S").source:match("^@(.*)$")
local script_dir = script_path:match("^(.*)/[^/]*$")
local tests_dir = script_dir:match("^(.*)/[^/]*$") and script_dir or "tests"
-- script is tests/run.lua: tests_dir == <root>/tests, root == parent of tests
local root = script_dir:match("^(.*)/[^/]*$") or "."
package.path = script_dir .. "/lua/?.lua;" .. script_dir .. "/vendor/?/init.lua;"
  .. script_dir .. "/vendor/?.lua;" .. package.path

local H = require("harness")
-- Absolute repo root: relative roots break symlinks created by tests.
do
  local p = io.popen("cd " .. H.q(root) .. " && pwd")
  local abs = p:read("*l")
  p:close()
  H.ROOT = abs or root
end

local T = require("tam_test")
os.exit(T.main(arg, function(file)
  H.take_suites()
  assert(loadfile(file))()
  return H.take_suites()
end, H.cleanup_tmpdirs))
