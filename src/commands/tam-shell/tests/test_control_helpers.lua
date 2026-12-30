-- Lua port of test_control_helpers.py.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. here .. "/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local H = require("helpers")
local S = T.suite("tam-control-helpers")

local NAMES = { "tam-settings-preserve", "tam-network-status", "tam-network-band",
  "tam-network-password", "tam-network-qr", "tam-network-speedtest", "tam-dns", "tam-restart-wifi",
  "tam-bluetooth-power", "tam-bluetooth-device", "tam-restart-bluetooth", "tam-powerprofiles-list",
  "tam-powerprofiles-set", "tam-battery-status", "tam-system-stats", "tam-toggle-idle",
  "tam-toggle-nightlight", "tam-display-text-size", "tam-weather-location" }
local UUID = "11111111-2222-3333-4444-555555555555"
local STUB_NAMES = { "qs", "tam-dock", "tam-timezone", "busctl", "setsid", "tam-app",
  "tam-launch-terminal", "xdg-terminal-exec", "codex", "mise", "wpctl", "pactl", "pgrep",
  "match-machine", "systemctl", "nmcli", "iw", "ip", "qrencode", "powerprofilesctl", "gsettings",
  "dconf", "pkill", "rfkill", "bluetoothctl", "hyprctl", "tam-pane", "upower", "curl", "cp" }

