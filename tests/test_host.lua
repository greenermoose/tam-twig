--- Registry, settings, and clock-adapter checks for the shell proof.
local H = require("harness")

local ROOT = H.ROOT
local DESKTOP = ROOT .. "/src/desktop"
local SHELL_HOST = DESKTOP .. "/shell/host"
package.path = SHELL_HOST .. "/?.lua;" .. package.path
local dock_start = require("dock_start")
local registry = require("registry")
local settings_store = require("settings_store")

local T = H.suite("test_host")

local LUA = os.getenv("LUA") or "lua5.5"

local function manifest(root, plugin_id, entry)
  plugin_id = plugin_id or "fred.clock"
  entry = entry or "BarWidget.qml"
  H.write(root .. "/BarWidget.qml", "import QtQuick\nItem {}\n")
  H.write(root .. "/manifest.json", H.json_encode({
    schemaVersion = 1, id = plugin_id, kinds = { "bar-widget" },
    entryPoints = { barWidget = entry },
  }))
end

local function resolved(path)
  local r = H.run({ "realpath", "--", path })
  H.eq(r.code, 0, r.err)
  return (r.out:gsub("\n$", ""))
end

T("bundle version wins over legacy version file", function()
  local tmp = H.tmpdir("host-shell")
  H.mkdirp(tmp .. "/share/tamlinux/shell")
  H.write(tmp .. "/share/tamlinux/version", "0.1.0\n")
  H.write(tmp .. "/BUNDLE", "format 1\nname tamlinux\nversion 1.2.3-dev\n")
  local v1 = dock_start.shell_version(tmp .. "/share/tamlinux/shell")
  H.write(tmp .. "/BUNDLE", "format 99\nname tamlinux\nversion 9.9.9\n")
  local v2 = dock_start.shell_version(tmp .. "/share/tamlinux/shell")
  H.eq(v1, "1.2.3-dev")
  H.eq(v2, "0.1.0")
end)

T("accepts a contained entry", function()
  local tmp = H.tmpdir("host-reg")
  manifest(tmp)
  local record = registry.validate_directory(tmp)
  H.eq(record.id, "fred.clock")
  H.ok(record.entry:sub(-13) == "BarWidget.qml", record.entry)
end)

T("rejects duplicate ids", function()
  local tmp = H.tmpdir("host-reg")
  manifest(tmp)
  local seen = {}
  registry.validate_directory(tmp, seen)
  H.raises_like(function() registry.validate_directory(tmp, seen) end,
    "duplicate plugin id: fred.clock")
end)

