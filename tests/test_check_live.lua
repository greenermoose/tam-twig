--- tests/check-live helpers (moved from tam-stem's theme tests, D303).
local H = require("harness")

local ROOT = H.ROOT

local T = H.suite("test_check_live")

local CL = assert(dofile(ROOT .. "/tests/check-live"))

T("ipc health rejects the shadowed qml palette", function()
  local palette = { foreground = "#a9b1d6", background = "#1a1b26",
    accent = "#7aa2f7", muted = "#414868" }
  local undefined = {}
  for k in pairs(palette) do undefined[k] = "undefined" end
  local results = {
    CL.valid_theme_state(H.json_encode(palette)),
    CL.valid_theme_state(H.json_encode(undefined)),
    CL.valid_theme_state("{}"),
    CL.valid_theme_state("[]"),
    CL.valid_theme_state("null"),
    CL.valid_theme_state("broken JSON"),
  }
  H.eq(results, { true, false, false, false, false, false })
end)
