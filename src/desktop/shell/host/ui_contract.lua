-- Shared UI numbers for the proof. This module does not draw or launch anything.
--
-- Border specs ignore theme section names and return the fallback color and a
-- uniform width. The QML singleton in Tam.Commons.Border follows the same rules.
-- Style token formulas here match Style.qml; the proof compares them.

local M = {}

M.HOT_STATES = { focus = true, hover = true, ["hover-cursor"] = true, hot = true }

-- Python round(): round-half-to-even.
local function py_round(x)
  local floor = math.floor(x)
  local diff = x - floor
  if diff > 0.5 then return floor + 1 end
  if diff < 0.5 then return floor end
  if floor % 2 == 0 then return floor end
  return floor + 1
end

local function width_of(w)
  if type(w) ~= "number" then return 0.0 end
  if w ~= w or w < 0 then return 0.0 end
  return w + 0.0
end

local function sides(w)
  local value = width_of(w)
  return { top = value, right = value, bottom = value, left = value }
end

local function color_or(value)
  if value == nil or value == "" then return "transparent" end
  return value
end

function M.flat(color, w)
  return { color = color_or(color), widths = sides(w), gradient = nil }
end

function M.none()
  return M.flat("transparent", 0)
end

function M.surface_spec(section, token, fallback_color, fallback_width)
  -- Section and token are accepted and ignored. No theme file is read.
  return M.flat(fallback_color, fallback_width)
end

function M.control_spec(state, foreground, accent)
  local hot = M.HOT_STATES[state] == true
  local color
  if hot and accent ~= nil and accent ~= "" then
    color = accent
  else
    color = color_or(foreground)
  end
  return M.flat(color, 1)
end

function M.side(spec, name)
  if type(spec) ~= "table" then return 0.0 end
  local widths = spec.widths
  if type(widths) ~= "table" then return 0.0 end
  return width_of(widths[name] or 0)
end

function M.top(spec)
  return M.side(spec, "top")
end

function M.bottom(spec)
  return M.side(spec, "bottom")
end

function M.needs_overlay(spec)
  if type(spec) ~= "table" then return false end
  local gradient = spec.gradient
  if gradient ~= nil and gradient ~= false and gradient ~= "" then return true end
  local widths = spec.widths
  if type(widths) ~= "table" then return false end
  local first = width_of(widths.top or 0)
  for _, name in ipairs({ "right", "bottom", "left" }) do
    if width_of(widths[name] or 0) ~= first then return true end
  end
  return false
end

function M.can_use_native(spec)
  return M.top(spec) > 0 and not M.needs_overlay(spec)
end

local function finite(value)
  if type(value) ~= "number" then return 0.0 end
  if value ~= value then return 0.0 end
  return value + 0.0
end

function M.wheel_steps(accumulator, delta)
  -- One notch is 120 units. A sign change drops the previous remainder.
  local acc = finite(accumulator)
  local change = math.max(-120.0, math.min(120.0, finite(delta)))
  if acc * change < 0 then acc = 0.0 end
  local total = acc + change
  local steps
  if total >= 0 then steps = math.floor(total / 120) else steps = math.ceil(total / 120) end
  return { steps = math.floor(steps + 0.0), remainder = py_round(total - steps * 120) }
end

local function whole(value)
  if value == math.floor(value) then
    return string.format("%.0f", value)
  end
  return tostring(value)
end

function M.proof_border_line()
  local flat_top = M.top(M.flat("#8eb6c9", 2))
  local surface_top = M.top(M.surface_spec("popups", "border", "#3c4a54", 1))
  local control = M.control_spec("focus", "#d7dde2", "#8eb6c9")
  return ("ui-border flat-top=%s surface-top=%s control-top=%s focus-accent=true normal-foreground=true overlay=false"):format(
    whole(flat_top), whole(surface_top), whole(M.top(control)))
end

function M.proof_wheel_line()
  local parts = {}
  for _, pair in ipairs({ { 0, 120 }, { 0, 60 }, { 60, 60 }, { 100, -20 } }) do
    local result = M.wheel_steps(pair[1], pair[2])
    parts[#parts + 1] = string.format("%.0f,%.0f", result.steps, result.remainder)
  end
  return "ui-wheel " .. table.concat(parts, " ")
end

local function font(base, numer, denom)
  denom = denom or 1
  return math.max(1, py_round(base * numer / denom))
end

local function space(px, factor)
  local scaled = px * factor
  if scaled <= 0 then return 0 end
  return math.max(1, py_round(scaled))
end

function M.proof_token_line(scale)
  local factor = tonumber(scale)
  if factor == nil or factor ~= factor or factor <= 0 or factor > 3 then
    factor = 1.0
  end
  local base = math.max(1, py_round(12 * factor))
  return ("ui-tokens display=%d large=%d subtitle=%d base=%d control=%d slot=%d accent=set fill=set"):format(
    font(base, 2), font(base, 28, 12), font(base, 13, 12), base,
    space(28, factor), math.max(1, py_round(21 * factor)))
end

return M
