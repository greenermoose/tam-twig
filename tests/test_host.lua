--- Registry, settings, and clock-adapter checks for the shell proof.
local H = require("harness")
local P = require("pydriver")

local ROOT = H.ROOT
local DESKTOP = ROOT .. "/src/desktop"
local SHELL_HOST = DESKTOP .. "/shell/host"
package.path = SHELL_HOST .. "/?.lua;" .. package.path
local dock_start = require("dock_start")

local T = H.suite("test_host")

local PRE = ([==[
import importlib.util, json, os, sys
from pathlib import Path
sys.path.insert(0, "HOSTDIR")
import registry
import settings_store
from unittest.mock import patch
]==]):gsub("HOSTDIR", SHELL_HOST)

local function manifest(root, plugin_id, entry)
  plugin_id = plugin_id or "fred.clock"
  entry = entry or "BarWidget.qml"
  H.write(root .. "/BarWidget.qml", "import QtQuick\nItem {}\n")
  H.write(root .. "/manifest.json", H.json_encode({
    schemaVersion = 1, id = plugin_id, kinds = { "bar-widget" },
    entryPoints = { barWidget = entry },
  }))
end

local function ev(script, opts)
  -- NB: gsub chains return (string, count); only a table opts is honored.
  if type(opts) ~= "table" then opts = { cwd = ROOT } end
  return P.eval(PRE .. script, opts)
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
  local out = ev(([==[
record = registry.validate_directory(Path("ROOTDIR"))
emit({"id": record["id"], "entry": record["entry"]})
]==]):gsub("ROOTDIR", tmp))
  H.eq(out.id, "fred.clock")
  H.ok(out.entry:sub(-13) == "BarWidget.qml", out.entry)
end)

T("rejects duplicate ids", function()
  local tmp = H.tmpdir("host-reg")
  manifest(tmp)
  local out = ev(([==[
seen = set()
registry.validate_directory(Path("ROOTDIR"), seen)
try:
    registry.validate_directory(Path("ROOTDIR"), seen)
    emit({"raised": None})
except registry.RegistryError as error:
    emit({"raised": "RegistryError", "message": str(error)})
]==]):gsub("ROOTDIR", tmp))
  H.eq(out.raised, "RegistryError")
end)

T("accepts two plugins and rejects a repeated id", function()
  local tmp = H.tmpdir("host-reg")
  H.mkdirp(tmp .. "/first")
  H.mkdirp(tmp .. "/second")
  manifest(tmp .. "/first", "fred.clock")
  manifest(tmp .. "/second", "tamlinux.fixture")
  H.mkdirp(tmp .. "/again")
  manifest(tmp .. "/again", "fred.clock")
  local out = ev(([==[
records = registry.validate_directories([Path("R/first"), Path("R/second")])
try:
    registry.validate_directories([Path("R/first"), Path("R/again")])
    emit({"ids": [r["id"] for r in records], "raised": None})
except registry.RegistryError as error:
    emit({"ids": [r["id"] for r in records], "raised": "RegistryError"})
]==]):gsub("R/", tmp .. "/"))
  H.eq(out.ids, { "fred.clock", "tamlinux.fixture" })
  H.eq(out.raised, "RegistryError")
end)

T("rejects malformed manifest", function()
  local tmp = H.tmpdir("host-reg")
  H.write(tmp .. "/manifest.json", "{")
  local out = ev(([==[
try:
    registry.validate_directory(Path("ROOTDIR"))
    emit({"raised": None})
except registry.RegistryError:
    emit({"raised": "RegistryError"})
]==]):gsub("ROOTDIR", tmp))
  H.eq(out.raised, "RegistryError")
end)

T("rejects missing entry", function()
  local tmp = H.tmpdir("host-reg")
  manifest(tmp, "fred.clock", "Missing.qml")
  os.remove(tmp .. "/BarWidget.qml")
  local out = ev(([==[
try:
    registry.validate_directory(Path("ROOTDIR"))
    emit({"raised": None})
except registry.RegistryError:
    emit({"raised": "RegistryError"})
]==]):gsub("ROOTDIR", tmp))
  H.eq(out.raised, "RegistryError")
end)

