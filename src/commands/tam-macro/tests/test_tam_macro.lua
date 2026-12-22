-- Lua port of test_tam_macro.py. Run: tam-moon tests/vendor/tam_test/run.lua <this file>
-- Or directly: tam-moon test_tam_macro.lua (prints PASS/FAIL via tam_test main).
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")

local function realpath(p)
  local r = P.run({ "realpath", p })
  return (r.stdout:gsub("\n+$", ""))
end
local CMD = realpath(here .. "/../tam-macro")
local M = dofile(CMD)

local function base_env(dir)
  local env = {}
  local r = P.run({ "env", "-0" })
  for entry in r.stdout:gmatch("([^%z]+)%z") do
    local k, v = entry:match("^([^=]+)=(.*)$")
    if k then env[k] = v end
  end
  env.TAM_PANE_SOCKET = nil
  env.HYPRLAND_INSTANCE_SIGNATURE = nil
  env.TAMLINUX_MACRO_ENTRY = nil
  env.TAMLINUX_MACROS_FILE = dir .. "/macros.json"
  env.TAMLINUX_HYPR_MACROS_FILE = dir .. "/macros.lua"
  env.TAMLINUX_PANE_MACROS_FILE = dir .. "/pane.lua"
  env.TAMLINUX_MACRO_SKIP_RELOAD = "1"
  env.XDG_RUNTIME_DIR = dir
  return env
end
local function read(p) return P.read(p) end
local function write(p, s) P.write(p, s) end
local function run_cmd(env, ...)
  local argv = { CMD }
  for i = 1, select("#", ...) do argv[#argv + 1] = select(i, ...) end
  return P.run(argv, { env = env, clear_env = true, timeout = 10 })
end
local S = T.suite("tam-macro")

S.test("startup sync regenerates only pane bindings", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", M.json.encode({ M.json.array({ { key = "m", text = "hello", description = "Greeting" } })[1] }))
    -- write explicit JSON instead (array marking above is awkward)
    write(dir .. "/macros.json", '[{"key":"m","text":"hello","description":"Greeting"}]')
    write(dir .. "/macros.lua", "existing Hyprland bindings")
    local r = run_cmd(env, "sync", "--pane-only")
    T.eq(r.code, 0, r.stderr)
    T.contains(read(dir .. "/pane.lua"), "Meta+Alt+m")
    T.contains(read(dir .. "/pane.lua"), ", true)")
    T.eq(read(dir .. "/macros.lua"), "existing Hyprland bindings")
  end)
end)

S.test("version", function()
  T.with_tempdir(function(dir)
    local r = run_cmd(base_env(dir), "--version")
    T.eq(r.code, 0)
    T.contains(r.stdout, "tam-macro 0.5.1")
  end)
end)

S.test("config directory uses xdg then home then account home", function()
  local orig_getenv = os.getenv
  local fake = {}
  T.with_patch(M._deps, "pwd_home", function() return "/home/example" end, function()
    T.with_patch(os, "getenv", function(k) return fake[k] end, function()
      fake = {}
      T.eq(M.get_config_dir(), "/home/example/.config/tamlinux")
      fake.HOME = ""
      T.eq(M.get_config_dir(), "/home/example/.config/tamlinux")
      fake.HOME = "/home/another"
      T.eq(M.get_config_dir(), "/home/another/.config/tamlinux")
      fake.XDG_CONFIG_HOME = "/tmp/example-config"
      T.eq(M.get_config_dir(), "/tmp/example-config/tamlinux")
    end)
  end)
  T.eq(os.getenv, orig_getenv)
end)

S.test("add and list macro", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    local r = run_cmd(env, "list")
    T.eq(r.code, 0); T.contains(r.stdout, "No macros configured")
    r = run_cmd(env, "add", "M", "Hello world!", "--desc", "Greeting")
    T.eq(r.code, 0, r.stderr)
    r = run_cmd(env, "list")
    T.eq(r.code, 0); T.contains(r.stdout, 'Meta + Alt + M (Greeting): "Hello world!"')
    r = run_cmd(env, "list", "--json")
    T.eq(r.code, 0)
    local data = M.json.loads(r.stdout)
    T.eq(#data, 1); T.eq(data[1].key, "M"); T.eq(data[1].description, "Greeting"); T.eq(data[1].text, "Hello world!")
    local lua = read(dir .. "/macros.lua")
    T.contains(lua, 'hl.bind("META + ALT + m",')
    T.contains(lua, 'description = "Macro: Greeting"')
  end)
end)

