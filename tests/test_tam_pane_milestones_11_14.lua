--- Behavioral tests for Tamlinux Milestones 11-14 wired to tam-pane 0.2.17.
local H = require("harness")

local ROOT = H.ROOT
local COMMANDS = ROOT .. "/src/commands"
local C = require("commands")

local T = H.suite("test_tam_pane_milestones_11_14")

local S
local function setup()
  local tmp = H.tmpdir("tam-pane-m11-14")
  S = { tmp = tmp, bin = tmp .. "/bin", log = tmp .. "/calls.log",
    state = tmp .. "/state.json" }
  H.mkdirp(S.bin)
  for _, command in ipairs(C.each()) do
    local target = S.bin .. "/" .. command.name
    if not H.exists(target) then H.symlink(command.exe, target) end
  end
  for _, name in ipairs({ "tam-notification-send", "tam-shell" }) do
    local stub = S.bin .. "/" .. name
    if H.exists(stub) then os.remove(stub) end
    H.write(stub, "#!/bin/bash\nprintf '%s %s\\n' '" .. name .. "' \"$*\" >> "
      .. H.q(S.log) .. "\n")
    H.chmod("755", stub)
  end
end

local function write_executable(path, content)
  H.write(path, content)
  H.chmod("755", path)
end

local function make_env(extra)
  local env = H.full_env()
  env.HYPRLAND_INSTANCE_SIGNATURE = nil
  env.TAMLINUX_BIN = nil
  env.TAM_PANE_SOCKET = S.tmp .. "/fake.sock"
  env.TAM_BALM_SOCKET = nil
  env.PATH = S.bin .. ":" .. (env.PATH or "")
  env.XDG_RUNTIME_DIR = S.tmp
  env.XDG_STATE_HOME = S.tmp .. "/state"
  env.XDG_CONFIG_HOME = S.tmp .. "/config"
  if extra then for k, v in pairs(extra) do env[k] = v end end
  return env
end

local function install_mock_tam_pane(script_body)
  local stub = S.bin .. "/tam-pane"
  if H.exists(stub) then os.remove(stub) end
  write_executable(stub, "#!/bin/bash\n" .. script_body)
end

T("milestone 11 sleep lock queries lock state", function()
  setup()
  install_mock_tam_pane(([==[
printf 'tam-pane %s\n' "$*" >> "LOGPATH"
case "$*" in
  "msg lock")
    printf 'locked\n' > "STATEPATH"
    exit 0
    ;;
  "msg lock_state")
    if [[ -f "STATEPATH" ]]; then
      printf 'lock\tlocked=1\tactive=1\tlocker_running=1\tsurfaces=1\toutputs=1\n'
    else
      printf 'lock\tlocked=0\tactive=0\tlocker_running=0\tsurfaces=0\toutputs=1\n'
    fi
    exit 0
    ;;
  *) exit 0 ;;
esac
]==]):gsub("LOGPATH", S.log):gsub("STATEPATH", S.state))
  -- Stub tam-monitor-clamshell so sleep-lock stays focused on lock_state.
  local clamshell = S.bin .. "/tam-monitor-clamshell"
  os.remove(clamshell)
  write_executable(clamshell, "#!/bin/bash\nexit 0\n")
  local r = H.run({ COMMANDS .. "/tam-system-sleep-lock/tam-system-sleep-lock", "2000" },
    { env = make_env(), timeout = 30 })
  H.eq(r.code, 0, r.err)
  local log = H.read(S.log)
  H.contains(log, "tam-pane msg lock\n")
  H.contains(log, "tam-pane msg lock_state\n")
end)

