--- Minimal bridge for exercising in-process Python subjects from Lua tests.
--- Test logic and assertions stay in Lua; Python only executes the subject and
--- prints a JSON envelope. Snippets call emit(value) to report a result.
local H = require("harness")

local P = {}

function P.python()
  return H.which("python3") or "python3"
end

local PRELUDE = [[
import json, sys
def emit(value):
    sys.stdout.write("__EMIT__" + json.dumps(value) + "\n")
    sys.stdout.flush()
]]

-- P.run(script, opts) -> {code, out, err, emitted}
-- opts: env, cwd, args (argv after script), timeout, raw (skip emit parsing)
function P.run(script, opts)
  opts = opts or {}
  local dir = H.tmpdir("pydriver")
  local file = dir .. "/driver.py"
  H.write(file, PRELUDE .. script .. "\n")
  local argv = { P.python(), "-I", file }
  for _, a in ipairs(opts.args or {}) do argv[#argv + 1] = a end
  local res = H.run(argv, { env = opts.env, cwd = opts.cwd, timeout = opts.timeout,
    input = opts.input })
  if opts.raw then return res end
  local emitted = nil
  for line in (res.out .. "\n"):gmatch("(.-)\n") do
    if line:sub(1, 8) == "__EMIT__" then
      emitted = H.json_decode(line:sub(9))
    end
  end
  res.emitted = emitted
  return res
end

-- Run and demand exit 0 plus exactly one emitted value; return the value.
function P.eval(script, opts)
  local res = P.run(script, opts)
  if res.code ~= 0 then
    error("python driver exited " .. res.code .. ": " .. res.err .. res.out, 2)
  end
  if res.emitted == nil then
    error("python driver emitted nothing: " .. res.err .. res.out, 2)
  end
  return res.emitted
end

return P