S.test("update existing macro", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "M", "First version", "--desc", "Initial")
    local r = run_cmd(env, "add", "m", "Second version", "--desc", "Updated")
    T.eq(r.code, 0, r.stderr)
    local data = M.json.loads(run_cmd(env, "list", "--json").stdout)
    T.eq(#data, 1); T.eq(data[1].key, "M"); T.eq(data[1].description, "Updated"); T.eq(data[1].text, "Second version")
  end)
end)

S.test("remove macro", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "A", "Alpha"); run_cmd(env, "add", "B", "Beta")
    T.eq(run_cmd(env, "remove", "A").code, 0)
    local data = M.json.loads(run_cmd(env, "list", "--json").stdout)
    T.eq(#data, 1); T.eq(data[1].key, "B")
    local lua = read(dir .. "/macros.lua")
    T.not_contains(lua, 'hl.bind("META + ALT + a"')
    T.contains(lua, 'hl.unbind("SUPER + ALT + a")')
    T.contains(lua, 'hl.bind("META + ALT + b"')
  end)
end)

S.test("remove nonexistent fails", function()
  T.with_tempdir(function(dir)
    local r = run_cmd(base_env(dir), "remove", "Z")
    T.neq(r.code, 0)
    T.contains(r.stderr, "no macro found for key 'Z'")
  end)
end)

S.test("sync command", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", '[{"key":"T","description":"Test","text":"Test sync"}]')
    local r = run_cmd(env, "sync")
    T.eq(r.code, 0, r.stderr)
    T.contains(read(dir .. "/macros.lua"), 'hl.bind("META + ALT + t"')
  end)
end)

S.test("generated binding preserves packaged wrapper path", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", '[{"key":"T","text":"test"}]')
    env.TAMLINUX_MACRO_ENTRY = "/home/example/.local/bin/tam-macro"
    local r = run_cmd(env, "sync")
    T.eq(r.code, 0, r.stderr)
    T.contains(read(dir .. "/macros.lua"), "/home/example/.local/bin/tam-macro run t")
  end)
end)

S.test("generated binding preserves symlinked entry path", function()
  T.with_tempdir(function(dir)
    write(dir .. "/macros.json", '[{"key":"T","text":"test"}]')
    local env = base_env(dir)
    local version_bin = dir .. "/versions/abc123/bin"
    P.run({ "mkdir", "-p", version_bin })
    P.run({ "ln", "-s", CMD, version_bin .. "/tam-macro" })
    P.run({ "ln", "-s", dir .. "/versions/abc123/bin", dir .. "/tamlinux" })
    local stable_cmd = dir .. "/tamlinux/tam-macro"
    local r = P.run({ stable_cmd, "sync" }, { env = env, clear_env = true, timeout = 10 })
    T.eq(r.code, 0, r.stderr)
    local content = read(dir .. "/macros.lua")
    T.contains(content, stable_cmd .. " run t")
    T.not_contains(content, "versions/abc123")
  end)
end)

S.test("sync maps punctuation to xkb keysyms", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", '[{"key":"/","description":"Exit command","text":"/exit"},{"key":".","description":"Dot","text":"..."}]')
    T.eq(run_cmd(env, "sync").code, 0)
    local c = read(dir .. "/macros.lua")
    T.contains(c, 'hl.bind("META + ALT + slash"')
    T.contains(c, "run slash")
    T.contains(c, 'hl.bind("META + ALT + period"')
    T.not_contains(c, "META + ALT + /")
    T.not_contains(c, "META + ALT + .")
  end)
end)

S.test("generated lua has no blocking calls", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", '[{"key":"C","description":"Continue","text":"continue"}]')
    T.eq(run_cmd(env, "sync").code, 0)
    local c = read(dir .. "/macros.lua")
    T.not_contains(c, "io.popen"); T.not_contains(c, "os.execute")
    T.not_contains(c, ":close()"); T.not_contains(c, ":read()")
    T.contains(c, "{ release = true,")
  end)
end)

S.test("active window is terminal", function()
  local stdout = ""
  T.with_patch(M._deps, "run", function(argv, opts) return { code = 0, stdout = stdout, stderr = "" } end, function()
  T.with_patch(M, "using_tam_pane", function() return false end, function()
    stdout = '{"tags":["default-opacity*","terminal*"],"class":"other"}'
    T.eq(M.active_window_is_terminal(), true)
    for _, cls in ipairs({ "Foot", "tam-last" }) do
      stdout = M.json.encode({ tags = M.json.array({}), class = cls })
      T.eq(M.active_window_is_terminal(), true)
    end
    stdout = '{"tags":[],"class":"cursor"}'
    T.eq(M.active_window_is_terminal(), false)
  end)
  end)
end)