T("in tam-balm, tam-balm covers its own displays", function()
  setup()
  install_mock_tam_pane('printf "tam-pane %s\\n" "$*" >> "' .. S.log .. '"\n')
  local env = make_env({ TAM_BALM_SOCKET = S.tmp .. "/balm.sock" })
  for _, name in ipairs({ "tam-system-sleep-lock", "tam-system-lock" }) do
    for _, status in ipairs({ 0, 1 }) do
      write_executable(S.bin .. "/tam-balm", "#!/bin/bash\n" ..
        'printf "tam-balm %s\\n" "$*" >> "' .. S.log .. '"\nexit ' .. status .. "\n")
      H.write(S.log, "")
      local r = H.run({ COMMANDS .. "/" .. name .. "/" .. name }, { env = env, timeout = 30 })
      H.eq(r.code, status, name .. ": " .. r.err)
      H.eq(H.read(S.log), "tam-balm --lock\n")
      os.remove(S.bin .. "/tam-balm")
    end
  end
end)

T("milestone 12 nightlight uses native gamma", function()
  setup()
  install_mock_tam_pane(([==[
printf 'tam-pane %s\n' "$*" >> "LOGPATH"
case "$*" in
  "msg gamma")
    if [[ -f "STATEPATH" ]]; then
      cat "STATEPATH"
    else
      printf 'gamma\ttemperature=6500\tenabled=0\n'
    fi
    ;;
  "msg dispatch gamma 4000")
    printf 'gamma\ttemperature=4000\tenabled=1\n' > "STATEPATH"
    ;;
  "msg dispatch gamma reset")
    printf 'gamma\ttemperature=6500\tenabled=0\n' > "STATEPATH"
    ;;
esac
]==]):gsub("LOGPATH", S.log):gsub("STATEPATH", S.state))
  local cmd = COMMANDS .. "/tam-toggle-nightlight/tam-toggle-nightlight"
  local env = make_env()
  local r0 = H.run({ cmd, "--status" }, { env = env, timeout = 10 })
  H.eq(r0.code, 0, r0.err)
  H.eq(H.json_decode(r0.out), { enabled = false, temperature = 6500 })
  H.eq(H.run({ cmd }, { env = env, timeout = 10 }).code, 0)
  local r1 = H.run({ cmd, "--status" }, { env = env, timeout = 10 })
  H.eq(r1.code, 0, r1.err)
  H.eq(H.json_decode(r1.out), { enabled = true, temperature = 4000 })
  H.eq(H.run({ cmd }, { env = env, timeout = 10 }).code, 0)
  local r2 = H.run({ cmd, "--status" }, { env = env, timeout = 10 })
  H.eq(r2.code, 0, r2.err)
  H.eq(H.json_decode(r2.out), { enabled = false, temperature = 6500 })
end)

T("color capture samples the selected pixel and releases the freeze", function()
  setup()
  install_mock_tam_pane(([==[
printf 'tam-pane %s\n' "$*" >> "LOGPATH"
if [[ "$*" == "msg pixel 12 34" ]]; then
  printf 'OK\npixel\tx=12\ty=34\thex=#ab12cd\nEND\n'
fi
]==]):gsub("LOGPATH", S.log))
  write_executable(S.bin .. "/tam-pick", "#!/bin/bash\nprintf '12,34 1x1\\n'\n")
  local copy = S.bin .. "/tam-copy"
  if H.exists(copy) then os.remove(copy) end
  write_executable(copy, "#!/bin/bash\ncat > " .. H.q(S.state) .. "\n")
  local command = COMMANDS .. "/tam-capture-color/tam-capture-color"
  local run = H.run({ command }, { env = make_env(), timeout = 10 })
  H.eq(run.code, 0, run.err)
  H.eq(H.read(S.state), "#ab12cd")
  local log = H.read(S.log)
  H.contains(log, "tam-pane msg dispatch freeze on\ntam-pane msg pixel 12 34\n")
  H.contains(log, "tam-pane msg dispatch freeze off\n")
  os.remove(S.log)
  write_executable(S.bin .. "/tam-pick", "#!/bin/bash\nexit 1\n")
  H.eq(H.run({ command }, { env = make_env(), timeout = 10 }).code, 0)
  H.eq(H.read(S.log), "tam-pane msg dispatch freeze on\ntam-pane msg dispatch freeze off\n")
end)

