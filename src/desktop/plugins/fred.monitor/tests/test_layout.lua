-- Lua port of test_layout.py: fred-monitor-layout transactions and profiles.
local H = require("harness")
local ffi = require("ffi")
ffi.cdef[[int setenv(const char*, const char*, int); int unsetenv(const char*);]]
local function set_env(k, v)
  if v == nil then ffi.C.unsetenv(k) else ffi.C.setenv(k, v, 1) end
end
local function with_env(map, fn)
  local saved = {}
  for k in pairs(map) do saved[k] = os.getenv(k) end
  for k, v in pairs(map) do set_env(k, v) end
  local ok, err = pcall(fn)
  for k, v in pairs(saved) do set_env(k, v) end
  if not ok then error(err, 0) end
end

local PLUGIN = H.ROOT .. "/src/desktop/plugins/fred.monitor"
local HOST = H.ROOT .. "/src/desktop/shell/host"
set_env("TAMLINUX_COMPOSITOR_COMMANDS", HOST)
local LAYOUT = assert(loadfile(PLUGIN .. "/fred-monitor-layout"))()
local T = H.suite("fred.monitor.test_layout")

local SAMPLE = {
  { name = "DP-2", enabled = true, width = 1920, height = 1080, refreshRate = 60, x = 0, y = 720, scale = 1.5, transform = 0 },
  { name = "DP-1", enabled = true, width = 2560, height = 1440, refreshRate = 59.951, x = 1280, y = 0, scale = 1, transform = 0 },
  { name = "HDMI-A-1", enabled = true, width = 1920, height = 1080, refreshRate = 60, x = 3840, y = 360, scale = 1, transform = 0 },
}
local function sample_obj(items)
  local out = {}
  for _, it in ipairs(items or SAMPLE) do
    local o = LAYOUT.obj({})
    for k, v in pairs(it) do o[k] = v end
    out[#out + 1] = o
  end
  return out
end
local function copy_layout(items)
  local out = {}
  for i, it in ipairs(items) do
    local o = LAYOUT.obj({})
    for k, v in pairs(it) do o[k] = v end
    out[i] = o
  end
  return out
end
local function stub_all(map)
  local restores = {}
  for name, fn in pairs(map) do
    local orig = LAYOUT[name]
    LAYOUT[name] = fn
    restores[#restores + 1] = function() LAYOUT[name] = orig end
  end
  return function() for _, r in ipairs(restores) do r() end end
end
local function queue(values)
  local i = 0
  return function()
    i = i + 1
    local v = values[math.min(i, #values)]
    if type(v) == "table" and v._error ~= nil then error(v._error, 0) end
    return v
  end
end
local function tx1(fn) return function(cb) return cb(1) end end

T("preview reverts when live readback differs", function()
  local before = LAYOUT.validate_layout(sample_obj())
  local proposed = copy_layout(before); proposed[1].x = proposed[1].x + 10
  local applied, cleared, emitted = {}, 0, 0
  local restore = stub_all({
    read_stdin_layout = function() return proposed end,
    with_transaction = tx1(),
    read_json_at = function() return nil end,
    capture_layout = queue({ before, before, before }),
    write_json_at = function() end,
    spawn_guard = function() end,
    clear_state = function() cleared = cleared + 1 end,
    apply_layout = function(l) applied[#applied + 1] = l end,
    live_actions = function() return true end,
    emit = function() emitted = emitted + 1 end,
  })
  local ok, err = pcall(LAYOUT.preview)
  restore()
  H.eq(ok, false)
  H.contains(tostring(err), "readback")
  H.eq(applied, { proposed, before })
  H.eq(cleared, 1)
  H.eq(emitted, 0)
end)

T("preview preserves recovery state when restoration fails", function()
  local before = LAYOUT.validate_layout(sample_obj())
  local proposed = copy_layout(before); proposed[1].x = proposed[1].x + 10
  local cleared, emitted = 0, 0
  local restore = stub_all({
    read_stdin_layout = function() return proposed end,
    with_transaction = tx1(),
    read_json_at = function() return nil end,
    capture_layout = function() return before end,
    write_json_at = function() end,
    spawn_guard = function() end,
    clear_state = function() cleared = cleared + 1 end,
    apply_layout = queue({ { _error = "rejected" }, { _error = "restore failed" } }),
    live_actions = function() return true end,
    emit = function() emitted = emitted + 1 end,
  })
  local ok, err = pcall(LAYOUT.preview)
  restore()
  H.eq(ok, false)
  H.contains(tostring(err), "recovery state preserved")
  H.eq(cleared, 0)
  H.eq(emitted, 0)
end)

T("preview preserves recovery state when restoration readback mismatches", function()
  local before = LAYOUT.validate_layout(sample_obj())
  local proposed = copy_layout(before); proposed[1].x = proposed[1].x + 10
  local drifted = copy_layout(before); drifted[1].y = drifted[1].y + 50
  local cleared = 0
  local restore = stub_all({
    read_stdin_layout = function() return proposed end,
    with_transaction = tx1(),
    read_json_at = function() return nil end,
    capture_layout = queue({ before, drifted, drifted }),
    write_json_at = function() end,
    spawn_guard = function() end,
    clear_state = function() cleared = cleared + 1 end,
    apply_layout = function() end,
    live_actions = function() return true end,
    emit = function() end,
  })
  local ok, err = pcall(LAYOUT.preview)
  restore()
  H.eq(ok, false)
  H.contains(tostring(err), "recovery state preserved")
  H.eq(cleared, 0)
end)

T("revert preserves recovery state when restoration fails", function()
  local before = LAYOUT.validate_layout(sample_obj())
  local cleared = 0
  local restore = stub_all({
    with_transaction = tx1(),
    read_json_at = function() return LAYOUT.obj({ token = "tok-1", before = before, proposed = before, deadline = 0 }) end,
    apply_layout = function() error("restore failed", 0) end,
    clear_state = function() cleared = cleared + 1 end,
    live_actions = function() return true end,
  })
  local ok, err = pcall(function() LAYOUT.revert("tok-1") end)
  restore()
  H.eq(ok, false)
  H.contains(tostring(err), "restore failed")
  H.eq(cleared, 0)
end)

T("tam pane apply uses single transaction args and closed env", function()
  local layout = LAYOUT.validate_layout(sample_obj({
    { name = "DP-2", enabled = true, width = 1920, height = 1080, refreshRate = 60, x = 0, y = 720, scale = 1.5, transform = 1 },
    { name = "DP-1", enabled = false, width = 0, height = 0, refreshRate = 0, x = 1280, y = 0, scale = 1, transform = 0 },
  }))
  local tmp = H.tmpdir("layout-bin")
  local bin_dir = tmp .. "/bin"; H.mkdirp(bin_dir)
  local log = tmp .. "/helper.log"
  local helper = bin_dir .. "/tam-pane-output"
  H.write(helper, "#!/bin/sh\n"
    .. "printf '%s\\n' \"$*\" >> '" .. log .. "'\n"
    .. "env | sort >> '" .. log .. ".env'\n"
    .. "exit 0\n")
  H.chmod("755", helper)
  with_env({
    TAM_PANE_SOCKET = "/run/user/1000/tam-pane/wayland-0.sock",
    HYPRLAND_INSTANCE_SIGNATURE = "",
    TAMLINUX_COMPOSITOR_LIVE_ACTIONS = "1",
    TAMLINUX_BIN = bin_dir,
    XDG_RUNTIME_DIR = "/run/user/1000",
    WAYLAND_DISPLAY = "wayland-0",
    UNRELATED_SECRET = "do-not-pass",
  }, function() LAYOUT.apply_layout(layout) end)
  H.eq(H.read(log), "DP-2,1,1920,1080,60000,0,720,1.5,1 DP-1,0,0,0,0,1280,0,1,0\n")
  local envlog = H.read(log .. ".env")
  H.contains(envlog, "WAYLAND_DISPLAY=wayland-0")
  H.contains(envlog, "XDG_RUNTIME_DIR=/run/user/1000")
  H.not_contains(envlog, "do-not-pass")
  H.not_contains(envlog, "UNRELATED_SECRET")
end)

T("find tam pane output enforces installed paths", function()
  local tmp = H.tmpdir("layout-find")
  with_env({ TAMLINUX_BIN = "relative/bin" }, function()
    local ok, err = pcall(LAYOUT.find_tam_pane_output)
    H.eq(ok, false); H.contains(tostring(err), "absolute")
  end)
  local empty_bin = tmp .. "/empty-bin"; H.mkdirp(empty_bin)
  with_env({ TAMLINUX_BIN = empty_bin }, function()
    local ok, err = pcall(LAYOUT.find_tam_pane_output)
    H.eq(ok, false); H.contains(tostring(err), "unavailable")
  end)
  local staged_script = tmp .. "/share/tamlinux/plugins/fred.monitor/fred-monitor-layout"
  H.mkdirp(tmp .. "/share/tamlinux/plugins/fred.monitor")
  H.write(staged_script, "#!/usr/bin/luajit\n")
  local staged_bin = tmp .. "/bin"; H.mkdirp(staged_bin)
  local staged_helper = staged_bin .. "/tam-pane-output"
  H.write(staged_helper, "#!/bin/sh\nexit 0\n"); H.chmod("755", staged_helper)
  local saved = LAYOUT._script_path
  LAYOUT._script_path = staged_script
  with_env({ TAMLINUX_BIN = "" }, function()
    H.eq(LAYOUT.find_tam_pane_output(), staged_helper)
  end)
  LAYOUT._script_path = saved
end)

T("validation and hl rule", function()
  local validated = LAYOUT.validate_layout(sample_obj())
  H.eq(validated[2].name, "DP-1")
  with_env({ TAM_PANE_SOCKET = "" }, function()
    H.eq(LAYOUT.lua_rule(validated[2]),
      'hl.monitor({ output = "DP-1", mode = "2560x1440@59.951", position = "1280x0", scale = 1, transform = 0, disabled = false })')
  end)
end)

T("rejects unsafe name and all disabled", function()
  local unsafe = sample_obj({ { name = 'DP-1" }) os.execute("bad") --', enabled = true, width = 1920, height = 1080, refreshRate = 60, x = 0, y = 0, scale = 1, transform = 0 } })
  H.eq(pcall(LAYOUT.validate_layout, unsafe), false)
  local all_disabled = {}
  for _, it in ipairs(SAMPLE) do
    local o = LAYOUT.obj({ name = it.name, enabled = false, width = 0, height = 0, refreshRate = 0, x = 0, y = 0, scale = 1, transform = 0 })
    all_disabled[#all_disabled + 1] = o
  end
  H.eq(pcall(LAYOUT.validate_layout, all_disabled), false)
end)

T("disabled output may have zero sized runtime state", function()
  local layout = sample_obj({
    SAMPLE[1],
    { name = "DP-1", enabled = false, width = 0, height = 0, refreshRate = 0, x = 1280, y = 0, scale = 1, transform = 0 },
  })
  local validated = LAYOUT.validate_layout(layout)
  H.eq(validated[2].enabled, false)
end)

T("managed block replacement preserves surroundings", function()
  local text = "before\n" .. LAYOUT.START_MARKER .. "\nold\n" .. LAYOUT.END_MARKER .. "\nafter\n"
  local updated = LAYOUT.replace_managed_block(text, LAYOUT.validate_layout(sample_obj()))
  H.eq(updated:sub(1, 7), "before\n")
  H.ok(updated:sub(-6) == "after\n")
  H.contains(updated, 'output = "HDMI-A-1"')
  H.not_contains(updated, "\nold\n")
end)

T("layout comparison tolerates refresh rounding but not geometry", function()
  local expected = LAYOUT.validate_layout(sample_obj())
  local rounded = copy_layout(expected); rounded[2].refreshRate = 59.95
  H.eq(LAYOUT.layouts_match(expected, rounded), true)
  local moved = copy_layout(rounded); moved[2].x = moved[2].x + 1
  H.eq(LAYOUT.layouts_match(expected, moved), false)
  local shorter = {}
  for i = 1, #rounded - 1 do shorter[i] = rounded[i] end
  H.eq(LAYOUT.layouts_match(shorter, rounded), false)
end)
T("persist layout only replaces managed block", function()
  local tmp = H.tmpdir("layout-persist")
  local hypr = tmp .. "/tamlinux/hypr"; H.mkdirp(hypr)
  local target = hypr .. "/monitors.lua"
  H.write(target, "before\n" .. LAYOUT.START_MARKER .. "\nold\n" .. LAYOUT.END_MARKER .. "\nafter\n")
  with_env({
    TAM_PANE_SOCKET = "", XDG_CONFIG_HOME = tmp,
    XDG_STATE_HOME = tmp .. "/state", TAMLINUX_COMPOSITOR_LIVE_ACTIONS = "1",
  }, function()
    LAYOUT.persist_layout(LAYOUT.validate_layout(sample_obj()))
  end)
  local updated = H.read(target)
  H.eq(updated:sub(1, 7), "before\n")
  H.ok(updated:sub(-6) == "after\n")
  H.not_contains(updated, "\nold\n")
  local backups = H.find(tmp .. "/state/tamlinux/monitor/backups", "*.lua")
  H.eq(#backups, 1)
  H.eq(H.stat_mode(backups[1]), "600")
end)

T("persist layout records without the live flag", function()
  local tmp = H.tmpdir("layout-nolive")
  local hypr = tmp .. "/tamlinux/hypr"; H.mkdirp(hypr)
  local target = hypr .. "/monitors.lua"
  local original = "before\n" .. LAYOUT.START_MARKER .. "\nold\n" .. LAYOUT.END_MARKER .. "\nafter\n"
  H.write(target, original)
  with_env({ TAM_PANE_SOCKET = "", XDG_CONFIG_HOME = tmp }, function()
    ffi.C.unsetenv("TAMLINUX_COMPOSITOR_LIVE_ACTIONS")
    local ok, err = pcall(LAYOUT.persist_layout, LAYOUT.validate_layout(sample_obj()))
    H.eq(ok, false); H.contains(tostring(err), "layout write recorded")
  end)
  H.eq(H.read(target), original)
end)

T("named and automatic profiles round trip privately", function()
  local tmp = H.tmpdir("layout-profiles")
  with_env({ XDG_STATE_HOME = tmp }, function()
    local restore = stub_all({
      capture_layout = function() return LAYOUT.validate_layout(sample_obj()) end,
      emit = function() end,
    })
    local ok, err = pcall(function()
      LAYOUT.save_profile("Desk")
      LAYOUT.remember_automatic_profiles(sample_obj(), sample_obj({
        { name = "DP-2", enabled = true, width = 1920, height = 1080, refreshRate = 60, x = 0, y = 0, scale = 1.5, transform = 0 },
        { name = "DP-1", enabled = true, width = 2560, height = 1440, refreshRate = 59.951, x = 1280, y = 0, scale = 1, transform = 0 },
        { name = "HDMI-A-1", enabled = true, width = 1920, height = 1080, refreshRate = 60, x = 3840, y = 0, scale = 1, transform = 0 },
      }))
      local dirpath = LAYOUT.open_profile_directory()
      local store = LAYOUT.read_profiles_at(dirpath)
      local ids = {}
      for _, item in ipairs(LAYOUT.profile_listing(store)) do ids[#ids + 1] = item.id end
      H.eq(ids, { "automatic:previous", "automatic:last-saved", "user:Default", "user:Desk" })
      H.eq(LAYOUT.find_profile_layout(store, "user:Desk")[2].name, "DP-1")
      local profile_file = tmp .. "/tamlinux/monitor/" .. LAYOUT.PROFILES_FILE
      H.eq(H.stat_mode(profile_file), "600")
      H.eq(pcall(LAYOUT.save_profile, "desk"), false)
      LAYOUT.delete_profile("user:Desk")
      local ids2 = {}
      for _, item in ipairs(LAYOUT.profile_listing(LAYOUT.read_profiles_at(dirpath))) do ids2[#ids2 + 1] = item.id end
      H.not_contains(table.concat(ids2, ","), "user:Desk")
    end)
    restore()
    if not ok then error(err, 0) end
  end)
end)

T("default profile is seeded and last layout cannot be deleted", function()
  local tmp = H.tmpdir("layout-default")
  with_env({ XDG_STATE_HOME = tmp }, function()
    local restore = stub_all({
      capture_layout = function() return LAYOUT.validate_layout(sample_obj()) end,
      emit = function() end,
    })
    local ok, err = pcall(function()
      local dirpath = LAYOUT.open_profile_directory()
      local store = LAYOUT.ensure_default_profile(dirpath, LAYOUT.read_profiles_at(dirpath))
      local ids = {}
      for _, item in ipairs(LAYOUT.profile_listing(store)) do ids[#ids + 1] = item.id end
      H.eq(ids, { "user:Default" })
      local okd, errd = pcall(LAYOUT.delete_profile, "user:Default")
      H.eq(okd, false); H.contains(tostring(errd), "at least one saved layout")
      LAYOUT.save_profile("Desk")
      LAYOUT.delete_profile("user:Default")
      local ids2 = {}
      for _, item in ipairs(LAYOUT.profile_listing(LAYOUT.read_profiles_at(dirpath))) do ids2[#ids2 + 1] = item.id end
      H.eq(ids2, { "user:Desk" })
    end)
    restore()
    if not ok then error(err, 0) end
  end)
end)

T("profile names are bounded", function()
  H.eq(LAYOUT.validate_profile_name("Desk setup"), "Desk setup")
  H.eq(pcall(LAYOUT.validate_profile_name, "../escape"), false)
  H.eq(pcall(LAYOUT.validate_profile_name, string.rep("x", LAYOUT.MAX_PROFILE_NAME + 1)), false)
end)

T("tam pane lua rule formats enabled and disabled", function()
  local validated = LAYOUT.validate_layout(sample_obj({
    { name = "DP-1", enabled = true, width = 2560, height = 1440, refreshRate = 59.951, x = 1280, y = 0, scale = 1, transform = 2 },
    { name = "DP-2", enabled = false, width = 0, height = 0, refreshRate = 0, x = 0, y = 720, scale = 1.5, transform = 0 },
  }))
  with_env({ TAM_PANE_SOCKET = "/run/user/1000/tam-pane/wayland-0.sock", HYPRLAND_INSTANCE_SIGNATURE = "" }, function()
    H.eq(LAYOUT.lua_rule(validated[1]),
      'tp.monitor({ output = "DP-1", mode = "2560x1440@59.951", position = { 1280, 0 }, scale = 1, transform = 2 })')
    H.eq(LAYOUT.lua_rule(validated[2]), 'tp.monitor({ output = "DP-2", disabled = true })')
  end)
end)

T("reconcile restoration layout drops disconnected and keeps one enabled", function()
  local before = LAYOUT.validate_layout(sample_obj({
    { name = "DP-2", enabled = false, width = 0, height = 0, refreshRate = 0, x = 0, y = 720, scale = 1.5, transform = 0 },
    { name = "DP-1", enabled = true, width = 2560, height = 1440, refreshRate = 59.951, x = 1280, y = 0, scale = 1, transform = 0 },
  }))
  local current_remaining = LAYOUT.validate_layout(sample_obj({
    { name = "DP-2", enabled = true, width = 1280, height = 720, refreshRate = 60, x = 0, y = 0, scale = 1, transform = 0 },
  }))
  local reconciled = LAYOUT.reconcile_restoration_layout(before, current_remaining)
  H.eq(#reconciled, 1)
  H.eq(reconciled[1].name, "DP-2")
  H.eq(reconciled[1].enabled, true)
  H.eq({ reconciled[1].width, reconciled[1].height }, { 1280, 720 })
end)

local function state_obj(token, before, proposed)
  return LAYOUT.obj({ token = token, before = before, proposed = proposed, deadline = 0 })
end

T("keep rejects disconnect without writing config and restores surviving", function()
  local before = LAYOUT.validate_layout(sample_obj({ SAMPLE[1], SAMPLE[2] }))
  local proposed = copy_layout(before)
  for _, d in ipairs(proposed) do d.x = d.x + 20 end
  local surviving = { copy_layout(proposed)[1] }
  local expected_restore = { copy_layout(before)[1] }
  local persisted, applied, cleared = 0, {}, 0
  local restore = stub_all({
    with_transaction = tx1(),
    read_json_at = function() return state_obj("tok-disc", before, proposed) end,
    live_actions = function() return true end,
    capture_layout = queue({ surviving, expected_restore }),
    persist_layout = function() persisted = persisted + 1 end,
    apply_layout = function(l) applied[#applied + 1] = l end,
    clear_state = function() cleared = cleared + 1 end,
  })
  local ok, err = pcall(function() LAYOUT.keep("tok-disc") end)
  restore()
  H.eq(ok, false); H.contains(tostring(err), "connected outputs changed")
  H.eq(persisted, 0)
  H.eq(applied, { expected_restore })
  H.eq(cleared, 1)
end)

T("keep restores live layout when persist fails", function()
  local before = LAYOUT.validate_layout(sample_obj({ SAMPLE[1], SAMPLE[2] }))
  local proposed = copy_layout(before)
  for _, d in ipairs(proposed) do d.x = d.x + 20 end
  local applied, cleared = {}, 0
  local restore = stub_all({
    with_transaction = tx1(),
    read_json_at = function() return state_obj("tok-pfail", before, proposed) end,
    live_actions = function() return true end,
    capture_layout = queue({ proposed, before }),
    persist_layout = function() error("missing block", 0) end,
    apply_layout = function(l) applied[#applied + 1] = l end,
    clear_state = function() cleared = cleared + 1 end,
  })
  local ok, err = pcall(function() LAYOUT.keep("tok-pfail") end)
  restore()
  H.eq(ok, false); H.contains(tostring(err), "restored previous layout")
  H.eq(applied, { before })
  H.eq(cleared, 1)
end)

T("keep reload failure restores config and live layout or preserves state", function()
  local before = LAYOUT.validate_layout(sample_obj({ SAMPLE[1], SAMPLE[2] }))
  local proposed = copy_layout(before)
  for _, d in ipairs(proposed) do d.x = d.x + 20 end
  local state = state_obj("tok-rfail", before, proposed)
  local target = "/tmp/monitors.lua"
  -- Verified live rollback clears transaction state.
  local restored_file, applied, cleared, cmd_calls = {}, {}, 0, {}
  local restore = stub_all({
    with_transaction = tx1(),
    read_json_at = function() return state end,
    live_actions = function() return true end,
    capture_layout = queue({ proposed, before }),
    persist_layout = function() return target, "old", 384, "/tmp/b.lua" end,
    reload_and_verify = function() error("bad lua", 0) end,
    atomic_restore = function(t, data, mode) restored_file = { t, data, mode } end,
    command_text = function(op) cmd_calls[#cmd_calls + 1] = op; return "" end,
    apply_layout = function(l) applied[#applied + 1] = l end,
    clear_state = function() cleared = cleared + 1 end,
  })
  local ok, err = pcall(function() LAYOUT.keep("tok-rfail") end)
  restore()
  H.eq(ok, false); H.contains(tostring(err), "save verification failed")
  H.eq(restored_file, { target, "old", 384 })
  H.eq(cmd_calls, { "reload" })
  H.eq(applied, { before })
  H.eq(cleared, 1)
  -- Failed live rollback preserves transaction state.
  cleared = 0
  local restore2 = stub_all({
    with_transaction = tx1(),
    read_json_at = function() return state end,
    live_actions = function() return true end,
    capture_layout = function() return proposed end,
    persist_layout = function() return target, "old", 384, "/tmp/b.lua" end,
    reload_and_verify = function() error("bad lua", 0) end,
    atomic_restore = function() end,
    command_text = function() return "" end,
    apply_layout = function() error("ipc down", 0) end,
    clear_state = function() cleared = cleared + 1 end,
  })
  local ok2, err2 = pcall(function() LAYOUT.keep("tok-rfail") end)
  restore2()
  H.eq(ok2, false); H.contains(tostring(err2), "recovery state preserved")
  H.eq(cleared, 0)
end)

return T