S.test("named and symbol keys share identity", function()
  local pairs_list = {
    { "/", "SLASH" }, { "backspace", "BACKSPACE" }, { "'", "APOSTROPHE" },
    { "\\", "BACKSLASH" }, { ";", "SEMICOLON" }, { " ", "SPACE" },
    { "PageUp", "PRIOR" }, { "KP_Enter", "KP_ENTER" }, { "F24", "F24" },
    { "code:38", "CODE:38" }, { "XF86AudioMute", "XF86AUDIOMUTE" },
  }
  for _, p in ipairs(pairs_list) do
    T.eq(M.key_identity(p[1]), p[2])
    T.eq(M.key_identity(p[2]), p[2])
  end
  for _, bad in ipairs({ "$(touch /tmp/bad)", "BOGUS", "Super_L", "code:0", "code:999" }) do
    T.raises(function() M.key_identity(bad) end)
  end
end)

S.test("alias update and corrupt file preserved", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    T.eq(run_cmd(env, "add", "/", "first").code, 0)
    T.eq(run_cmd(env, "add", "slash", "second").code, 0)
    T.eq(#M.json.loads(read(dir .. "/macros.json")), 1)
    write(dir .. "/macros.json", "invalid JSON")
    T.neq(run_cmd(env, "add", "B", "text").code, 0)
    T.eq(read(dir .. "/macros.json"), "invalid JSON")
  end)
end)

local function replace_cmd(env, macros_json, expected_json)
  local payload = '{"macros":' .. macros_json .. ',"expected":' .. expected_json .. '}'
  return P.run({ CMD, "replace" }, { env = env, clear_env = true, stdin = payload, timeout = 10 })
end

S.test("replace renames and rejects stale or duplicate data", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    local old = '[{"key":"/","text":"hello","description":""}]'
    T.eq(replace_cmd(env, old, "[]").code, 0)
    local new = '[{"key":"Backspace","text":"bye","description":""}]'
    T.eq(replace_cmd(env, new, old).code, 0)
    T.eq(M.json.loads(read(dir .. "/macros.json"))[1].key, "BACKSPACE")
    T.contains(read(dir .. "/macros.lua"), 'hl.unbind("SUPER + ALT + slash")')
    T.not_contains(read(dir .. "/macros.lua"), 'hl.bind("META + ALT + slash"')
    local before = read(dir .. "/macros.json")
    T.neq(replace_cmd(env, old, old).code, 0)
    T.neq(replace_cmd(env, '[{"key":"/","text":"hello","description":""},{"key":"SLASH","text":"duplicate"}]', new).code, 0)
    T.eq(read(dir .. "/macros.json"), before)
  end)
end)