local function exists(p) return P.run({ "test", "-e", p }).code == 0 end
local function read(p) return P.read(p) end
local function write(p, s) P.write(p, s) end
local function mkdirp(p) P.run({ "mkdir", "-p", p }) end
local function contains(s, sub) return s:find(sub, 1, true) ~= nil end
local function prepl(s, from, to)
  local out, pos = {}, 1
  while true do
    local a, b = s:find(from, pos, true)
    if not a then out[#out + 1] = s:sub(pos); break end
    out[#out + 1] = s:sub(pos, a - 1); out[#out + 1] = to; pos = b + 1
  end
  assert(#out > 1, "fixture text not found: " .. from)
  return table.concat(out)
end
local function which(name)
  return (P.run({ "sh", "-c", "command -v " .. name }).stdout:match("^([^\n]+)"))
end

local function with_ctx(fn)
  T.with_tempdir(function(dir)
    local install_names = {}
    for _, n in ipairs(H.DESKTOP_NAMES) do install_names[#install_names + 1] = n end
    for _, n in ipairs(NAMES) do install_names[#install_names + 1] = n end
    local c = H.make_ctx(dir, { stub = H.CONTROL_STUB, stub_names = STUB_NAMES,
      install_names = install_names,
      extra_coreutils = { "lua5.5", "sort", "tr", "tac", "stat", "xargs", "tee", "flock" } })
    c.env.XDG_STATE_HOME = dir .. "/state"
    c.env.TEST_REAL_CP = which("cp")
    c.env.TEST_QR_PAYLOAD = dir .. "/qr-payload"
    c.env.TEST_GTK_STATE = dir .. "/gtk-factor"
    fn(c)
  end)
end

local function snapshots(c, kind)
  local dir = c.root .. "/state/tamlinux/settings-recovery"
  local out = {}
  local p = io.popen("ls " .. dir .. " 2>/dev/null")
  if p then
    for line in p:lines() do
      if line:sub(1, #kind + 1) == kind .. "." and exists(dir .. "/" .. line .. "/manifest.json") then
        out[#out + 1] = dir .. "/" .. line .. "/manifest.json"
      end
    end
    p:close()
  end
  table.sort(out)
  return out
end

local function block_recovery(c)
  local path = c.root .. "/state/tamlinux/settings-recovery"
  mkdirp(path:match("^(.*)/[^/]+$"))
  write(path, "blocked")
end

S.test("preserve records absence symlink bytes and private permissions", function()
  with_ctx(function(c)
    local target = c.root .. "/target"; write(target, "original")
    local link = c.root .. "/link"; P.run({ "ln", "-s", target, link })
    local r = c.run("tam-settings-preserve", { "fixture", "--file", link,
      "--file", c.root .. "/absent", "--value", "setting", "a b" })
    T.eq(r.code, 0, r.stderr)
    local snapshot = H.trim(r.stdout)
    local manifest = H.json.decode(read(snapshot .. "/manifest.json"))
    T.eq(manifest.files[1].symlink, target)
    T.eq(read(snapshot .. "/0"), "original")
    T.eq(manifest.files[2].present, false)
    T.eq(manifest.observations.setting, "a b")
    local mode = P.run({ "stat", "-c", "%a", snapshot }).stdout:match("^%s*(%d+)")
    T.eq(mode, "700")
  end)
end)

S.test("preserve unreadable target fails without completed manifest", function()
  with_ctx(function(c)
    local link = c.root .. "/broken"; P.run({ "ln", "-s", c.root .. "/absent", link })
    local r = c.run("tam-settings-preserve", { "fixture", "--file", link })
    T.neq(r.code, 0)
    T.eq(H.trim(r.stdout), "")
    T.eq(snapshots(c, "fixture"), {})
  end)
end)

S.test("idle and weather writes preserve previous states", function()
  with_ctx(function(c)
    T.eq(c.run("tam-toggle-idle", { "stay-awake" }).code, 0)
    local path = c.root .. "/state/tamlinux/stay-awake"
    T.eq(exists(path), true)
    T.eq(H.json.decode(read(snapshots(c, "idle")[1])).files[1].present, false)
    T.eq(c.run("tam-toggle-idle", { "allow-idle" }).code, 0)
    T.eq(exists(path), false)
    local name = 'City; literal "name"'
    local r = c.run("tam-weather-location", { "--set", name, "34.1,-118.5" })
    T.eq(r.code, 0, r.stderr)
    local location = c.root .. "/state/tamlinux/settings/weather.json"
    T.eq(H.json.decode(read(location)).name, name)
    T.eq(c.run("tam-weather-location", {}).stdout, name .. "\n")
    T.eq(c.calls("curl"), {})
    T.eq(c.run("tam-weather-location", { "--clear" }).code, 0)
    T.eq(exists(location), false)
    T.eq(#snapshots(c, "weather"), 2)
  end)
end)

S.test("settings backup failure prevents idle and weather changes", function()
  with_ctx(function(c)
    block_recovery(c)
    T.neq(c.run("tam-toggle-idle", { "stay-awake" }).code, 0)
    T.neq(c.run("tam-weather-location", { "--set", "City" }).code, 0)
    T.eq(exists(c.root .. "/state/tamlinux/stay-awake"), false)
    T.eq(exists(c.root .. "/state/tamlinux/settings/weather.json"), false)
  end)
end)

S.test("weather rejects invalid coordinates before mutation", function()
  with_ctx(function(c)
    T.neq(c.run("tam-weather-location", { "--set", "City", "91,0" }).code, 0)
    T.eq(snapshots(c, "weather"), {})
  end)
end)

S.test("power profiles list state and restore saved source", function()
  with_ctx(function(c)
    local r = c.run("tam-powerprofiles-list", { "--active-state" })
    T.eq(r.code, 0, r.stderr)
    T.eq(r.stdout, "power-saver\t0\nbalanced\t1\nperformance\t0\n")
    r = c.run("tam-powerprofiles-set", { "battery", "power-saver" })
    T.eq(r.code, 0, r.stderr)
    T.eq(read(c.root .. "/state/tamlinux/powerprofiles/battery"), "power-saver\n")
    T.eq(c.run("tam-powerprofiles-set", { "battery" }).code, 0)
    local calls = c.calls("powerprofilesctl")
    T.eq(calls[#calls].args, { "set", "power-saver" })
    T.eq(#snapshots(c, "powerprofiles"), 1)
  end)
end)

S.test("power unavailable and backup failure do not set or save", function()
  with_ctx(function(c)
    local r = c.run("tam-powerprofiles-set", { "ac", "performance" }, { TEST_POWER_UNAVAILABLE = "1" })
    T.neq(r.code, 0); T.contains(r.stderr, "unavailable")
    block_recovery(c)
    r = c.run("tam-powerprofiles-set", { "ac", "performance" })
    T.neq(r.code, 0)
    for _, call in ipairs(c.calls("powerprofilesctl")) do
      T.neq(call.args[1], "set")
    end
    T.eq(exists(c.root .. "/state/tamlinux/powerprofiles/ac"), false)
  end)
end)

S.test("power failed set leaves previous preference", function()
  with_ctx(function(c)
    local path = c.root .. "/state/tamlinux/powerprofiles/ac"
    mkdirp(path:match("^(.*)/[^/]+$")); write(path, "balanced\n")
    T.neq(c.run("tam-powerprofiles-set", { "ac", "performance" }, { TEST_POWER_SET_STATUS = "1" }).code, 0)
    T.eq(read(path), "balanced\n")
    T.eq(#snapshots(c, "powerprofiles"), 1)
  end)
end)

local TERMINALS = {
  ["alacritty/alacritty.toml"] = "[font]\nsize = 9\n",
  ["kitty/kitty.conf"] = "font_family Fixture\nfont_size 9.0\n",
  ["ghostty/config"] = "font-family = Fixture\nfont-size = 9\n",
  ["foot/foot.ini"] = "[main]\nfont=Fixture:size=9\n",
}
local function terminals(c)
  for name, content in pairs(TERMINALS) do
    local path = c.config .. "/" .. name
    mkdirp(path:match("^(.*)/[^/]+$"))
    write(path, content)
  end
  return TERMINALS
end

S.test("text size paired xdg writes snapshot and reset", function()
  with_ctx(function(c)
    terminals(c)
    local state = c.root .. "/state/tamlinux/shell.toml"
    mkdirp(state:match("^(.*)/[^/]+$"))
    write(state, '[other]\nvalue = 1\n[font]\nfamily = "Fixture"\n')
    local r = c.run("tam-display-text-size", { "16" })
    T.eq(r.code, 0, r.stderr)
    T.contains(read(state), "base-size = 16")
    T.contains(read(state), "value = 1")
    T.contains(read(c.config .. "/kitty/kitty.conf"), "font_size 12.0")
    T.contains(read(c.config .. "/alacritty/alacritty.toml"), "size = 12")
    T.contains(read(c.config .. "/ghostty/config"), "font-size = 12")
    T.contains(read(c.config .. "/foot/foot.ini"), ":size=12")
    local manifest = H.json.decode(read(snapshots(c, "text-size")[1]))
    T.eq(#manifest.files, 5)
    T.eq(manifest.observations, { ["gtk-factor"] = "1.0", ["gtk-user-value"] = "" })
    local found = false
    for _, a in ipairs(c.calls_args("gsettings")) do
      if pcall(T.eq, a, { "set", "org.gnome.desktop.interface", "text-scaling-factor", "1.3636" }) then found = true end
    end
    T.eq(found, true)
    r = c.run("tam-display-text-size", { "reset" })
    T.eq(r.code, 0, r.stderr)
    T.eq(contains(read(state), "base-size"), false)
    T.contains(read(c.config .. "/kitty/kitty.conf"), "font_size 9.0")
    T.eq(#snapshots(c, "text-size"), 2)
  end)
end)

S.test("text backup failure leaves every file and gtk unmodified", function()
  with_ctx(function(c)
    local files = terminals(c)
    block_recovery(c)
    T.neq(c.run("tam-display-text-size", { "16" }).code, 0)
    for name, content in pairs(files) do T.eq(read(c.config .. "/" .. name), content) end
    for _, call in ipairs(c.calls("gsettings")) do T.eq(call.args[1], "get") end
    T.eq(c.calls("qs"), {})
  end)
end)

S.test("text gtk failed or lost commit preserves every file", function()
  with_ctx(function(c)
    local files = terminals(c)
    for _, env in ipairs({ { TEST_GTK_STATUS = "1" }, { TEST_GTK_LOST_WRITE = "1" } }) do
      T.neq(c.run("tam-display-text-size", { "16" }, env).code, 0)
      for name, content in pairs(files) do T.eq(read(c.config .. "/" .. name), content, name) end
    end
    T.eq(c.calls("qs"), {})
  end)
end)

S.test("text size late failure restores files links and gtk", function()
  with_ctx(function(c)
    local files = terminals(c)
    local state = c.root .. "/state/tamlinux/shell.toml"
    mkdirp(state:match("^(.*)/[^/]+$"))
    write(state, "[font]\nbase-size = 12\n[other]\nkeep = true\n")
    local original_state = read(state)
    local kitty = c.config .. "/kitty/kitty.conf"
    local target = c.root .. "/kitty-original.conf"
    P.run({ "mv", kitty, target }); P.run({ "ln", "-s", target, kitty })
    local real_sed = which("sed")
    P.run({ "rm", "-f", c.bin .. "/sed" })
    write(c.bin .. "/sed", "#!/bin/bash\nfor arg in \"$@\"; do [[ $arg == */foot/foot.ini ]] && exit 1; done\nexec " .. real_sed .. " \"$@\"\n")
    P.run({ "chmod", "755", c.bin .. "/sed" })
    local r = c.run("tam-display-text-size", { "16" })
    T.neq(r.code, 0, r.stderr)
    T.contains(r.stderr, "originals restored")
    T.eq(read(state), original_state)
    for name, content in pairs(files) do T.eq(read(c.config .. "/" .. name), content, name) end
    T.eq(P.run({ "test", "-L", kitty }).code, 0)
    T.eq(read(target), files["kitty/kitty.conf"])
    T.eq(read(c.root .. "/gtk-factor"), "1.0")
  end)
end)

local function band_env()
  return { TEST_NM_RESPONSES = H.json.encode({
    ["-e no -g DEVICE,TYPE,STATE device status"] = "wlan0:wifi:connected",
    ["-e no -g GENERAL.CONNECTION device show wlan0"] = "Fixture",
    ["-e no -g 802-11-wireless.band connection show Fixture"] = "",
    ["-e no -g FREQ,SSID dev wifi list ifname wlan0 --rescan no"] = "2412 MHz:Fixture\n5180 MHz:Fixture",
  }) }
end

S.test("band available pin and failed reassociation restores previous", function()
  with_ctx(function(c)
    local env = band_env()
    local r = c.run("tam-network-band", {}, env)
    T.eq(r.code, 0, r.stderr)
    T.contains(r.stdout, "available\t2.4 5")
    local env2 = band_env(); env2.TEST_REASSOC_FAIL = "1"
    T.neq(c.run("tam-network-band", { "2.4" }, env2).code, 0)
    local mutations = {}
    for _, call in ipairs(c.calls("nmcli")) do
      if call.args[1] == "connection" and call.args[2] == "modify" then mutations[#mutations + 1] = call.args end
    end
    T.eq(mutations, {
      { "connection", "modify", "Fixture", "802-11-wireless.band", "bg" },
      { "connection", "modify", "Fixture", "802-11-wireless.band", "" },
    })
    T.eq(#snapshots(c, "network-band"), 1)
  end)
end)

S.test("band absent target and preservation failure never modify", function()
  with_ctx(function(c)
    T.neq(c.run("tam-network-band", { "6" }, band_env()).code, 0)
    block_recovery(c)
    T.neq(c.run("tam-network-band", { "5" }, band_env()).code, 0)
    for _, call in ipairs(c.calls("nmcli")) do
      T.neq(call.args[1] == "connection" and call.args[2] == "modify", true)
    end
  end)
end)

S.test("wifi qr escapes secrets and rejects enterprise", function()
  with_ctx(function(c)
    local secret_key = "--show-secrets --escape no --get-values "
      .. "802-11-wireless.ssid,802-11-wireless-security.key-mgmt,802-11-wireless-security.psk,"
      .. "802-11-wireless.hidden,802-11-wireless-security.wep-key0 connection show uuid " .. UUID
    local responses = {
      ["--get-values GENERAL.CON-UUID device show wlan0"] = UUID,
      [secret_key] = "Fixture:City\nwpa-psk\np;ass\\word\nyes\n",
    }
    local r = c.run("tam-network-qr", { "--meta", "wlan0" }, { TEST_NM_RESPONSES = H.json.encode(responses) })
    T.eq(r.code, 0, r.stderr)
    T.eq(r.stdout, "meta\twlan0\tWPA\tFixture:City\n010\n101\n")
    T.eq(read(c.root .. "/qr-payload"), "WIFI:T:WPA;S:Fixture\\:City;P:p\\;ass\\\\word;H:true;;")
    responses[secret_key] = "Fixture\nwpa-eap\n\nno\n"
    T.neq(c.run("tam-network-qr", { "wlan0" }, { TEST_NM_RESPONSES = H.json.encode(responses) }).code, 0)
    T.eq(#c.calls("qrencode"), 1)
  end)
end)

S.test("wifi password uses uuid literal interface", function()
  with_ctx(function(c)
    local responses = {
      ["--get-values GENERAL.CON-UUID device show wlan0"] = UUID,
      ["--show-secrets --escape no --get-values 802-11-wireless-security.key-mgmt,"
        .. "802-11-wireless-security.psk,802-11-wireless-security.wep-key0 connection show uuid " .. UUID]
        = "wpa-psk\nsecret\n",
    }
    local r = c.run("tam-network-password", { "wlan0" }, { TEST_NM_RESPONSES = H.json.encode(responses) })
    T.eq(r.code, 0, r.stderr)
    T.eq(r.stdout, "secret\n")
  end)
end)

S.test("bluetooth validation power and failed unblock", function()
  with_ctx(function(c)
    T.neq(c.run("tam-bluetooth-device", { "pair", "literal; bad" }).code, 0)
    T.eq(c.calls("bluetoothctl"), {})
    T.eq(c.run("tam-bluetooth-power", { "off" }).code, 0)
    local calls = c.calls("rfkill")
    T.eq(calls[1].args, { "block", "bluetooth" })
    T.neq(c.run("tam-bluetooth-power", { "on" }, { TEST_RFKILL_STATUS = "1" }).code, 0)
    T.eq(c.calls("bluetoothctl"), {})
  end)
end)

S.test("battery holding uses xdg independent kernel fixture", function()
  with_ctx(function(c)
    local supplies = c.root .. "/supplies"
    local function put(folder, files)
      for name, content in pairs(files) do
        local path = supplies .. "/" .. folder .. "/" .. name
        mkdirp(path:match("^(.*)/[^/]+$")); write(path, content)
      end
    end
    put("BAT0", { charge_control_end_threshold = "80", power_now = "100000" })
    put("AC", { type = "Mains", online = "1" })
    local r = c.run("tam-battery-status", { "--shell" }, { TAMLINUX_POWER_SUPPLY_PATH = supplies })
    T.eq(r.code, 0, r.stderr)
    T.contains(r.stdout, "state\tholding")
    T.contains(r.stdout, "threshold\t80%")
  end)
end)

S.test("nightlight status and invalid speedtest do not network", function()
  with_ctx(function(c)
    local r = c.run("tam-toggle-nightlight", { "--status" })
    T.eq(r.code, 0, r.stderr)
    T.eq(H.json.decode(r.stdout), { enabled = true, temperature = 4000 })
    T.eq(c.run("tam-network-speedtest", { "invalid" }).code, 2)
    T.eq(c.calls("curl"), {})
  end)
end)

local function dns_fixture(c)
  local source = read(c.prefix .. "/bin/tam-dns")
  local dns_dir = c.root .. "/dns"; mkdirp(dns_dir)
  local dns_nm = dns_dir .. "/nm.conf"
  local dns_resolved = dns_dir .. "/resolved.conf"
  write(dns_resolved, "[Resolve]\nDNS=192.0.2.1\n# original\n")
  source = prepl(source, "RECOVERY_DIR=/var/lib/tamlinux/network-recovery", "RECOVERY_DIR=" .. dns_dir .. "/recovery")
  source = prepl(source, "NM_DNS_CONF=/etc/NetworkManager/conf.d/20-tamlinux-dns.conf", "NM_DNS_CONF=" .. dns_nm)
  source = prepl(source, "RESOLVED_CONF=/etc/systemd/resolved.conf", "RESOLVED_CONF=" .. dns_resolved)
  source = prepl(source, "export PATH=/usr/bin:/bin", "export PATH=" .. c.env.PATH)
  source = prepl(source, 'require_root "$provider"', ": # recorded root authorization boundary")
  local helper = read(c.prefix .. "/share/tamlinux/dns/dns_recovery.lua")
  helper = prepl(helper, 'dir .. "/../lua/?.lua;', string.format("%q", c.prefix .. "/share/tamlinux/lua/?.lua;") .. ' .. "')
  helper = prepl(helper, 'package.cpath = "/usr/lib/lua/5.5/?.so"', 'package.cpath = ' .. string.format("%q", (os.getenv("HOME") or "") .. "/.local/lib/lua/5.5/?.so;/usr/lib/lua/5.5/?.so"))
  helper = prepl(helper, 'M.BASE = "/var/lib/tamlinux/network-recovery"', "M.BASE = " .. string.format("%q", dns_dir .. "/recovery"))
  helper = prepl(helper, 'M.FILES = { "/etc/NetworkManager/conf.d/20-tamlinux-dns.conf", "/etc/systemd/resolved.conf" }',
    "M.FILES = { " .. string.format("%q", dns_nm) .. ", " .. string.format("%q", dns_resolved) .. " }")
  helper = prepl(helper, "uid = uid or 0", "uid = uid or posix.getuid()")
  helper = prepl(helper, "if posix.getuid() ~= 0 then", "if false then")
  helper = prepl(helper, 'local argv = { "/usr/bin/" .. tool }', 'local argv = { os.getenv("TEST_BIN") .. "/" .. tool }')
  helper = prepl(helper, '{ env = { PATH = "/usr/bin:/bin", LC_ALL = "C" }, clear_env = true, timeout = 30 }', "{ timeout = 30 }")
  local native_fixture = c.root .. "/dns-native-fixture.lua"
  write(native_fixture, helper)
  source = prepl(source, '/usr/bin/lua5.5 -E "$prefix/share/tamlinux/dns/dns_recovery.lua"', '/usr/bin/lua5.5 -E "' .. native_fixture .. '"')
  source = prepl(source, '/usr/bin/lua -E "$prefix/share/tamlinux/dns/dns_recovery.lua"', '/usr/bin/lua5.5 -E "' .. native_fixture .. '"')
  c.env.TEST_BIN = c.bin
  mkdirp(dns_dir)
  local path = c.root .. "/dns-body"
  write(path, source); P.run({ "chmod", "755", path })
  c.dns_dir, c.dns_nm, c.dns_resolved, c.dns_script = dns_dir, dns_nm, dns_resolved, path
  local responses = {
    ["-t -e no -f UUID,TYPE connection show"] = UUID .. ":802-11-wireless\n66666666-7777-8888-9999-aaaaaaaaaaaa:vpn",
  }
  for field, value in pairs({ ["ipv4.dns"] = "192.0.2.53", ["ipv6.dns"] = "",
    ["ipv4.ignore-auto-dns"] = "no", ["ipv6.ignore-auto-dns"] = "no" }) do
    responses["-e no -g " .. field .. " connection show uuid " .. UUID] = value
  end
  c.dns_responses = responses
end

local function run_dns_body(c, provider, extra)
  local env = {}
  for k, v in pairs(c.env) do env[k] = v end
  env.TEST_NM_RESPONSES = H.json.encode(c.dns_responses)
  for k, v in pairs(extra or {}) do env[k] = v end
  return P.run({ c.dns_script, provider }, { env = env, clear_env = true, timeout = 10 })
end

S.test("dns paired files profiles preserved before fixed writes", function()
  with_ctx(function(c)
    dns_fixture(c)
    local r = run_dns_body(c, "Google")
    T.eq(r.code, 0, r.stderr)
    local snapshot = nil
    local p = io.popen("ls -d " .. c.dns_dir .. "/recovery/dns.* 2>/dev/null")
    local line = p:read("*l"); p:close()
    T.neq(line, nil)
    snapshot = line
    local original = H.json.decode(read(snapshot .. "/checkpoint.json")).before
    T.eq(original.files[c.dns_nm], { present = false })
    local decoded = P.run({ "/usr/bin/base64", "-d" },
      { stdin = original.files[c.dns_resolved].bytes, timeout = 10 })
    T.eq(decoded.stdout, "[Resolve]\nDNS=192.0.2.1\n# original\n")
    T.eq(original.profiles[UUID].fields["ipv4.dns"], "192.0.2.53")
    T.contains(read(c.dns_nm), "servers=8.8.8.8")
    T.contains(read(c.dns_resolved), "DNS=8.8.8.8#dns.google")
    local n = 0
    for _, call in ipairs(c.calls("nmcli")) do
      if call.args[1] == "connection" and call.args[2] == "modify" then n = n + 1 end
    end
    T.eq(n, 1)
  end)
end)

S.test("dns backup or profile query failure stops every mutation", function()
  with_ctx(function(c)
    dns_fixture(c)
    local before = read(c.dns_resolved)
    local saved = c.dns_dir .. "/original.resolved"
    P.run({ "mv", c.dns_resolved, saved }); P.run({ "ln", "-s", saved, c.dns_resolved })
    T.neq(run_dns_body(c, "Google").code, 0)
    T.eq(read(c.dns_resolved), before)
    P.run({ "rm", "-f", c.dns_resolved }); P.run({ "mv", saved, c.dns_resolved })
    T.neq(run_dns_body(c, "Google", { TEST_NM_FAIL = "1" }).code, 0)
    T.eq(read(c.dns_resolved), before)
    T.eq(exists(c.dns_nm), false)
    for _, call in ipairs(c.calls("nmcli")) do
      T.neq(call.args[1] == "connection" and call.args[2] == "modify", true)
    end
  end)
end)

S.test("dns source mutation refuses untrusted copy", function()
  with_ctx(function(c)
    if P.run({ "/usr/bin/id", "-u" }).stdout:match("^%s*0") then T.skip("root cannot test unprivileged authorization") end
    local r = c.run("tam-dns", { "Google" })
    T.neq(r.code, 0)
    T.contains(r.stderr, "only the installed read-only copy")
    T.eq(c.calls("nmcli"), {})
  end)
end)

return S