T("accepts two plugins and rejects a repeated id", function()
  local tmp = H.tmpdir("host-reg")
  H.mkdirp(tmp .. "/first")
  H.mkdirp(tmp .. "/second")
  manifest(tmp .. "/first", "fred.clock")
  manifest(tmp .. "/second", "tamlinux.fixture")
  H.mkdirp(tmp .. "/again")
  manifest(tmp .. "/again", "fred.clock")
  local records = registry.validate_directories({ tmp .. "/first", tmp .. "/second" })
  local ids = {}
  for _, r in ipairs(records) do ids[#ids + 1] = r.id end
  H.eq(ids, { "fred.clock", "tamlinux.fixture" })
  H.raises_like(function()
    registry.validate_directories({ tmp .. "/first", tmp .. "/again" })
  end, "duplicate plugin id: fred.clock")
end)

T("rejects malformed manifest", function()
  local tmp = H.tmpdir("host-reg")
  H.write(tmp .. "/manifest.json", "{")
  H.raises_like(function() registry.validate_directory(tmp) end,
    "malformed manifest: manifest.json")
end)

T("rejects missing entry", function()
  local tmp = H.tmpdir("host-reg")
  manifest(tmp, "fred.clock", "Missing.qml")
  os.remove(tmp .. "/BarWidget.qml")
  H.raises_like(function() registry.validate_directory(tmp) end,
    "entry point does not exist: Missing.qml")
end)

T("rejects parent escape and symlink", function()
  local function write_manifest(root, entry)
    H.write(root .. "/manifest.json", H.json_encode({
      schemaVersion = 1, id = "fred.clock", kinds = { "bar-widget" },
      entryPoints = { barWidget = entry },
    }))
  end
  -- escape
  local tmp = H.tmpdir("host-reg")
  write_manifest(tmp, "../outside.qml")
  H.raises_like(function() registry.validate_directory(tmp) end, "entry point escapes")
  -- linked entry file
  tmp = H.tmpdir("host-reg")
  H.write(tmp .. "/BarWidget.qml", "import QtQuick\nItem {}\n")
  H.write(tmp .. "/real.qml", "Item {}\n")
  H.symlink(tmp .. "/real.qml", tmp .. "/linked.qml")
  write_manifest(tmp, "linked.qml")
  H.raises_like(function() registry.validate_directory(tmp) end, "contains a symlink")
  -- jump through a linked subdirectory component
  tmp = H.tmpdir("host-reg")
  H.write(tmp .. "/secret", "x")
  H.mkdirp(tmp .. "/sub")
  H.symlink(tmp .. "/secret", tmp .. "/sub/jump")
  H.write(tmp .. "/BarWidget.qml", "import QtQuick\nItem {}\n")
  write_manifest(tmp, "sub/jump")
  H.raises_like(function() registry.validate_directory(tmp) end, "contains a symlink")
end)

local REGISTRY_CLI = { LUA, SHELL_HOST .. "/registry.lua" }

local function run_registry(args)
  local argv = {}
  for _, a in ipairs(REGISTRY_CLI) do argv[#argv + 1] = a end
  for _, a in ipairs(args or {}) do argv[#argv + 1] = a end
  return H.run(argv, { timeout = 20 })
end

T("validate prints the record or fails", function()
  local tmp = H.tmpdir("host-regcli")
  H.mkdirp(tmp .. "/fred.clock")
  manifest(tmp .. "/fred.clock")
  local done = run_registry({ "validate", tmp .. "/fred.clock" })
  H.eq(done.code, 0, done.err)
  H.eq(H.json_decode(done.out).id, "fred.clock")
  os.remove(tmp .. "/fred.clock/BarWidget.qml")
  done = run_registry({ "validate", tmp .. "/fred.clock" })
  H.eq(done.code, 1)
  H.contains(done.err, "entry point does not exist")
  H.eq(done.out, "")
end)

T("entries leave a bad plugin off and say so", function()
  local tmp = H.tmpdir("host-regcli")
  for _, name in ipairs({ "fred.clock", "fred.weather", "fred.broken", "fred.misnamed" }) do
    H.mkdirp(tmp .. "/" .. name)
  end
  manifest(tmp .. "/fred.clock", "fred.clock")
  manifest(tmp .. "/fred.weather", "fred.weather")
  manifest(tmp .. "/fred.broken", "fred.broken", "Missing.qml")
  manifest(tmp .. "/fred.misnamed", "fred.other")
  H.mkdirp(tmp .. "/.fred.clock.test.1")
  H.write(tmp .. "/README", "not a plugin\n")
  local done = run_registry({ "entries", tmp })
  H.eq(done.code, 0, done.err)
  local entries = H.json_decode(done.out)
  local keys = {}
  for k in pairs(entries) do keys[#keys + 1] = k end
  table.sort(keys)
  H.eq(keys, { "fred.clock", "fred.weather" })
  H.ok(entries["fred.clock"]:sub(-#"/fred.clock/BarWidget.qml") == "/fred.clock/BarWidget.qml")
  H.contains(done.err, "left off the bar: fred.broken: entry point does not exist")
  H.contains(done.err, "left off the bar: fred.misnamed: manifest id 'fred.other'")
end)

T("entries follow a linked plugin directory", function()
  local tmp = H.tmpdir("host-regcli")
  H.mkdirp(tmp .. "/store-fred.clock")
  manifest(tmp .. "/store-fred.clock", "fred.clock")
  H.mkdirp(tmp .. "/plugins")
  H.symlink(tmp .. "/store-fred.clock", tmp .. "/plugins/fred.clock")
  local entries, problems = registry.plugin_entries(tmp .. "/plugins")
  H.eq(problems, {})
  H.eq(entries, { ["fred.clock"] = resolved(tmp .. "/store-fred.clock") .. "/BarWidget.qml" })
end)

T("usage and missing directory", function()
  H.eq(run_registry({}).code, 2)
  local done = run_registry({ "entries", "/nonexistent/plugins" })
  H.eq(done.code, 0)
  H.eq(H.json_decode(done.out), {})
  H.contains(done.err, "not a directory")
end)

T("compositor host backend files exist", function()
  H.ok(H.isfile(DESKTOP .. "/shell/host/compositor_backend.lua"))
  H.ok(H.isfile(DESKTOP .. "/shell/host/compositor_commands.lua"))
end)

T("settings round trip and rejection", function()
  local tmp = H.tmpdir("host-settings")
  local dir = tmp .. "/settings"
  H.mkdirp(dir)
  H.chmod("700", dir)
  local allowed = { ["fred.clock"] = true }
  local path = settings_store.write_settings(dir, {
    version = 1,
    entries = { ["fred.clock"] = { id = "fred.clock", format = "HH:mm", badgeMinutes = 60 } },
  }, allowed)
  H.eq(path, dir .. "/settings.json")
  H.eq(H.stat_mode(path), "600")
  local loaded = settings_store.read_settings(path, allowed)
  H.eq(loaded.entries["fred.clock"].format, "HH:mm")
  H.raises_like(function()
    settings_store.write_settings(dir, {
      version = 1, entries = { other = { id = "other" } },
    }, allowed)
  end, "SettingsError: unknown plugin id: other")
  H.raises_like(function()
    settings_store.validate_document({
      version = 1,
      entries = { ["fred.clock"] = { id = "fred.clock", format = { bad = true } } },
    }, allowed)
  end, "SettingsError: unsupported setting type for format")
end)

T("settings allows each registered id", function()
  local tmp = H.tmpdir("host-settings")
  local dir = tmp .. "/settings"
  H.mkdirp(dir)
  H.chmod("700", dir)
  local allowed = { ["fred.clock"] = true, ["tamlinux.fixture"] = true }
  local path = settings_store.write_settings(dir, {
    version = 1,
    entries = {
      ["fred.clock"] = { id = "fred.clock", format = "HH:mm" },
      ["tamlinux.fixture"] = { id = "tamlinux.fixture", marker = "step2" },
    },
  }, allowed)
  local loaded = settings_store.read_settings(path, allowed)
  H.eq(loaded.entries["tamlinux.fixture"].marker, "step2")
  H.raises_like(function()
    settings_store.validate_document({
      version = 1,
      entries = { ["omarchy.osd"] = { id = "omarchy.osd" } },
    }, allowed)
  end, "SettingsError: unknown plugin id: omarchy.osd")
end)

T("settings refuses a shared directory", function()
  local tmp = H.tmpdir("host-settings")
  local dir = tmp .. "/open"
  H.mkdirp(dir)
  H.chmod("755", dir)
  H.raises_like(function()
    settings_store.write_settings(dir, {
      version = 1,
      entries = { ["fred.clock"] = { id = "fred.clock" } },
    }, { ["fred.clock"] = true })
  end, "SettingsError: settings directory must be private")
end)

T("source version and missing metadata", function()
  local tmp = H.tmpdir("host-srcver")
  H.mkdirp(tmp .. "/src/desktop/shell")
  local shell = tmp .. "/src/desktop/shell"
  local before = dock_start.shell_version(shell)
  H.write(tmp .. "/VERSION", "0.4.4-a\n")
  local after = dock_start.shell_version(shell)
  H.eq(before, "unknown")
  H.eq(after, "0.4.4-a")
end)

T("local dev install falls back to system delivery version and notes", function()
  local tmp = H.tmpdir("host-dev-fallback")
  local local_shell = tmp .. "/local/share/tamlinux/shell"
  local sys_share = tmp .. "/sys/share/tamlinux"
  H.mkdirp(local_shell)
  H.mkdirp(sys_share)

  -- Without any system delivery metadata, local dev install returns unknown / empty.
  H.eq(dock_start.shell_version(local_shell, { sys_share }), "unknown")
  H.eq(dock_start.shell_version_notes(local_shell, { sys_share }), "")

  -- A component installation and an older local override must not shadow the product.
  H.write(tmp .. "/local/share/tamlinux/version", "0.3.45\n")
  H.write(tmp .. "/local/share/tamlinux/cultivar", "Development\n")
  H.eq(dock_start.shell_version(local_shell, { sys_share }), "unknown")

  H.write(sys_share .. "/version-notes.txt", "Tamlinux 0.9.4 version notes\n")
  H.eq(dock_start.shell_version_notes(local_shell, { sys_share }), "")

  -- System delivery VERSION (at <prefix>/VERSION) and version-notes.txt are resolved.
  H.write(tmp .. "/sys/VERSION", "0.9.4\n")
  H.eq(dock_start.shell_version(local_shell, { sys_share }), "0.9.4")
  H.eq(dock_start.shell_version_notes(local_shell, { sys_share }), sys_share .. "/version-notes.txt")

  -- System delivery share/tamlinux/version takes precedence over prefix VERSION.
  H.write(sys_share .. "/version", "0.9.5\n")
  H.eq(dock_start.shell_version(local_shell, { sys_share }), "0.9.5")

  -- Local prefix metadata still wins over system fallback when present.
  H.write(tmp .. "/local/share/tamlinux/version", "0.9.6-dev\n")
  H.write(tmp .. "/local/share/tamlinux/version-notes.txt", "Tamlinux 0.9.6-dev version notes\n")
  H.eq(dock_start.shell_version(local_shell, { sys_share }), "0.9.6-dev")
  H.eq(dock_start.shell_version_notes(local_shell, { sys_share }), tmp .. "/local/share/tamlinux/version-notes.txt")
end)

T("initialize_defaults upgrades unmodified stock layouts and preserves customizations", function()
  local pre_glance = [[{
  "centerAnchor": "fred.clock",
  "layout": {
    "left": [
      { "id": "fred.workspaces" }
    ],
    "center": [
      { "id": "tamlinux.indicators" },
      { "id": "fred.tamversion" },
      { "id": "fred.clock" },
      { "id": "tamlinux.keyboard-layout" },
      { "id": "fred.weather" },
      { "id": "fred.tides" }
    ],
    "right": [
      { "id": "tamlinux.tray" },
      { "id": "tamlinux.notifications" },
      { "id": "fred.agents" },
      { "id": "tamlinux.bluetooth" },
      { "id": "tamlinux.network" },
      { "id": "tamlinux.audio" },
      { "id": "fred.keyboard" },
      { "id": "fred.monitor" },
      { "id": "fred.sysinfo" }
    ]
  }
}
]]
  local stock = H.read(ROOT .. "/data/dock-layout.json")

  -- 1. Pre-Glance stock layout is upgraded to current stock layout.
  local tmp = H.tmpdir("host-upgrade-stock")
  local layout = tmp .. "/.config/tamlinux/shell/layout.json"
  H.mkdirp(tmp .. "/.config/tamlinux/shell")
  H.write(layout, pre_glance)
  dock_start.initialize_defaults({ HOME = tmp })
  H.eq(H.read(layout), stock)

  -- 2. Pre-Glance stock layout with dragged edge / transparency keeps those fields.
  local tmp_edge = H.tmpdir("host-upgrade-edge")
  local layout_edge = tmp_edge .. "/.config/tamlinux/shell/layout.json"
  H.mkdirp(tmp_edge .. "/.config/tamlinux/shell")
  H.write(layout_edge, pre_glance:gsub("^{", '{\n  "position": "bottom",\n  "transparent": true,'))
  dock_start.initialize_defaults({ HOME = tmp_edge })
  local upgraded = H.json_decode(H.read(layout_edge))
  H.eq(upgraded.position, "bottom")
  H.eq(upgraded.transparent, true)
  H.eq(upgraded.layout, H.json_decode(stock).layout)

  -- 3. Future stock layout changes upgrade via the recorded stock signature.
  local tmp_future = H.tmpdir("host-upgrade-future")
  local v1 = tmp_future .. "/stock-v1.json"
  local v2 = tmp_future .. "/stock-v2.json"
  H.write(v1, '{"centerAnchor":"fred.clock","layout":{"left":[{"id":"fred.workspaces"}],"center":[{"id":"fred.clock"}],"right":[{"id":"tamlinux.system"}]}}\n')
  H.write(v2, '{"centerAnchor":"fred.clock","layout":{"left":[{"id":"fred.workspaces"}],"center":[{"id":"fred.clock"},{"id":"fred.weather"}],"right":[{"id":"tamlinux.system"}]}}\n')
  dock_start.initialize_defaults({ HOME = tmp_future, TAMLINUX_DEFAULT_BAR_LAYOUT = v1 })
  local layout_future = tmp_future .. "/.config/tamlinux/shell/layout.json"
  H.eq(H.read(layout_future), H.read(v1))
  dock_start.initialize_defaults({ HOME = tmp_future, TAMLINUX_DEFAULT_BAR_LAYOUT = v2 })
  H.eq(H.read(layout_future), H.read(v2))

  -- 4. Custom widget layouts are never overwritten.
  local tmp_custom = H.tmpdir("host-upgrade-custom")
  local layout_custom = tmp_custom .. "/.config/tamlinux/shell/layout.json"
  H.mkdirp(tmp_custom .. "/.config/tamlinux/shell")
  local custom = '{"centerAnchor":"fred.clock","layout":{"left":[],"center":[{"id":"fred.clock"}],"right":[{"id":"fred.agents"}]}}\n'
  H.write(layout_custom, custom)
  dock_start.initialize_defaults({ HOME = tmp_custom })
  H.eq(H.read(layout_custom), custom)

  -- 5. Symlinked layouts are never overwritten.
  local tmp_link = H.tmpdir("host-upgrade-link")
  local target_file = tmp_link .. "/dotfiles-layout.json"
  local layout_link = tmp_link .. "/.config/tamlinux/shell/layout.json"
  H.mkdirp(tmp_link .. "/.config/tamlinux/shell")
  H.write(target_file, pre_glance)
  H.symlink(target_file, layout_link)
  dock_start.initialize_defaults({ HOME = tmp_link })
  H.eq(H.read(target_file), pre_glance)
end)
