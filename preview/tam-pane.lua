-- Start tam-pane with the dock's build directory first on PATH.
tp.on("startup", function()
  tp.spawn{"tam-dock", "--menu-control"}
end)

tp.bind("Meta+Space", function()
  tp.spawn{"tam-dock", "menu", "toggle"}
end, { desc = "Dock Go menu" })
tp.bind("Ctrl+F12", function()
  tp.spawn{"tam-dock", "menu", "toggle", "apps"}
end, { desc = "Dock Apps menu" })
-- In a nested preview the desktop outside takes Meta+drag, so Alt works too.
for _, mod in ipairs{"Meta", "Alt"} do
  tp.mouse_bind(mod .. "+mouse:272", tp.dsp.mouse_move(),
    { desc = "Move window or dock" })
end
tp.on("layer.move", function(ev)
  if ev.name == "org.tamlinux.dock" then
    tp.spawn{"tam-dock", "shell", "setBarPosition", ev.edge}
  end
end)
tp.mouse_bind("Meta+mouse:273", tp.dsp.mouse_move("tam-dock menu toggle start"),
  { desc = "Move window / Dock Start menu" })
