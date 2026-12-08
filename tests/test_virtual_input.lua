--- Unit tests for WaylandVirtualInput and input synthesis helpers.
local H = require("harness")
local P = require("pydriver")

local ROOT = H.ROOT

local T = H.suite("test_virtual_input")

local DRIVER = ([==[
import json, sys
sys.path.insert(0, "DESKTOP")
from virtual_input import (CHAR_TO_KEY, EVDEV_KEYS, MODIFIER_SPECS,
    EmergencyStopError, interpolate_path, parse_chord, resolve_evdev_key,
    resolve_modifiers, trigger_emergency_stop, wl_fixed_from_double)
CALL = sys.argv[1]
ARGS = json.loads(sys.stdin.read() or "[]")
result = eval(CALL)(*ARGS)
def conv(v):
    if isinstance(v, tuple):
        return [conv(x) for x in v]
    if isinstance(v, (set, frozenset)):
        return sorted(v)
    if isinstance(v, list):
        return [conv(x) for x in v]
    return v
emit(conv(result))
]==]):gsub("DESKTOP", ROOT .. "/src/desktop")

local function vi(call, args)
  local res = P.run(DRIVER, { args = { call }, input = H.json_encode(args or {}),
    cwd = ROOT })
  H.eq(res.code, 0, res.err .. res.out)
  H.not_nil(res.emitted, "no emit for " .. call)
  return res.emitted
end

T("resolve evdev key names", function()
  for _, c in ipairs({ { "ESCAPE", 1 }, { "ESC", 1 }, { "RETURN", 28 }, { "ENTER", 28 },
    { "Q", 16 }, { "BACKSPACE", 14 }, { "SPACE", 57 }, { "1", 2 }, { "0", 11 },
    { "KP_1", 79 } }) do
    H.eq(vi("resolve_evdev_key", { c[1] }), c[2], c[1])
  end
end)

T("resolve evdev key xkb code", function()
  H.eq(vi("resolve_evdev_key", { "code:10" }), 2)
  H.eq(vi("resolve_evdev_key", { "code:19" }), 11)
  H.eq(vi("resolve_evdev_key", { "code:87" }), 79)
end)

T("resolve modifiers", function()
  local evdev = P.eval(([==[
import sys
sys.path.insert(0, "DESKTOP")
from virtual_input import EVDEV_KEYS, MODIFIER_SPECS
emit({"evdev": EVDEV_KEYS, "specs": {k: v[1] for k, v in MODIFIER_SPECS.items()}})
]==]):gsub("DESKTOP", ROOT .. "/src/desktop"), { cwd = ROOT })
  local function has(list, v)
    for _, x in ipairs(list) do if x == v then return true end end
    return false
  end
  local out = vi("resolve_modifiers", { { "META", "SHIFT" } })
  H.ok(has(out[1], evdev.evdev.LEFTMETA))
  H.ok(has(out[1], evdev.evdev.LEFTSHIFT))
  H.eq(out[2], evdev.specs.META + evdev.specs.SHIFT)
  out = vi("resolve_modifiers", { { "CTRL", "ALT" } })
  H.ok(has(out[1], evdev.evdev.LEFTCTRL))
  H.ok(has(out[1], evdev.evdev.LEFTALT))
  H.eq(out[2], evdev.specs.CTRL + evdev.specs.ALT)
end)

T("parse chord", function()
  H.eq(vi("parse_chord", { "META + RETURN" }), { { "META" }, "RETURN" })
  H.eq(vi("parse_chord", { "META + SHIFT + U" }), { { "META", "SHIFT" }, "U" })
  H.eq(vi("parse_chord", { "META + mouse:273" }), { { "META" }, "mouse:273" })
  H.eq(vi("parse_chord", { "CTRL + ALT + DELETE" }), { { "CTRL", "ALT" }, "DELETE" })
end)

T("interpolate path", function()
  local pts = vi("interpolate_path", { 0, 0, 100, 100, 5 })
  H.ok(#pts >= 2)
  H.eq(pts[#pts], { 100, 100 })
  for i = 2, #pts do
    H.greater_eq(pts[i][1], pts[i - 1][1])
    H.greater_eq(pts[i][2], pts[i - 1][2])
  end
end)

T("wl fixed from double", function()
  H.eq(vi("wl_fixed_from_double", { 0.0 }), 0)
  H.eq(vi("wl_fixed_from_double", { 1.0 }), 256)
  H.eq(vi("wl_fixed_from_double", { 0.5 }), 128)
  H.eq(vi("wl_fixed_from_double", { -1.0 }), -256)
end)

T("char to key coverage", function()
  local missing = P.eval(([==[
import sys
sys.path.insert(0, "DESKTOP")
from virtual_input import CHAR_TO_KEY, EVDEV_KEYS
bad = [ch for ch in "abcdefghijklmnopqrstuvwxyz0123456789!@#$%^&*()-_=+[]{}|;:'\",.<>/? \t\n"
       if ch not in CHAR_TO_KEY or CHAR_TO_KEY[ch][0] not in EVDEV_KEYS]
emit(bad)
]==]):gsub("DESKTOP", ROOT .. "/src/desktop"), { cwd = ROOT })
  H.eq(missing, {})
end)