S.test("generated lua executes and quotes data", function()
  T.with_tempdir(function(dir)
    local raw = M.json.array({})
    for _, k in ipairs({ "/", "Backspace", "'", '"', ";", "\\", "`", "$", "(", "+", "code:38" }) do
      raw[#raw + 1] = { key = k, text = "arbitrary text", description = "quote \" newline\nbackslash \\ café" }
    end
    local macros = M.validate_macros(raw)
    local lua = M.generated_lua(macros)
    local harness = "local bindings = {}\nlocal dispatched = nil\nhl = { get_active_window = function() return {address='0x1'} end, is_key_down = function() return false end, exec_cmd = function(c) dispatched = c end, unbind = function(k) bindings[k] = nil end, bind = function(k,c,o) bindings[k] = {c,o} end }\n"
    local checks = {}
    for _, m in ipairs(macros) do
      local key = M.to_xkb_keysym(m.key)
      local command = M.shlex_join({ CMD, "run", key }) .. " --target 0x1"
      checks[#checks + 1] = "bindings[" .. M.lua_string("META + ALT + " .. key) .. "][1]()"
      checks[#checks + 1] = "assert(dispatched == " .. M.lua_string(command) .. ")"
      checks[#checks + 1] = "assert(bindings[" .. M.lua_string("META + ALT + " .. key) .. "][2].description == " .. M.lua_string("Macro: " .. m.description) .. ")"
    end
    write(dir .. "/harness.lua", harness .. lua .. table.concat(checks, "\n"))
    local r = P.run({ os.getenv("LUA") or "lua", dir .. "/harness.lua" }, { timeout = 10 })
    T.eq(r.code, 0, r.stderr)
  end)
end)

S.test("binding waits for modifiers and cancels on focus change", function()
  T.with_tempdir(function(dir)
    local lua = M.generated_lua({ { key = "BACKSPACE", text = "hi", description = "" } })
    local harness = [[local callback, timer
local held, address, sent, notices = true, '0x1', 0, 0
hl = {
  get_active_window = function() return {address=address} end,
  is_key_down = function() return held end,
  exec_cmd = function(c) if c:match('^notify%-send ') then notices=notices+1 else sent=sent+1 end end,
  timer = function(f, opts) assert(opts.timeout == 20); timer=f end,
  unbind = function() end,
  bind = function(k, f, opts) callback=f end
}
]]
    local checks = [[
callback(); assert(sent == 0 and timer ~= nil)
held=false; timer(); assert(sent == 1)
held=true; callback(); address='0x2'; held=false; timer(); assert(sent == 1 and notices == 1)
address='0x1'; held=true; callback(); for i=1,99 do timer() end
assert(sent == 1 and notices == 2)
]]
    write(dir .. "/harness.lua", harness .. lua .. checks)
    local r = P.run({ os.getenv("LUA") or "lua", dir .. "/harness.lua" }, { timeout = 10 })
    T.eq(r.code, 0, r.stderr)
  end)
end)

local function with_env_vars(map, fn)
  local saved = {}
  for k, v in pairs(map) do saved[k] = { had = os.getenv(k) ~= nil, val = os.getenv(k) }; end
  -- os.getenv is read-only from Lua; instead M functions read env via os.getenv,
  -- so patch it.
  local fake = {}
  for k in pairs(map) do fake[k] = map[k] end
  fake.TAM_PANE_SOCKET = nil; fake.HYPRLAND_INSTANCE_SIGNATURE = nil
  local orig = os.getenv
  return T.with_patch(os, "getenv", function(k)
    if k == "TAM_PANE_SOCKET" or k == "HYPRLAND_INSTANCE_SIGNATURE" then return nil end
    if fake[k] ~= nil then return fake[k] end
    return orig(k)
  end, fn)
end

S.test("failed reload restores both files", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "A", "old")
    local before = { read(dir .. "/macros.json"), read(dir .. "/macros.lua") }
    with_env_vars({ TAMLINUX_MACROS_FILE = dir .. "/macros.json", TAMLINUX_HYPR_MACROS_FILE = dir .. "/macros.lua", TAMLINUX_PANE_MACROS_FILE = dir .. "/pane.lua", TAMLINUX_MACRO_SKIP_RELOAD = "1" }, function()
      T.with_patch(M._deps, "reload_config", function() error({ __tam_error = true, msg = "reload failed" }, 0) end, function()
        local ok, err = pcall(function() M.commit_macros({ { key = "B", text = "new" } }) end)
        T.eq(ok, false)
        T.contains((type(err) == "table" and err.msg) or tostring(err), "reload failed")
      end)
    end)
    T.eq(read(dir .. "/macros.json"), before[1])
    T.eq(read(dir .. "/macros.lua"), before[2])
  end)
end)

S.test("restore failure still restores other file and reports recovery", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "A", "old")
    local old_json = read(dir .. "/macros.json")
    local hypr_file = dir .. "/macros.lua"
    local writes = {}
    local orig_write = M._deps.atomic_write
    local counting = function(path, content)
      writes[#writes + 1] = path
      local n = 0
      for _, p in ipairs(writes) do if p == path then n = n + 1 end end
      if path == hypr_file and n == 2 then error({ __tam_error = true, msg = "restore denied" }, 0) end
      return orig_write(path, content)
    end
    with_env_vars({ TAMLINUX_MACROS_FILE = dir .. "/macros.json", TAMLINUX_HYPR_MACROS_FILE = dir .. "/macros.lua", TAMLINUX_PANE_MACROS_FILE = dir .. "/pane.lua", TAMLINUX_MACRO_SKIP_RELOAD = "1" }, function()
      T.with_patch(M._deps, "atomic_write", counting, function()
        T.with_patch(M._deps, "reload_config", function() error({ __tam_error = true, msg = "reload failed" }, 0) end, function()
          local ok, err = pcall(function() M.commit_macros({ { key = "B", text = "new" } }) end)
          T.eq(ok, false)
          local msg = (type(err) == "table" and err.msg) or tostring(err)
          T.contains(msg, "recovery failed")
          T.contains(msg, "restore denied")
          T.contains(msg, "reload failed")
        end)
      end)
    end)
    T.eq(read(dir .. "/macros.json"), old_json)
  end)
end)

S.test("failed key release is reported after dispatch failure", function()
  T.with_tempdir(function(dir)
    with_env_vars({ XDG_RUNTIME_DIR = dir, TAMLINUX_MACRO_SKIP_RELOAD = "1" }, function()
      local fake = function(cmd, opts)
        if cmd[1] == "hyprctl" and cmd[2] == "activewindow" then
          return { code = 0, stdout = '{"address":"0x1","class":"editor"}', stderr = "" }
        end
        if cmd[1] == "hyprctl" and cmd[2] == "dispatch" then
          error({ __tam_error = true, msg = "timed out after 5 seconds" }, 0)
        end
        return { code = 0, stdout = "ok", stderr = "" }
      end
      T.with_patch(M._deps, "run", fake, function()
        T.with_patch(M._deps, "sleep", function() end, function()
          local ok, err = pcall(function() M.inject_text("private text", "0x1") end)
          T.eq(ok, false)
          T.contains((type(err) == "table" and err.msg) or tostring(err), "key release also failed")
        end)
      end)
    end)
  end)
end)

local function injection(dir, o)
  o = o or {}
  local calls, probes = {}, {}
  local fake = function(cmd, opts)
    calls[#calls + 1] = { cmd = cmd, opts = opts }
    if cmd[1] == "hyprctl" and cmd[2] == "activewindow" then
      probes[#probes + 1] = true
      local address = (o.focus_change and #probes > 1) and "0x2" or "0x1"
      local cls = o.terminal and "foot" or "editor"
      return { code = 0, stdout = '{"address":"' .. address .. '","class":"' .. cls .. '"}', stderr = "" }
    end
    if cmd[1] == "tam-copy" and o.clipboard_error then
      error({ __tam_error = true, msg = "Command 'tam-copy' returned non-zero exit status 1." }, 0)
    end
    if o.down_error and cmd[1] == "hyprctl" and cmd[2] == "dispatch" and cmd[3]:find('"down"', 1, true) then
      error({ __tam_error = true, msg = "timed out" }, 0)
    end
    return { code = 0, stdout = "ok\n", stderr = "" }
  end
  local err = nil
  with_env_vars({ XDG_RUNTIME_DIR = dir, TAMLINUX_MACRO_SKIP_RELOAD = "1" }, function()
    T.with_patch(M._deps, "run", fake, function()
      T.with_patch(M._deps, "sleep", function() end, function()
        local ok, e = pcall(function() M.inject_text("hello\n世界", o.expected_address) end)
        if not ok then err = e end
      end)
    end)
  end)
  return calls, err
end

S.test("inject gui and terminal balance keys and preserve text", function()
  T.with_tempdir(function(dir)
    for _, terminal in ipairs({ false, true }) do
      local calls, err = injection(dir, { terminal = terminal })
      T.eq(err, nil, err and ((type(err) == "table" and err.msg) or tostring(err)))
      local copied
      local dispatches = {}
      for _, c in ipairs(calls) do
        if c.cmd[1] == "tam-copy" then copied = c end
        if c.cmd[1] == "hyprctl" and c.cmd[2] == "dispatch" then dispatches[#dispatches + 1] = c.cmd[3] end
      end
      T.eq(copied.opts.stdin, "hello\n世界")
      T.eq(#dispatches, 2)
      T.contains(dispatches[1], '"down"'); T.contains(dispatches[2], '"up"')
      for _, d in ipairs(dispatches) do
        T.contains(d, '"address:0x1"')
        T.contains(d, terminal and '"CTRL SHIFT"' or '"CTRL"')
        T.contains(d, '"V"')
      end
    end
  end)
end)

S.test("focus change and clipboard failure do not paste", function()
  T.with_tempdir(function(dir)
    for _, o in ipairs({ { focus_change = true }, { clipboard_error = true }, { expected_address = "0x2" } }) do
      local calls, err = injection(dir, o)
      T.neq(err, nil)
      for _, c in ipairs(calls) do
        T.is_false(c.cmd[1] == "hyprctl" and c.cmd[2] == "dispatch")
      end
    end
  end)
end)

S.test("timeout still releases without retrying paste", function()
  T.with_tempdir(function(dir)
    local calls, err = injection(dir, { down_error = true })
    T.neq(err, nil)
    local dispatches = {}
    for _, c in ipairs(calls) do
      if c.cmd[1] == "hyprctl" and c.cmd[2] == "dispatch" then dispatches[#dispatches + 1] = c.cmd[3] end
      T.is_false(c.cmd[1] == "wtype")
    end
    T.eq(#dispatches, 2)
    T.contains(dispatches[#dispatches], '"up"')
  end)
end)

S.test("parallel operation is rejected", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    local result
    M.locked(dir .. "/macros.lock", function()
      result = run_cmd(env, "add", "M", "text")
    end)
    T.neq(result.code, 0)
    T.contains(result.stderr, "still running")
  end)
end)

return S
