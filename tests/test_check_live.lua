--- tests/check-live helpers (moved from tam-stem's theme tests, D303).
local H = require("harness")
local P = require("pydriver")

local ROOT = H.ROOT

local T = H.suite("test_check_live")

T("ipc health rejects the shadowed qml palette", function()
  local out = P.eval([==[
import runpy
ns = runpy.run_path("tests/check-live")
valid = ns["valid_theme_state"]
import json
palette = {"foreground": "#a9b1d6", "background": "#1a1b26",
           "accent": "#7aa2f7", "muted": "#414868"}
results = [valid(json.dumps(palette)),
           valid(json.dumps(dict.fromkeys(palette, "undefined")))]
for value in ("{}", "[]", "null", "broken JSON"):
    results.append(valid(value))
emit(results)
]==], { cwd = ROOT })
  H.eq(out, { true, false, false, false, false, false })
end)