T("webcam resize uses logical monitor geometry and the matched window ID", function()
  setup()
  install_mock_tam_pane(([==[
printf 'tam-pane %s\n' "$*" >> "LOGPATH"
case "$*" in
  "msg windows")
    printf 'window\tmonitor=DP-1\tid=0x12\tw=320\th=360\tapp_id=WebcamOverlay-medium\ttitle=WebcamOverlay\n'
    ;;
  "msg monitors")
    printf 'monitor\tname=DP-1\tx=-1920\ty=0\tw=1920\th=1080\tphys_w=3840\tphys_h=2160\n'
    ;;
esac
]==]):gsub("LOGPATH", S.log))
  local command = COMMANDS .. "/tam-capture-webcam-resize/tam-capture-webcam-resize"
  local run = H.run({ command, "medium" }, { env = make_env(), timeout = 10 })
  H.eq(run.code, 0, run.err)
  local log = H.read(S.log)
  H.contains(log, "tam-pane msg dispatch resize_exact 240 270 0x12\n")
  H.contains(log, "tam-pane msg dispatch move_exact -280 770 0x12\n")
end)

T("milestone 12 capture region uses native freeze", function()
  setup()
  install_mock_tam_pane(([==[
printf 'tam-pane %s\n' "$*" >> "LOGPATH"
case "$*" in
  "msg monitors")
    printf 'monitor\tname=DP-1\tx=0\ty=0\tw=1920\th=1080\tfocused=1\tenabled=1\n'
    ;;
  "msg windows")
    exit 0
    ;;
esac
]==]):gsub("LOGPATH", S.log))
  write_executable(S.bin .. "/tam-pick", "#!/bin/bash\necho '10,20 300x200'\n")
  local cmd = COMMANDS .. "/tam-capture-region/tam-capture-region"
  local r = H.run({ cmd, "region", "--keep-freeze" },
    { env = make_env(), timeout = 10 })
  H.eq(r.code, 0, r.err)
  H.eq(H.splitlines(r.out), { "tam-pane-freeze", "10,20 300x200" })
  local log = H.read(S.log)
  H.contains(log, "tam-pane msg dispatch freeze on\n")
  H.not_contains(log, "freeze off")
  -- Without --keep-freeze, freeze off runs on exit.
  os.remove(S.log)
  local r2 = H.run({ cmd, "region" }, { env = make_env(), timeout = 10 })
  H.eq(r2.code, 0, r2.err)
  H.eq(r2.out:gsub("%s+$", ""), "10,20 300x200")
  local log2 = H.read(S.log)
  H.contains(log2, "tam-pane msg dispatch freeze on\n")
  H.contains(log2, "tam-pane msg dispatch freeze off\n")
end)