T("rejects parent escape and symlink", function()
  local cases = { "escape", "linked", "jump" }
  for _, kind in ipairs(cases) do
    local tmp = H.tmpdir("host-reg")
    local outs = ev(([==[
import os
root = Path("ROOTDIR")
if "KIND" == "escape":
    (root / "manifest.json").write_text(json.dumps({"schemaVersion": 1, "id": "fred.clock",
        "kinds": ["bar-widget"], "entryPoints": {"barWidget": "../outside.qml"}}))
elif "KIND" == "linked":
    (root / "BarWidget.qml").write_text("import QtQuick\nItem {}\n")
    (root / "manifest.json").write_text(json.dumps({"schemaVersion": 1, "id": "fred.clock",
        "kinds": ["bar-widget"], "entryPoints": {"barWidget": "linked.qml"}}))
    (root / "real.qml").write_text("Item {}\n")
    (root / "linked.qml").symlink_to(root / "real.qml")
else:
    (root / "manifest.json").write_text(json.dumps({"schemaVersion": 1, "id": "fred.clock",
        "kinds": ["bar-widget"], "entryPoints": {"barWidget": "sub/jump"}}))
    (root / "secret").write_text("x")
    (root / "sub").mkdir()
    (root / "sub/jump").symlink_to(root / "secret")
    (root / "BarWidget.qml").write_text("import QtQuick\nItem {}\n")
try:
    registry.validate_directory(root)
    emit({"raised": None})
except registry.RegistryError:
    emit({"raised": "RegistryError"})
]==]):gsub("ROOTDIR", tmp):gsub("KIND", kind))
    H.eq(outs.raised, "RegistryError", kind)
  end
end)

local REGISTRY_CLI = { "python3", "-I", SHELL_HOST .. "/registry.py" }

local function run_registry(args, extra_env)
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
  local out = ev(([==[
entries, problems = registry.plugin_entries(Path("PDIR"))
emit({"problems": problems, "entries": entries})
]==]):gsub("PDIR", tmp .. "/plugins"))
  H.eq(out.problems, {})
  H.eq(out.entries, { ["fred.clock"] = tmp .. "/store-fred.clock/BarWidget.qml" })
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
  local out = ev(([==[
import stat as _stat
path = settings_store.write_settings(Path("SETDIR"), {
    "version": 1,
    "entries": {"fred.clock": {"id": "fred.clock", "format": "HH:mm", "badgeMinutes": 60}},
}, {"fred.clock"})
mode = oct(_stat.S_IMODE(Path(path).stat().st_mode))
loaded = settings_store.read_settings(path, {"fred.clock"})
errors = []
for doc in ({"version": 1, "entries": {"other": {"id": "other"}}},
            {"version": 1, "entries": {"fred.clock": {"id": "fred.clock", "format": {"bad": True}}}}):
    try:
        settings_store.write_settings(Path("SETDIR"), doc, {"fred.clock"}) if "other" in doc["entries"] else settings_store.validate_document(doc, {"fred.clock"})
        errors.append(None)
    except settings_store.SettingsError:
        errors.append("SettingsError")
emit({"path": str(path), "mode": mode,
      "format": loaded["entries"]["fred.clock"]["format"], "errors": errors})
]==]):gsub("SETDIR", dir))
  H.eq(out.mode, "0o600")
  H.eq(out.format, "HH:mm")
  H.eq(out.errors, { "SettingsError", "SettingsError" })
end)

T("settings allows each registered id", function()
  local tmp = H.tmpdir("host-settings")
  local dir = tmp .. "/settings"
  H.mkdirp(dir)
  H.chmod("700", dir)
  local out = ev(([==[
allowed = {"fred.clock", "tamlinux.fixture"}
path = settings_store.write_settings(Path("SETDIR"), {
    "version": 1,
    "entries": {
        "fred.clock": {"id": "fred.clock", "format": "HH:mm"},
        "tamlinux.fixture": {"id": "tamlinux.fixture", "marker": "step2"},
    },
}, allowed)
loaded = settings_store.read_settings(path, allowed)
try:
    settings_store.validate_document({
        "version": 1,
        "entries": {"omarchy.osd": {"id": "omarchy.osd"}},
    }, allowed)
    emit({"marker": loaded["entries"]["tamlinux.fixture"]["marker"], "raised": None})
except settings_store.SettingsError:
    emit({"marker": loaded["entries"]["tamlinux.fixture"]["marker"], "raised": "SettingsError"})
]==]):gsub("SETDIR", dir))
  H.eq(out.marker, "step2")
  H.eq(out.raised, "SettingsError")
end)

T("settings refuses a shared directory", function()
  local tmp = H.tmpdir("host-settings")
  local dir = tmp .. "/open"
  H.mkdirp(dir)
  H.chmod("755", dir)
  local out = ev(([==[
try:
    settings_store.write_settings(Path("SETDIR"), {
        "version": 1,
        "entries": {"fred.clock": {"id": "fred.clock"}},
    }, {"fred.clock"})
    emit({"raised": None})
except settings_store.SettingsError:
    emit({"raised": "SettingsError"})
]==]):gsub("SETDIR", dir))
  H.eq(out.raised, "SettingsError")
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
