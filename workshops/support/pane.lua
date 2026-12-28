-- The desktop inside a workshop showcase. tam-workshop-showcase puts the
-- line "local root = ..." before this, and the theme's borders and the
-- design's own pane.lua after it.

-- Meta keys and Meta+drag still belong to the desktop outside, so Alt does
-- the same here.
tp.config{
  gaps = 8,
  border_width = 3,
  focus_follows_mouse = true,
  cursor_theme = "Adwaita",
  cursor_size = 24,
  repeat_rate = 40,
  repeat_delay = 250,
  terminal = "tam-last",
}
tp.clear_binds()

tp.rule{ match = { app_id = "^tam%-math$" }, floating = true, position = "center" }

local arrows = { Left = "left", Right = "right", Up = "up", Down = "down" }
for _, mod in ipairs{ "Meta+", "Alt+" } do
  tp.bind(mod .. "q", tp.dsp.close(), { desc = "Close window" })
  tp.bind(mod .. "t", tp.dsp.toggle_float(), { desc = "Toggle window floating/tiling" })
  tp.bind(mod .. "Shift+f", tp.dsp.toggle_fullscreen(), { desc = "Full screen" })
  tp.bind(mod .. "l", tp.dsp.layout("next"), { desc = "Cycle workspace layout" })
  tp.bind(mod .. "Return", tp.dsp.spawn("tam-last"), { desc = "Terminal" })
  tp.bind(mod .. "m", tp.dsp.spawn("tam-math"), { desc = "Calculator" })
  tp.bind(mod .. "Space", tp.dsp.spawn("tam-dock menu toggle"), { desc = "Go menu" })
  for key, direction in pairs(arrows) do
    tp.bind(mod .. key, tp.dsp.focus(direction), { desc = "Focus " .. direction })
    tp.bind(mod .. "Shift+" .. key, tp.dsp.swap(direction), { desc = "Swap " .. direction })
  end
  for tag = 1, 9 do
    local key = "code:" .. tag + 9
    tp.bind(mod .. key, tp.dsp.tag("view", tag), { desc = "Switch to tag " .. tag })
    tp.bind(mod .. "Shift+" .. key, tp.dsp.tag("move", tag), { desc = "Move window to tag " .. tag })
  end
  tp.mouse_bind(mod .. "mouse:272", tp.dsp.mouse_move(), { desc = "Move window or dock" })
  tp.mouse_bind(mod .. "mouse:273", tp.dsp.mouse_move("tam-dock menu toggle start"),
    { desc = "Move window / Start menu" })
end

tp.on("layer.move", function(ev)
  if ev.name == "org.tamlinux.dock" then
    tp.spawn{ "tam-dock", "shell", "setBarPosition", ev.edge }
  end
end)

tp.on("startup", function()
  tp.spawn{ "sh", "-c", 'printf "%s\\n%s\\n" "$WAYLAND_DISPLAY" "$TAM_PANE_SOCKET" > "$1"',
    "sh", root .. "/ready" }
end)
