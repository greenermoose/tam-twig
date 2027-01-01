--- Evaluate the session defaults with a recording harness, never a live one.
local H = require("harness")

local ROOT = H.ROOT
local DESKTOP = ROOT .. "/src/desktop"
local SESSION = DESKTOP .. "/session"
local LUA = os.getenv("LUA") or "lua5.5"

local T = H.suite("test_session_defaults")

local function stage_pane_session()
  local tmp = H.tmpdir("pane-session-env")
  local bin = tmp .. "/package/bin"
  local session = tmp .. "/package/share/tamlinux/session"
  local config = tmp .. "/config/tamlinux/session/tam-pane.lua"
  H.mkdirp(bin)
  H.mkdirp(session)
  H.mkdirp(tmp .. "/config/tamlinux/session")
  H.mkdirp(tmp .. "/home")
  H.write(config, "")
  local pane = bin .. "/tam-pane"
  H.write(pane, "#!/bin/sh\nexit 0\n")
  H.chmod("755", pane)
  local theme_init = bin .. "/tam-theme-init"
  H.write(theme_init, "#!/bin/sh\nexit 0\n")
  H.chmod("755", theme_init)
  H.write(session .. "/session-owner.lua", [==[
local ffi = require("ffi")
ffi.cdef[[
extern char **environ;
]]
local parts = {}
local ep = ffi.C.environ
local i = 0
while ep[i] ~= nil do
  local entry = ffi.string(ep[i])
  local k, v = entry:match("^([^=]*)=(.*)$")
  if k then parts[#parts + 1] = string.format("%q:%q", k, v) end
  i = i + 1
end
print("{" .. table.concat(parts, ",") .. "}")
]==])
  local start = bin .. "/tam-pane-session"
  H.write(start, H.read(SESSION .. "/tam-pane-session"))
  H.chmod("755", start)
  return tmp, start
end

T("editor default uses tam-launch-editor and preserves personal choices", function()
  local tmp, start = stage_pane_session()
  for _, c in ipairs({
    { nil, "tam-launch-editor --inline" },
    { "", "tam-launch-editor --inline" },
    { "micro", "micro" },
    { "/personal/editor --wait", "/personal/editor --wait" },
  }) do
    local old, expected = c[1], c[2]
    local env = {
      HOME = tmp .. "/home",
      PATH = "/usr/bin:/bin",
      XDG_CONFIG_HOME = tmp .. "/config",
      LUA_CPATH_5_5 = os.getenv("LUA_CPATH_5_5"),
    }
    if old ~= nil then env.EDITOR = old end
    local r = H.run({ start }, { env = env, timeout = 10 })
    H.eq(r.code, 0, r.err)
    local got = H.json_decode(r.out)
    H.eq(got.EDITOR, expected, "editor=" .. tostring(old))
  end
end)

T("tam pane session sets desktop defaults, keeps user roots, and clears stale sockets", function()
  local tmp, start = stage_pane_session()
  local env = {
    HOME = tmp .. "/home",
    PATH = "/usr/bin:/bin",
    XDG_CONFIG_HOME = tmp .. "/config",
    XDG_STATE_HOME = tmp .. "/state",
    LUA_CPATH_5_5 = os.getenv("LUA_CPATH_5_5"),
    TAMLINUX_MENU_EXTENSION = "/personal-menu",
    WAYLAND_DISPLAY = "wayland-stale",
    WAYLAND_SOCKET = "99",
    DISPLAY = ":99",
    TAM_PANE_SOCKET = "/tmp/stale-pane.sock",
    HYPRLAND_INSTANCE_SIGNATURE = "stale-hypr",
  }
  local r = H.run({ start }, { env = env, timeout = 10 })
  H.eq(r.code, 0, r.err)
  local got = H.json_decode(r.out)
  H.eq(got.XDG_CONFIG_HOME, tmp .. "/config")
  H.eq(got.TAMLINUX_MENU_EXTENSION, "/personal-menu")
  H.eq(got.TAMLINUX_SESSION, "1")
  H.eq(got.XDG_CURRENT_DESKTOP, "tam-pane")
  H.eq(got.XDG_SESSION_DESKTOP, "tam-pane")
  H.eq(got.XDG_SESSION_TYPE, "wayland")
  H.eq(got.TERMINAL, "tam-launch-terminal")
  H.eq(got.TAMLINUX_STAY_AWAKE_FILE, tmp .. "/state/tamlinux/stay-awake")
  H.eq(got.WAYLAND_DISPLAY, nil)
  H.eq(got.WAYLAND_SOCKET, nil)
  H.eq(got.DISPLAY, nil)
  H.eq(got.TAM_PANE_SOCKET, nil)
  H.eq(got.HYPRLAND_INSTANCE_SIGNATURE, nil)
end)

T("tam pane session defaults evaluate in sandbox contract", function()
  local temp = H.tmpdir("pane-session")
  local home = temp
  local share_lua = SESSION .. "/tam-pane.lua"
  local user_lua = home .. "/user-tam-pane.lua"
  H.write(user_lua, "local code, err = tp.read_file(" .. string.format("%q", share_lua) .. ")\n"
    .. "assert(code, err)\n"
    .. "assert(load(code, " .. string.format("%q", "@" .. share_lua) .. ', "t"))()\n')
  local harness = home .. "/harness.lua"
  H.write(harness, [==[
local real_open = io.open
io = nil; os = nil; package = nil; debug = nil; dofile = nil; loadfile = nil
local hooks = {}
tp = {
  home = "",
  config_dir = "",
  read_file = function(path)
    -- arg[2] selects the GTK-free profile with that input method (or "default").
    -- arg[3] optionally overrides /etc/vconsole.conf XKBLAYOUT.
    if arg[2] and arg[2] ~= "default" and path == "/usr/share/chromium-tamlinux/profile" then return "native\n" end
    if arg[2] and arg[2] ~= "default" and path == "/etc/tamlinux/input-method" then return arg[2] .. "\n" end
    if arg[3] and path == "/etc/vconsole.conf" then return "XKBLAYOUT=" .. arg[3] .. "\n" end
    local f, err = real_open(path, "rb")
    if not f then return nil, err end
    local data = f:read("*a"); f:close(); return data
  end,
  include = function(path, opt)
    local f, err = real_open(path, "rb")
    if not f then if opt then return false end error(err) end
    local data = f:read("*a"); f:close()
    assert(load(data, "@" .. path, "t"))(); return true
  end,
  config = function(t)
    print("CONFIG\t" .. tostring(t.terminal or "") .. "\t" .. tostring(t.cursor_theme or ""))
    print("KB\t" .. tostring(t.kb_layout or "") .. "\t" .. tostring(t.kb_variant or "") .. "\t" .. tostring(t.kb_options or ""))
  end,
  dsp = setmetatable({}, { __index = function(_, k) return function(v) return k .. ":" .. tostring(v or "") end end }),
  clear_binds = function() end,
  rule = function() end,
  monitor = function() end,
  mouse_bind = function(k, a) print("MOUSE\t" .. k .. "=" .. tostring(a)) end,
  bind = function(k, a) print("BIND\t" .. k .. "=" .. tostring(a)) end,
  on = function(ev, fn) hooks[ev] = fn end,
  spawn = function(cmd) print("SPAWN\t" .. (type(cmd) == "table" and table.concat(cmd, " ") or cmd)) end,
  capture = function(cmd)
    if type(cmd) == "table" then print("CAPTURE\t" .. table.concat(cmd, " "))
    else print("CAPTURE\t" .. tostring(cmd)) end
  end,
}
local Entry, err = tp.read_file(arg[1])
assert(Entry, err)
assert(load(Entry, "@" .. arg[1], "t"))()
if hooks.startup then hooks.startup() end
]==])
  local r = H.run({ LUA, harness, user_lua }, { timeout = 10 })
  H.eq(r.code, 0, r.err)
  H.contains(r.out, "CONFIG\ttam-launch-terminal --tam-last\tAdwaita")
  H.contains(r.out, "BIND\tMeta+Return=spawn:tam-launch-terminal --tam-last")
  H.contains(r.out, "SPAWN\t/usr/bin/lua5.5 /usr/lib/tamlinux/current/share/tamlinux/session/session-owner.lua ready")
  H.contains(r.out, "CAPTURE\txdg-desktop-portal-tamlinux")
  local ci = r.out:find("CAPTURE\txdg-desktop-portal-tamlinux", 1, true)
  local si = r.out:find("SPAWN\t/usr/bin/lua5.5 /usr/lib/tamlinux/current/share/tamlinux/session/session-owner.lua ready", 1, true)
  H.not_nil(ci)
  H.not_nil(si)
  H.less(ci, si)

  -- Void's libibus lists a GTK emoji extension that the images leave out,
  -- and the daemon exits if it cannot start it.
  local ibus = H.run({ LUA, harness, user_lua, "ibus" }, { timeout = 10 })
  H.eq(ibus.code, 0, ibus.err)
  H.contains(ibus.out, "SPAWN\t/usr/bin/ibus-daemon --panel=/usr/lib/ibus/ibus-wayland --emoji-extension=disable\n")

  -- KB01: both session branches use compose:menu, preserving shift cancel and group toggles.
  local std_us = H.run({ LUA, harness, user_lua, "default", "us" }, { timeout = 10 })
  H.eq(std_us.code, 0, std_us.err)
  H.contains(std_us.out, "KB\tus\t\tcompose:menu,shift:both_capslock_cancel\n")

  local std_ru = H.run({ LUA, harness, user_lua, "default", "ru" }, { timeout = 10 })
  H.eq(std_ru.code, 0, std_ru.err)
  H.contains(std_ru.out, "KB\tus,ru\t,\tcompose:menu,shift:both_capslock_cancel,grp:alts_toggle\n")

  local nat_us = H.run({ LUA, harness, user_lua, "native", "us" }, { timeout = 10 })
  H.eq(nat_us.code, 0, nat_us.err)
  H.contains(nat_us.out, "KB\tus\t\tcompose:menu\n")
  H.contains(nat_us.out, "SPAWN\ttam-input us  compose:menu\n")

  local nat_ru = H.run({ LUA, harness, user_lua, "native", "ru" }, { timeout = 10 })
  H.eq(nat_ru.code, 0, nat_ru.err)
  H.contains(nat_ru.out, "KB\tus,ru\t,\tcompose:menu,grp:alt_shift_toggle\n")
  H.contains(nat_ru.out, "SPAWN\ttam-input us,ru , compose:menu,grp:alt_shift_toggle\n")
end)

T("key repeat follows the file tam-balm reads", function()
  local temp = H.tmpdir("pane-repeat")
  local cfg = temp .. "/config"
  H.mkdirp(cfg .. "/tamlinux")
  local harness = temp .. "/harness.lua"
  H.write(harness, [=[
local real_open, say = io.open, print
io = nil; os = nil; package = nil; debug = nil; dofile = nil; loadfile = nil
local function nothing() end
tp = setmetatable({
  home = "",
  config_dir = arg[2],
  read_file = function(path)
    local f, err = real_open(path, "rb")
    if not f then return nil, err end
    local data = f:read("*a"); f:close(); return data
  end,
  config = function(t)
    if t.repeat_rate then say("REPEAT " .. t.repeat_delay .. " " .. t.repeat_rate) end
  end,
  idle_power = function(t)
    say("IDLE " .. t.blank_after .. " " .. t.suspend_after .. " " .. t.suspend_command)
  end,
  dsp = setmetatable({}, { __index = function() return nothing end }),
}, { __index = function() return nothing end })
assert(load(assert(tp.read_file(arg[1])), "@" .. arg[1], "t"))()
]=])
  local function run(text)
    if text then H.write(cfg .. "/tamlinux/keyboard.ini", text) end
    local r = H.run({ LUA, harness, SESSION .. "/tam-pane.lua", cfg }, { timeout = 10 })
    H.eq(r.code, 0, r.err)
    return r.out
  end
  local warning = "keyboard.ini is not all understood"
  for _, c in ipairs({
    { nil, "250 40" }, -- no file
    { "# mine\n[repeat]\ndelay = 600\nrate = 25\n", "600 25" },
    { "[repeat]\ndelay=1\nrate: 200", "1 200" },
    { "[repeat]\r\nrate = 30\r\n", "250 30" },
    { "[other]\nrate = 9\n", "250 40" },
    { "[repeat]\ndelay = 0\nrate = 30\n", "250 30", true },
    { "[repeat]\nrate = 201\ndelay = 5000\n", "5000 40", true },
    { "[repeat]\ndelay = 300 # no\nspeed = 2\nnonsense\n", "250 40", true },
  }) do
    local out = run(c[1])
    H.contains(out, "REPEAT " .. c[2] .. "\n")
    H.eq(out:find(warning, 1, true) ~= nil, c[3] == true, tostring(c[1]))
  end
  -- So do the idle times.
  for _, c in ipairs({
    { "[idle]\nsuspend_after = 1800\n", "300 1800" },
    { "[idle]\nblank_after = 0\nsuspend_after = 0\n", "0 0" },
    { "[idle]\nblank_after = 60\nsuspend_after = 86401\n", "60 0", true },
  }) do
    H.contains(run(), "IDLE 300 0 tam-suspend-unless-stay-awake\n")
    H.write(cfg .. "/tamlinux/idle.ini", c[1])
    local out = run()
    H.contains(out, "IDLE " .. c[2] .. " tam-suspend-unless-stay-awake\n")
    H.eq(out:find("idle.ini is not all understood", 1, true) ~= nil, c[3] == true, c[1])
    os.remove(cfg .. "/tamlinux/idle.ini")
  end
end)

T("tam-pane.lua skips macros.lua when actions file exists", function()
  local temp = H.tmpdir("pane-actions-skip")
  local cfg = temp .. "/config"
  H.mkdirp(cfg .. "/tamlinux/tam-pane")
  H.write(cfg .. "/tamlinux/tam-pane/macros.lua", 'tp.bind("Meta+Alt+m", "legacy")\n')
  local share_lua = SESSION .. "/tam-pane.lua"
  local harness = temp .. "/harness.lua"
  H.write(harness, [==[
local real_open = io.open
io = nil; os = nil; package = nil; debug = nil; dofile = nil; loadfile = nil
tp = {
  home = "",
  config_dir = arg[2],
  read_file = function(path)
    local f, err = real_open(path, "rb")
    if not f then return nil, err end
    local data = f:read("*a"); f:close(); return data
  end,
  include = function(path, opt)
    local f, err = real_open(path, "rb")
    if not f then if opt then return false end error(err) end
    local data = f:read("*a"); f:close()
    assert(load(data, "@" .. path, "t"))(); return true
  end,
  config = function() end,
  dsp = setmetatable({}, { __index = function(_, k) return function(v) return k .. ":" .. tostring(v or "") end end }),
  clear_binds = function() end,
  rule = function() end,
  monitor = function() end,
  mouse_bind = function() end,
  bind = function(k, a) print("BIND\t" .. k .. "=" .. tostring(a)) end,
  on = function() end,
  spawn = function() end,
  capture = function() end,
}
local code, err = tp.read_file(arg[1])
assert(code, err)
assert(load(code, "@" .. arg[1], "t"))()
]==])

  local r_before = H.run({ LUA, harness, share_lua, cfg }, { timeout = 10 })
  H.eq(r_before.code, 0, r_before.err)
  H.contains(r_before.out, "BIND\tMeta+Alt+m=legacy\n")

  H.write(cfg .. "/tamlinux/actions", "version 1\n")
  local r_after = H.run({ LUA, harness, share_lua, cfg }, { timeout = 10 })
  H.eq(r_after.code, 0, r_after.err)
  H.ok(not r_after.out:find("BIND\tMeta+Alt+m=legacy", 1, true), "macros.lua should not be included when actions exists")
end)

T("tam-pane.lua binds Meta+g to focused program Guide page or desktop Guide", function()
  local temp = H.tmpdir("pane-meta-g")
  local cfg = temp .. "/config"
  H.mkdirp(cfg .. "/tamlinux")
  local harness = temp .. "/harness.lua"
  H.write(harness, [==[
local real_open = io.open
io = nil; os = nil; package = nil; debug = nil; dofile = nil; loadfile = nil
local binds = {}
local cur_win = nil
local spawned = {}
tp = {
  home = "",
  config_dir = arg[2],
  read_file = function(path)
    local f, err = real_open(path, "rb")
    if not f then return nil, err end
    local data = f:read("*a"); f:close(); return data
  end,
  include = function(path, opt)
    local f, err = real_open(path, "rb")
    if not f then if opt then return false end error(err) end
    local data = f:read("*a"); f:close()
    assert(load(data, "@" .. path, "t"))(); return true
  end,
  config = function() end,
  focused_window = function() return cur_win end,
  dsp = setmetatable({
    spawn = function(cmd)
      return function() spawned[#spawned + 1] = cmd end
    end,
  }, { __index = function() return function() return function() end end end }),
  clear_binds = function() end,
  rule = function() end,
  monitor = function() end,
  mouse_bind = function() end,
  bind = function(k, a) binds[k] = a end,
  on = function() end,
  spawn = function() end,
  capture = function() end,
}
assert(load(assert(tp.read_file(arg[1])), "@" .. arg[1], "t"))()
assert(type(binds["Meta+g"]) == "function", "Meta+g not bound")
tp.guide = function() return true end
binds["Meta+g"]()
assert(#spawned == 0)
tp.guide = function() return false end
cur_win = { app_id = "tam-file" }; binds["Meta+g"]()
cur_win = { app_id = "tam-last" }; binds["Meta+g"]()
cur_win = { app_id = "firefox" }; binds["Meta+g"]()
cur_win = nil; binds["Meta+g"]()
for _, s in ipairs(spawned) do print("SPAWN\t" .. s) end
]==])
  local r = H.run({ LUA, harness, SESSION .. "/tam-pane.lua", cfg }, { timeout = 10 })
  H.eq(r.code, 0, r.err)
  H.contains(r.out, "SPAWN\ttam show --gui help/programs/tam-file.html\n")
  H.contains(r.out, "SPAWN\ttam show --gui help/programs/tam-last.html\n")
  local n = 0
  for _ in r.out:gmatch("SPAWN\ttam show %-%-gui help/programs/tam%-pane%.html\n") do n = n + 1 end
  H.eq(n, 2)
end)
