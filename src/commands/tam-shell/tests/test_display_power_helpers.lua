-- Lua port of test_display_power_helpers.py.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. here .. "/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local H = require("helpers")
local S = T.suite("tam-display-power-helpers")

local MONITORS = {
  { name = "eDP-1", focused = true, disabled = false, dpmsStatus = true, scale = 2, make = "Fixture", model = "LCD" },
  { name = "DP-2", focused = false, disabled = false, dpmsStatus = true, scale = 1, make = "Fixture", model = "LCD" },
}
local STUB_NAMES = { "qs", "tam-dock", "tam-timezone", "busctl", "setsid", "tam-app",
  "tam-launch-terminal", "xdg-terminal-exec", "codex", "mise", "wpctl", "pactl", "pgrep",
  "tam-pane", "hyprctl", "brightnessctl", "ddcutil", "pidof", "pidwait", "pkill", "hyprlock",
  "systemctl", "logger" }

local function exists(p) return P.run({ "test", "-e", p }).code == 0 end
local function read(p) return P.read(p) end
local function write(p, s) P.write(p, s) end
local function mkdirp(p) P.run({ "mkdir", "-p", p }) end
local function contains_call(c, name, args)
  for _, a in ipairs(c.calls_args(name)) do if pcall(T.eq, a, args) then return true end end
  return false
end

local function with_ctx(fn)
  T.with_tempdir(function(dir)
    local c = H.make_ctx(dir, { stub = H.DISPLAY_STUB, stub_names = STUB_NAMES,
      install_names = H.DISPLAY_NAMES,
      extra_coreutils = { "lua5.5", "flock", "free", "swapon", "zramctl" } })
    c.env.XDG_STATE_HOME = dir .. "/state"
    c.env.HYPRLAND_INSTANCE_SIGNATURE = "fixture"
    c.env.TEST_MONITORS = H.json.encode(MONITORS)
    c.backlight = dir .. "/backlight"; mkdirp(c.backlight .. "/intel_backlight")
    c.leds = dir .. "/leds"; mkdirp(c.leds .. "/fixture::kbd_backlight")
    c.env.TAMLINUX_BACKLIGHT_PATH = c.backlight
    c.env.TAMLINUX_LEDS_PATH = c.leds
    c.env.TAMLINUX_LID_PATH = dir .. "/lid"
    c.env.TAMLINUX_DRM_PATH = dir .. "/drm"
    c.env.TAMLINUX_HYPRLOCK_PAM = dir .. "/no-pam"
    fn(c)
  end)
end

local function block_recovery(c)
  local path = c.root .. "/state/tamlinux/settings-recovery"
  mkdirp(path:match("^(.*)/[^/]+$"))
  write(path, "blocked")
end

S.test("internal low brightness step and failed set", function()
  with_ctx(function(c)
    local r = c.run("tam-brightness-display", { "--no-osd", "+5%" }, { TEST_BRIGHTNESS = "3" })
    T.eq(r.code, 0, r.stderr)
    T.eq(contains_call(c, "brightnessctl", { "-d", "intel_backlight", "set", "4%" }), true)
    T.neq(c.run("tam-brightness-display", { "100%" }, { TEST_BRIGHTNESS_STATUS = "1" }).code, 0)
    T.eq(c.calls("qs"), {})
  end)
end)