T("milestone 13 devices laptop clamshell and windows", function()
  setup()
  install_mock_tam_pane(([==[
printf 'tam-pane %s\n' "$*" >> "LOGPATH"
case "$*" in
  "msg devices")
    printf 'device\ttype=keyboard\tname=AT Translated Set 2 keyboard\n'
    printf 'device\ttype=pointer\tname=SynPS/2 Synaptics TouchPad\n'
    printf 'device\ttype=touch\tname=ELAN Touchscreen\n'
    ;;
  "msg monitors")
    printf 'monitor\tname=eDP-1\tx=0\ty=0\tw=1920\th=1080\tfocused=1\tlayout=dwindle\tdpms=1\tdescription=Panel\tenabled=1\n'
    printf 'monitor\tname=DP-2\tx=1920\ty=0\tw=1920\th=1080\tfocused=0\tlayout=dwindle\tdpms=1\tdescription=Ext\tenabled=1\n'
    ;;
  "msg windows")
    printf 'window\tmonitor=eDP-1\tid=0x11\tpid=100\ttags=1\tfocused=1\tfloating=0\tfullscreen=0\tpinned=0\n'
    printf 'window\tmonitor=DP-2\tid=0x22\tpid=101\ttags=1\tfocused=0\tfloating=0\tfullscreen=0\tpinned=0\n'
    ;;
  "msg focused")
    printf 'window\tmonitor=eDP-1\tid=0x11\tpid=100\ttags=1\tfocused=1\tfloating=0\tfullscreen=0\tpinned=0\n'
    ;;
esac
]==]):gsub("LOGPATH", S.log))
  -- Stub tam-hw-clamshell to report lid closed (exit 0).
  local clamshell_hw = S.bin .. "/tam-hw-clamshell"
  if H.exists(clamshell_hw) then os.remove(clamshell_hw) end
  write_executable(clamshell_hw, "#!/bin/bash\nexit 0\n")
  local env = make_env()
  local function run_cmd(name, args)
    local argv = { COMMANDS .. "/" .. name .. "/" .. name }
    for _, a in ipairs(args or {}) do argv[#argv + 1] = a end
    local r = H.run(argv, { env = env, timeout = 10 })
    H.eq(r.code, 0, r.err .. " " .. name)
    return (r.out:gsub("%s+$", ""))
  end
  H.eq(run_cmd("tam-monitor-laptop"), "eDP-1")
  run_cmd("tam-monitor-external-active")
  H.eq(H.run({ COMMANDS .. "/tam-monitor-clamshell/tam-monitor-clamshell" },
    { env = env, timeout = 10 }).code, 0)
  run_cmd("tam-pane-focus-app", { "foot" })
  run_cmd("tam-window-pop", { "900", "600" })
  run_cmd("tam-window-close-all")
  run_cmd("tam-workspace-layout-toggle")
  local log = H.read(S.log)
  for _, want in ipairs({
    "tam-pane msg dispatch monitor disable eDP-1\n",
    "tam-pane msg dispatch focus_app foot\n",
    "tam-pane msg dispatch float on 0x11\n",
    "tam-pane msg dispatch resize_exact 900 600 0x11\n",
    "tam-pane msg dispatch center 0x11\n",
    "tam-pane msg dispatch pin on 0x11\n",
    "tam-pane msg dispatch raise 0x11\n",
    "tam-pane msg dispatch close 0x11\n",
    "tam-pane msg dispatch close 0x22\n",
    "tam-pane msg dispatch tag view 1\n",
    "tam-pane msg dispatch layout set scroller\n",
  }) do
    H.contains(log, want)
  end
end)

T("milestone 14 theme template and reload", function()
  setup()
  install_mock_tam_pane("printf 'tam-pane %s\\n' \"$*\" >> " .. H.q(S.log) .. "\n")
  local env = make_env()
  -- tam-restart-compositor reloads tam-pane under tam-pane
  H.eq(H.run({ COMMANDS .. "/tam-restart-compositor/tam-restart-compositor" },
    { env = env, timeout = 10 }).code, 0)
  H.contains(H.read(S.log), "tam-pane msg reload\n")
  -- tam-pane.lua.tpl renders valid Lua with hex border colors
  local stage = S.tmp .. "/theme-stage"
  H.mkdirp(stage)
  H.write(stage .. "/colors.toml",
    'accent = "#7aa2f7"\nbackground = "#1a1b26"\nforeground = "#c0caf5"\n')
  local tpl_env = make_env({
    TAMLINUX_THEME_STAGE = stage,
    TAMLINUX_ASSETS_DIR = C.stem() .. "/src/desktop/assets",
  })
  H.eq(H.run({ C.path("tam-theme-set-templates") },
    { env = tpl_env, timeout = 30 }).code, 0)
  local rendered = H.read(stage .. "/tam-pane.lua")
  H.contains(rendered, 'border_color_focused = "#7aa2f7"')
  H.contains(rendered, 'border_color_unfocused = "#595959"')
end)
