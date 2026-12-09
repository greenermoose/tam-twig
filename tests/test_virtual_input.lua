--- Unit tests for WaylandVirtualInput and input synthesis helpers.
local H = require("harness")

local ROOT = H.ROOT

local T = H.suite("test_virtual_input")

local VI = assert(dofile(ROOT .. "/src/desktop/virtual_input.lua"))

T("resolve evdev key names", function()
  for _, c in ipairs({ { "ESCAPE", 1 }, { "ESC", 1 }, { "RETURN", 28 }, { "ENTER", 28 },
    { "Q", 16 }, { "BACKSPACE", 14 }, { "SPACE", 57 }, { "1", 2 }, { "0", 11 },
    { "KP_1", 79 } }) do
    H.eq(VI.resolve_evdev_key(c[1]), c[2], c[1])
  end
end)

T("resolve evdev key xkb code", function()
  H.eq(VI.resolve_evdev_key("code:10"), 2)
  H.eq(VI.resolve_evdev_key("code:19"), 11)
  H.eq(VI.resolve_evdev_key("code:87"), 79)
end)

T("resolve modifiers", function()
  local function has(list, v)
    for _, x in ipairs(list) do if x == v then return true end end
    return false
  end
  local codes, mask = VI.resolve_modifiers({ "META", "SHIFT" })
  H.ok(has(codes, VI.EVDEV_KEYS.LEFTMETA))
  H.ok(has(codes, VI.EVDEV_KEYS.LEFTSHIFT))
  H.eq(mask, VI.MODIFIER_SPECS.META[2] + VI.MODIFIER_SPECS.SHIFT[2])
  codes, mask = VI.resolve_modifiers({ "CTRL", "ALT" })
  H.ok(has(codes, VI.EVDEV_KEYS.LEFTCTRL))
  H.ok(has(codes, VI.EVDEV_KEYS.LEFTALT))
  H.eq(mask, VI.MODIFIER_SPECS.CTRL[2] + VI.MODIFIER_SPECS.ALT[2])
end)

T("parse chord", function()
  local mods, key = VI.parse_chord("META + RETURN")
  H.eq(mods, { "META" }); H.eq(key, "RETURN")
  mods, key = VI.parse_chord("META + SHIFT + U")
  H.eq(mods, { "META", "SHIFT" }); H.eq(key, "U")
  mods, key = VI.parse_chord("META + mouse:273")
  H.eq(mods, { "META" }); H.eq(key, "mouse:273")
  mods, key = VI.parse_chord("CTRL + ALT + DELETE")
  H.eq(mods, { "CTRL", "ALT" }); H.eq(key, "DELETE")
end)

T("interpolate path", function()
  local pts = VI.interpolate_path(0, 0, 100, 100, 5)
  H.ok(#pts >= 2)
  H.eq(pts[#pts], { 100, 100 })
  for i = 2, #pts do
    H.greater_eq(pts[i][1], pts[i - 1][1])
    H.greater_eq(pts[i][2], pts[i - 1][2])
  end
end)

T("wl fixed from double", function()
  H.eq(VI.wl_fixed_from_double(0.0), 0)
  H.eq(VI.wl_fixed_from_double(1.0), 256)
  H.eq(VI.wl_fixed_from_double(0.5), 128)
  H.eq(VI.wl_fixed_from_double(-1.0), -256)
end)

T("char to key coverage", function()
  local missing = {}
  for ch in ("abcdefghijklmnopqrstuvwxyz0123456789!@#$%^&*()-_=+[]{}|;:'\",.<>/? \t\n"):gmatch(".") do
    if not VI.CHAR_TO_KEY[ch] or not VI.EVDEV_KEYS[VI.CHAR_TO_KEY[ch][1]] then
      missing[#missing + 1] = ch
    end
  end
  H.eq(missing, {})
end)