S.test("display dpms skip lit and propagate dispatch failure", function()
  with_ctx(function(c)
    T.eq(c.run("tam-brightness-display", { "on" }).code, 0)
    local dispatched = {}
    for _, a in ipairs(c.calls_args("tam-pane")) do
      if a[1] == "msg" and a[2] == "dispatch" then dispatched[#dispatched + 1] = a end
    end
    T.eq(dispatched, {})
    T.neq(c.run("tam-brightness-display", { "off" }, { TEST_PANE_STATUS = "1" }).code, 0)
    T.eq(c.calls("brightnessctl"), {})
  end)
end)

S.test("ddc cache and failed write invalidation", function()
  with_ctx(function(c)
    T.eq(c.run("tam-brightness-display-ddc", { "DP-2" }).stdout, "40\n")
    T.eq(c.run("tam-brightness-display-ddc", { "DP-2", "+5%" }).stdout, "45\n")
    T.eq(contains_call(c, "ddcutil", { "--bus", "7", "--skip-ddc-checks", "--noverify", "setvcp", "10", "45" }), true)
    T.neq(c.run("tam-brightness-display-ddc", { "DP-2", "100%" }, { TEST_DDC_STATUS = "1" }).code, 0)
    T.eq(exists(c.root .. "/runtime/tam-brightness-display-ddc/DP-2.bus"), false)
  end)
end)

S.test("backlight selector excludes touchbar and prefers gmux", function()
  with_ctx(function(c)
    mkdirp(c.backlight .. "/appletb_backlight"); mkdirp(c.backlight .. "/gmux_backlight")
    T.eq(c.run("tam-hw-display", {}).stdout, "gmux_backlight\n")
  end)
end)

S.test("keyboard zero range and write failure", function()
  with_ctx(function(c)
    for _, env in ipairs({ { TEST_MAX = "0" }, { TEST_BRIGHTNESS_STATUS = "1" } }) do
      T.neq(c.run("tam-brightness-keyboard", { "--no-osd", "up" }, env).code, 0)
    end
    T.neq(c.run("tam-brightness-keyboard", { "off" }, { TEST_BRIGHTNESS_STATUS = "1" }).code, 0)
    T.eq(c.run("tam-brightness-keyboard", { "--no-osd", "cycle" }).code, 0)
    T.eq(c.calls("qs"), {})
  end)
end)

S.test("suspend uses shared marker and explicit override", function()
  with_ctx(function(c)
    T.eq(c.run("tam-toggle-idle", { "stay-awake" }).code, 0)
    T.eq(c.run("tam-suspend-unless-stay-awake", {}).code, 0)
    T.eq(c.calls("systemctl"), {})
    T.eq(c.run("tam-toggle-idle", { "allow-idle" }).code, 0)
    c.env.PATH = c.bin .. ":" .. c.prefix .. "/bin"
    P.run({ "rm", "-f", c.bin .. "/tam-system-sleep-lock" })
    write(c.bin .. "/tam-system-sleep-lock", "#!/bin/sh\nexit 1\n")
    P.run({ "chmod", "755", c.bin .. "/tam-system-sleep-lock" })
    T.neq(c.run("tam-suspend-unless-stay-awake", {}).code, 0)
    T.eq(c.calls("systemctl"), {})
    write(c.bin .. "/tam-system-sleep-lock", "#!/bin/sh\nexit 0\n")
    T.eq(c.run("tam-suspend-unless-stay-awake", {}).code, 0)
    local syscalls = c.calls("systemctl")
    T.eq(syscalls[#syscalls].args, { "--check-inhibitors=yes", "suspend-then-hibernate" })
    T.eq(c.run("tam-suspend-unless-stay-awake", {}, { TEST_CAN_HIBERNATE = 's "na"' }).code, 0)
    syscalls = c.calls("systemctl")
    T.eq(syscalls[#syscalls].args, { "--check-inhibitors=yes", "suspend" })
    local explicit = c.root .. "/explicit"; write(explicit, "")
    local before = #c.calls("systemctl")
    c.run("tam-suspend-unless-stay-awake", {}, { TAMLINUX_STAY_AWAKE_FILE = explicit })
    T.eq(#c.calls("systemctl"), before)
  end)
end)

S.test("invalid stay awake override matches shell fallback", function()
  with_ctx(function(c)
    c.run("tam-toggle-idle", { "stay-awake" }, { TAMLINUX_STAY_AWAKE_FILE = "relative" })
    c.run("tam-suspend-unless-stay-awake", {}, { TAMLINUX_STAY_AWAKE_FILE = "relative" })
    T.eq(c.calls("systemctl"), {})
    T.eq(exists(c.root .. "/state/tamlinux/stay-awake"), true)
    T.eq(exists(c.home .. "/relative"), false)
  end)
end)

S.test("lock calls compositor and propagates failure", function()
  with_ctx(function(c)
    T.eq(c.run("tam-system-lock", {}).code, 0)
    local calls = c.calls("tam-pane")
    T.eq(calls[#calls].args, { "msg", "lock" })
    T.neq(c.run("tam-system-lock", {}, { TEST_LOCK_STATUS = "1" }).code, 0)
    T.eq(c.calls("setsid"), {})
  end)
end)

S.test("sleep lock deadline failure", function()
  with_ctx(function(c)
    local r = c.run("tam-system-sleep-lock", { "100" })
    T.neq(r.code, 0); T.contains(r.stderr, "did not secure")
    T.eq(c.calls("systemctl"), {})
  end)
end)

S.test("sleep lock running process is only recorded observation", function()
  with_ctx(function(c)
    local r = c.run("tam-system-sleep-lock", { "2000" }, { TEST_LOCKED = "1" })
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls("setsid"), {}); T.eq(c.calls("systemctl"), {})
  end)
end)

S.test("monitor internal disable requires external and dispatches", function()
  with_ctx(function(c)
    T.eq(c.run("tam-monitor-internal", { "off" }).code, 0)
    T.eq(contains_call(c, "tam-pane", { "msg", "dispatch", "monitor", "disable", "eDP-1" }), true)
    local only = H.json.encode({ MONITORS[1] })
    T.neq(c.run("tam-monitor-internal", { "off" }, { TEST_MONITORS = only }).code, 0)
  end)
end)

S.test("unsafe monitor and flag names rejected", function()
  with_ctx(function(c)
    T.neq(c.run("tam-toggle", { "../escape" }).code, 0)
    T.eq(exists(c.root .. "/state/tamlinux/escape"), false)
  end)
end)

S.test("wake reconciles clamshell after dpms without sleep", function()
  with_ctx(function(c)
    local r = c.run("tam-system-wake", {})
    T.eq(r.code, 0, r.stderr)
    T.neq(c.calls("brightnessctl"), {}); T.eq(c.calls("systemctl"), {})
  end)
end)

S.test("invalid apple brightness stops before native authorization", function()
  with_ctx(function(c)
    local r = c.run("tam-brightness-display-apple", { "$(unsafe)" })
    T.eq(r.code, 2)
    local body = read(H.command_dir("tam-brightness-display-apple") .. "/tam-brightness-display-apple")
    T.eq(body:find("sudo ", 1, true) ~= nil, false)
    T.contains(body, '"$pkexec_helper" /usr/lib/tamlinux/asdcontrol')
    T.contains(body, "/tam-pkexec")
  end)
end)

S.test("clamshell disables internal when closed with external then reopens", function()
  with_ctx(function(c)
    local lid = c.root .. "/lid/LID0/state"; mkdirp(lid:match("^(.*)/[^/]+$")); write(lid, "state: closed")
    local drm = c.root .. "/drm/card0-DP-2/status"; mkdirp(drm:match("^(.*)/[^/]+$")); write(drm, "connected")
    local r = c.run("tam-monitor-clamshell", {})
    T.eq(r.code, 0, r.stderr)
    T.eq(contains_call(c, "tam-pane", { "msg", "dispatch", "monitor", "disable", "eDP-1" }), true)
    write(lid, "state: open")
    T.eq(c.run("tam-monitor-clamshell", {}).code, 0)
    local calls = c.calls("tam-pane")
    T.eq(calls[#calls].args, { "msg", "dispatch", "monitor", "enable", "eDP-1" })
  end)
end)

S.test("clamshell keeps internal enabled without external monitor", function()
  with_ctx(function(c)
    local lid = c.root .. "/lid/LID0/state"; mkdirp(lid:match("^(.*)/[^/]+$")); write(lid, "state: closed")
    local only = H.json.encode({ MONITORS[1] })
    local r = c.run("tam-monitor-clamshell", {}, { TEST_MONITORS = only })
    T.eq(r.code, 0, r.stderr)
    local calls = c.calls("tam-pane")
    T.eq(calls[#calls].args, { "msg", "dispatch", "monitor", "enable", "eDP-1" })
  end)
end)

S.test("apple denial and failed retry in disposable instrumented body", function()
  with_ctx(function(c)
    local original = read(H.command_dir("tam-brightness-display-apple") .. "/tam-brightness-display-apple")
    local device = c.root .. "/hiddev0"; write(device, "")
    local function prepl(s, from, to)
      local out, pos = {}, 1
      while true do
        local a, b = s:find(from, pos, true)
        if not a then out[#out + 1] = s:sub(pos); break end
        out[#out + 1] = s:sub(pos, a - 1); out[#out + 1] = to; pos = b + 1
      end
      return table.concat(out)
    end
    local body = original
    body = prepl(body, "/usr/lib/tamlinux/asdcontrol", c.bin .. "/asdcontrol")
    body = prepl(body, "/usr/bin/pkexec", c.bin .. "/pkexec")
    body = prepl(body, "/dev/usb/hiddev* /dev/hiddev*", device)
    body = prepl(body, "/dev/hiddev*", c.root .. "/hiddev*")
    body = prepl(body, "/dev/usb/hiddev*", c.root .. "/hiddev*")
    body = prepl(body, "-c $cached", "-f $cached")
    body = prepl(body, "-c $device", "-f $device")
    body = prepl(body, "awk -F: '/^\\/dev\\/(usb\\/)?hiddev/{ print $1; exit }'", "awk -F: '{ print $1; exit }'")
    -- The command runs the tam-pkexec beside it; stand in one that keeps
    -- pkexec as its child and passes the arguments through.
    write(c.root .. "/tam-pkexec", "#!/bin/sh\n" .. c.bin .. "/pkexec \"$@\"\n")
    P.run({ "chmod", "755", c.root .. "/tam-pkexec" })
    local script = c.root .. "/apple"
    write(script, body); P.run({ "chmod", "755", script })
    P.run({ "rm", "-f", c.bin .. "/asdcontrol" })
    write(c.bin .. "/asdcontrol", "#!/bin/bash\nexit 1\n"); P.run({ "chmod", "755", c.bin .. "/asdcontrol" })
    P.run({ "rm", "-f", c.bin .. "/pkexec" })
    write(c.bin .. "/pkexec", "#!/usr/bin/lua5.5\n"
      .. "if os.getenv('TEST_DENIED') then os.exit(126) end\n"
      .. "for _, a in ipairs(arg) do if a == '--detect' then print("
      .. string.format("%q", device) .. " .. ': Apple'); os.exit(0) end end\n"
      .. "for _, a in ipairs(arg) do if a == '--' then os.exit(1) end end\n"
      .. "print('BRIGHTNESS=30000')\n")
    P.run({ "chmod", "755", c.bin .. "/pkexec" })
    local function run_script(args, extra)
      local env = {}
      for k, v in pairs(c.env) do env[k] = v end
      for k, v in pairs(extra or {}) do env[k] = v end
      local argv = { script }
      for _, a in ipairs(args or {}) do argv[#argv + 1] = a end
      return P.run(argv, { env = env, clear_env = true, cwd = c.home, timeout = 5 })
    end
    T.neq(run_script({}, { TEST_DENIED = "1" }).code, 0)
    T.neq(run_script({ "--no-osd", "50%" }).code, 0)
    local r = run_script({})
    T.eq(r.code, 0, r.stderr); T.eq(r.stdout, "50\n")
  end)
end)

return S
