-- Lua tests for tam-macro. Run: lua tests/vendor/tam_test/run.lua <this file>
-- Or directly: lua test_tam_macro.lua (prints PASS/FAIL via tam_test main).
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

local function make_failing_hyprctl(dir)
  local bin = dir .. "/no-hypr-bin"
  P.run({ "mkdir", "-p", bin })
  local stub = bin .. "/hyprctl"
  P.write(stub, "#!/bin/sh\necho 'hyprctl must not be called' >&2\nexit 99\n")
  P.run({ "chmod", "+x", stub })
  return bin
end

local function base_env(dir)
  local env = {}
  local r = P.run({ "env", "-0" })
  for entry in r.stdout:gmatch("([^%z]+)%z") do
    local k, v = entry:match("^([^=]+)=(.*)$")
    if k then env[k] = v end
  end
  env.PATH = make_failing_hyprctl(dir) .. ":" .. (env.PATH or "")
  env.TAM_PANE_SOCKET = nil
  env.WAYLAND_DISPLAY = nil
  env.TAMLINUX_MACRO_ENTRY = nil
  env.TAMLINUX_MACROS_FILE = dir .. "/macros.json"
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

S.test("startup sync --pane-only works offline without socket or hyprctl", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    env.TAMLINUX_MACRO_SKIP_RELOAD = nil
    write(dir .. "/macros.json", '[{"key":"m","text":"hello","description":"Greeting"}]')
    local r = run_cmd(env, "sync", "--pane-only")
    T.eq(r.code, 0, r.stderr)
    T.contains(read(dir .. "/pane.lua"), "Meta+Alt+m")
    T.contains(read(dir .. "/pane.lua"), ", true)")
    local f = io.open(dir .. "/hypr/macros.lua", "rb")
    T.eq(f, nil)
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
    env.TAMLINUX_MACRO_SKIP_RELOAD = nil
    r = run_cmd(env, "list")
    T.eq(r.code, 0); T.contains(r.stdout, 'Meta + Alt + M (Greeting): "Hello world!"')
    r = run_cmd(env, "list", "--json")
    T.eq(r.code, 0)
    local data = M.json.loads(r.stdout)
    T.eq(#data, 1); T.eq(data[1].key, "M"); T.eq(data[1].description, "Greeting"); T.eq(data[1].text, "Hello world!")
    local lua = read(dir .. "/pane.lua")
    T.contains(lua, 'tp.bind("Meta+Alt+m",')
    T.contains(lua, 'desc = "Macro: Greeting"')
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
    local lua = read(dir .. "/pane.lua")
    T.not_contains(lua, 'tp.bind("Meta+Alt+a"')
    T.contains(lua, 'tp.bind("Meta+Alt+b"')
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
    T.contains(read(dir .. "/pane.lua"), 'tp.bind("Meta+Alt+t"')
  end)
end)

S.test("generated binding preserves packaged wrapper path", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", '[{"key":"T","text":"test"}]')
    env.TAMLINUX_MACRO_ENTRY = "/home/example/.local/bin/tam-macro"
    local r = run_cmd(env, "sync")
    T.eq(r.code, 0, r.stderr)
    T.contains(read(dir .. "/pane.lua"), "/home/example/.local/bin/tam-macro run t")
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
    local content = read(dir .. "/pane.lua")
    T.contains(content, stable_cmd .. " run t")
    T.not_contains(content, "versions/abc123")
  end)
end)

S.test("sync maps punctuation to xkb keysyms", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", '[{"key":"/","description":"Exit command","text":"/exit"},{"key":".","description":"Dot","text":"..."}]')
    T.eq(run_cmd(env, "sync").code, 0)
    local c = read(dir .. "/pane.lua")
    T.contains(c, 'tp.bind("Meta+Alt+slash"')
    T.contains(c, "run slash")
    T.contains(c, 'tp.bind("Meta+Alt+period"')
    T.not_contains(c, "Meta+Alt+/")
    T.not_contains(c, "Meta+Alt+.")
  end)
end)

S.test("generated pane lua is byte-identical", function()
  local orig_getenv = os.getenv
  T.with_patch(os, "getenv", function(k)
    if k == "TAMLINUX_MACRO_ENTRY" then return "/usr/bin/tam-macro" end
    return orig_getenv(k)
  end, function()
    local macros = M.validate_macros({
      { key = "m", text = "hello", description = "Greeting" },
      { key = "/", text = "/exit", description = 'Quote " and \\' },
      { key = "code:38", text = "a", description = "" },
    })
    local expected = table.concat({
      "-- Generated by tam-macro for tam-pane. Meta+Alt assignments take precedence.",
      'tp.bind("Meta+Alt+m", tp.dsp.spawn("/usr/bin/tam-macro run m", true), { release = true, desc = "Macro: Greeting" })',
      'tp.bind("Meta+Alt+slash", tp.dsp.spawn("/usr/bin/tam-macro run slash", true), { release = true, desc = "Macro: Quote \\" and \\\\" })',
      'tp.bind("Meta+Alt+code:38", tp.dsp.spawn("/usr/bin/tam-macro run code:38", true), { release = true, desc = "Macro: CODE:38" })',
    }, "\n") .. "\n"
    T.eq(M.generated_pane_lua(macros), expected)
  end)
end)

S.test("generated lua has no blocking calls", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    write(dir .. "/macros.json", '[{"key":"C","description":"Continue","text":"continue"}]')
    T.eq(run_cmd(env, "sync").code, 0)
    local c = read(dir .. "/pane.lua")
    T.not_contains(c, "io.popen"); T.not_contains(c, "os.execute")
    T.not_contains(c, ":close()"); T.not_contains(c, ":read()")
    T.contains(c, "{ release = true,")
  end)
end)

S.test("active window is terminal", function()
  local stdout = ""
  T.with_patch(M._deps, "run", function(argv, opts)
    T.eq(argv[1], "tam-pane")
    T.eq(argv[2], "msg")
    T.eq(argv[3], "focused")
    return { code = 0, stdout = stdout, stderr = "" }
  end, function()
    for _, cls in ipairs({ "Foot", "tam-last" }) do
      stdout = "window\tid=0x1\tapp_id=" .. cls .. "\ttitle=Shell\n"
      T.eq(M.active_window_is_terminal(), true)
    end
    stdout = "window\tid=0x1\tapp_id=cursor\ttitle=Editor\n"
    T.eq(M.active_window_is_terminal(), false)
  end)
  T.eq(M.window_is_terminal({ tags = { "default-opacity*", "terminal*" }, class = "other" }), true)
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
    T.contains(read(dir .. "/pane.lua"), 'tp.bind("Meta+Alt+BackSpace"')
    T.not_contains(read(dir .. "/pane.lua"), 'tp.bind("Meta+Alt+slash"')
    local before = read(dir .. "/macros.json")
    T.neq(replace_cmd(env, old, old).code, 0)
    T.neq(replace_cmd(env, '[{"key":"/","text":"hello","description":""},{"key":"SLASH","text":"duplicate"}]', new).code, 0)
    T.eq(read(dir .. "/macros.json"), before)
  end)
end)

S.test("generated pane lua executes and quotes data", function()
  T.with_tempdir(function(dir)
    local raw = M.json.array({})
    for _, k in ipairs({ "/", "Backspace", "'", '"', ";", "\\", "`", "$", "(", "+", "code:38" }) do
      raw[#raw + 1] = { key = k, text = "arbitrary text", description = "quote \" newline\nbackslash \\ café" }
    end
    local macros = M.validate_macros(raw)
    local lua = M.generated_pane_lua(macros)
    local harness = "local bindings = {}\ntp = { dsp = { spawn = function(c, s) return { cmd = c, shell = s } end }, bind = function(k, a, o) bindings[k] = { a, o } end }\n"
    local checks = {}
    for _, m in ipairs(macros) do
      local key = M.to_xkb_keysym(m.key)
      local command = M.shlex_join({ CMD, "run", key })
      checks[#checks + 1] = "local b = bindings[" .. M.lua_string("Meta+Alt+" .. key) .. "]"
      checks[#checks + 1] = "assert(b ~= nil)"
      checks[#checks + 1] = "assert(b[1].cmd == " .. M.lua_string(command) .. " and b[1].shell == true)"
      checks[#checks + 1] = "assert(b[2].release == true and b[2].desc == " .. M.lua_string("Macro: " .. m.description) .. ")"
    end
    write(dir .. "/harness.lua", harness .. lua .. table.concat(checks, "\n"))
    local r = P.run({ os.getenv("LUA") or "lua", dir .. "/harness.lua" }, { timeout = 10 })
    T.eq(r.code, 0, r.stderr)
  end)
end)

local function with_env_vars(map, fn)
  local fake = {}
  for k, v in pairs(map) do fake[k] = v end
  local orig = os.getenv
  return T.with_patch(os, "getenv", function(k)
    if k == "TAM_PANE_SOCKET" or k == "WAYLAND_DISPLAY" then return nil end
    if fake[k] ~= nil then return fake[k] end
    return orig(k)
  end, fn)
end

S.test("failed reload restores both files", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "A", "old")
    local before = { read(dir .. "/macros.json"), read(dir .. "/pane.lua") }
    with_env_vars({ TAMLINUX_MACROS_FILE = dir .. "/macros.json", TAMLINUX_PANE_MACROS_FILE = dir .. "/pane.lua", TAMLINUX_MACRO_SKIP_RELOAD = "1" }, function()
      T.with_patch(M._deps, "reload_config", function() error({ __tam_error = true, msg = "reload failed" }, 0) end, function()
        local ok, err = pcall(function() M.commit_macros({ { key = "B", text = "new" } }) end)
        T.eq(ok, false)
        T.contains((type(err) == "table" and err.msg) or tostring(err), "reload failed")
      end)
    end)
    T.eq(read(dir .. "/macros.json"), before[1])
    T.eq(read(dir .. "/pane.lua"), before[2])
  end)
end)

S.test("restore failure still restores other file and reports recovery", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "A", "old")
    local old_json = read(dir .. "/macros.json")
    local pane_file = dir .. "/pane.lua"
    local writes = {}
    local orig_write = M._deps.atomic_write
    local counting = function(path, content)
      writes[#writes + 1] = path
      local n = 0
      for _, p in ipairs(writes) do if p == path then n = n + 1 end end
      if path == pane_file and n == 2 then error({ __tam_error = true, msg = "restore denied" }, 0) end
      return orig_write(path, content)
    end
    with_env_vars({ TAMLINUX_MACROS_FILE = dir .. "/macros.json", TAMLINUX_PANE_MACROS_FILE = dir .. "/pane.lua", TAMLINUX_MACRO_SKIP_RELOAD = "1" }, function()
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

local function injection(dir, o)
  o = o or {}
  local calls, probes, notices = {}, {}, {}
  local text = o.text ~= nil and o.text or "hello\n世界"
  local fake = function(cmd, opts)
    calls[#calls + 1] = { cmd = cmd, opts = opts }
    if cmd[1] == "tam-pane" and cmd[2] == "msg" and cmd[3] == "focused" then
      probes[#probes + 1] = true
      local address = (o.focus_change and #probes > 1) and "0x2" or "0x1"
      local cls = o.terminal and "foot" or "editor"
      return { code = 0, stdout = "window\tid=" .. address .. "\tapp_id=" .. cls .. "\ttitle=App\n", stderr = "" }
    end
    if cmd[1] == "tam-pane" and cmd[2] == "msg" and cmd[3] == "insert-text" then
      if o.insert_result then return o.insert_result end
      local reply = o.insert_reply ~= nil and o.insert_reply or "inserted"
      return { code = 0, stdout = reply .. "\n", stderr = "" }
    end
    if cmd[1] == "tam-copy" and o.clipboard_error then
      error({ __tam_error = true, msg = "Command 'tam-copy' returned non-zero exit status 1." }, 0)
    end
    if o.dispatch_error and cmd[1] == "tam-pane" and cmd[2] == "msg" and cmd[3] == "dispatch" then
      return { code = 1, stdout = "", stderr = "tam-pane msg: dispatch failed\n" }
    end
    return { code = 0, stdout = "ok\n", stderr = "" }
  end
  local err = nil
  with_env_vars({ XDG_RUNTIME_DIR = dir, TAMLINUX_MACRO_SKIP_RELOAD = "1" }, function()
    T.with_patch(M._deps, "run", fake, function()
      T.with_patch(M._deps, "sleep", function() end, function()
        T.with_patch(M._deps, "notice", function(msg) notices[#notices + 1] = msg end, function()
          local ok, e = pcall(function() M.inject_text(text, o.expected_address) end)
          if not ok then err = e end
        end)
      end)
    end)
  end)
  return calls, err, notices
end

local function err_text(e)
  return (type(e) == "table" and e.msg) or tostring(e)
end

local function count_calls(calls)
  local inserted, copied, dispatched = {}, {}, {}
  for _, c in ipairs(calls) do
    if c.cmd[1] == "tam-pane" and c.cmd[2] == "msg" and c.cmd[3] == "insert-text" then
      inserted[#inserted + 1] = c
    elseif c.cmd[1] == "tam-copy" then
      copied[#copied + 1] = c
    elseif c.cmd[1] == "tam-pane" and c.cmd[2] == "msg" and c.cmd[3] == "dispatch" then
      dispatched[#dispatched + 1] = c
    end
  end
  return inserted, copied, dispatched
end

S.test("insert-text inserted leaves clipboard unchanged", function()
  T.with_tempdir(function(dir)
    local text = "hello\n世界"
    local calls, err, notices = injection(dir, { insert_reply = "inserted", text = text })
    T.eq(err, nil, err and err_text(err))
    local inserted, copied, dispatched = count_calls(calls)
    T.eq(#inserted, 1)
    T.eq(inserted[1].cmd[4], "0x1")
    T.eq(inserted[1].cmd[5], tostring(#text))
    T.eq(inserted[1].opts.stdin, text)
    T.eq(#copied, 0)
    T.eq(#dispatched, 0)
    T.eq(#notices, 0)
  end)
end)

S.test("no-editor falls back to guarded copy and paste and reports clipboard replacement", function()
  T.with_tempdir(function(dir)
    for _, terminal in ipairs({ false, true }) do
      local calls, err, notices = injection(dir, { insert_reply = "no-editor", terminal = terminal })
      T.eq(err, nil, err and err_text(err))
      local inserted, copied, dispatched = count_calls(calls)
      T.eq(#inserted, 1)
      T.eq(#copied, 1)
      T.eq(copied[1].opts.stdin, "hello\n世界")
      T.eq(#dispatched, 1)
      T.eq(dispatched[1].cmd[4], "send_key_if_focused")
      T.eq(dispatched[1].cmd[5], "0x1")
      T.eq(dispatched[1].cmd[6], terminal and "Ctrl+Shift+v" or "Ctrl+v")
      T.eq(#notices, 1)
      T.contains(notices[1]:lower(), "replaced clipboard")
    end
  end)
end)

S.test("terminal-multiline falls back to guarded terminal paste and reports clipboard replacement", function()
  T.with_tempdir(function(dir)
    local calls, err, notices = injection(dir, { insert_reply = "terminal-multiline", terminal = true })
    T.eq(err, nil, err and err_text(err))
    local inserted, copied, dispatched = count_calls(calls)
    T.eq(#inserted, 1)
    T.eq(#copied, 1)
    T.eq(copied[1].opts.stdin, "hello\n世界")
    T.eq(#dispatched, 1)
    T.eq(dispatched[1].cmd[6], "Ctrl+Shift+v")
    T.eq(#notices, 1)
    T.contains(notices[1]:lower(), "replaced clipboard")
  end)
end)

S.test("older tam-pane without insert-text uses guarded copy and paste", function()
  T.with_tempdir(function(dir)
    local calls, err, notices = injection(dir, {
      insert_result = { code = 1, stdout = "", stderr = "tam-pane msg: unknown command\n" },
    })
    T.eq(err, nil, err and err_text(err))
    local inserted, copied, dispatched = count_calls(calls)
    T.eq(#inserted, 1)
    T.eq(#copied, 1)
    T.eq(#dispatched, 1)
    T.eq(dispatched[1].cmd[6], "Ctrl+v")
    T.eq(#notices, 1)
    T.contains(notices[1]:lower(), "replaced clipboard")
  end)
end)

S.test("non-fallback insert-text refusals stop with clear reason and never paste", function()
  T.with_tempdir(function(dir)
    local cases = {
      { reply = "sensitive", expect = "sensitive" },
      { reply = "focus-changed", expect = "focus changed" },
      { reply = "composing", expect = "compose" },
      { reply = "locked", expect = "locked" },
    }
    for _, tc in ipairs(cases) do
      local calls, err, notices = injection(dir, { insert_reply = tc.reply })
      T.neq(err, nil)
      T.contains(err_text(err):lower(), tc.expect)
      local inserted, copied, dispatched = count_calls(calls)
      T.eq(#inserted, 1)
      T.eq(#copied, 0)
      T.eq(#dispatched, 0)
      T.eq(#notices, 0)
    end
  end)
end)

S.test("uncertain insert-text results never paste", function()
  T.with_tempdir(function(dir)
    local uncertain = {
      { insert_result = { code = -9, stdout = "", stderr = "", timed_out = true }, expect = "timed out" },
      { insert_result = { code = 0, stdout = "", stderr = "" }, expect = "uncertain" },
      { insert_result = { code = 0, stdout = "maybe\n", stderr = "" }, expect = "uncertain" },
      { insert_result = { code = 0, stdout = "inserted\nextra\n", stderr = "" }, expect = "uncertain" },
      { insert_result = { code = 1, stdout = "", stderr = "tam-pane msg: empty reply from compositor\n" }, expect = "empty reply" },
      { insert_result = { code = 1, stdout = "", stderr = "tam-pane msg: invalid UTF-8\n" }, expect = "invalid utf-8" },
      { insert_result = { code = 2, stdout = "", stderr = "tam-pane msg: insert-text expects <0xID> [length]\n" }, expect = "insert-text expects" },
    }
    for _, tc in ipairs(uncertain) do
      local calls, err, notices = injection(dir, { insert_result = tc.insert_result })
      T.neq(err, nil)
      T.contains(err_text(err):lower(), tc.expect)
      local inserted, copied, dispatched = count_calls(calls)
      T.eq(#inserted, 1)
      T.eq(#copied, 0)
      T.eq(#dispatched, 0)
      T.eq(#notices, 0)
    end
  end)
end)

S.test("focus change and clipboard failure do not paste", function()
  T.with_tempdir(function(dir)
    for _, o in ipairs({
      { insert_reply = "no-editor", focus_change = true },
      { insert_reply = "no-editor", clipboard_error = true },
      { expected_address = "0x2" },
    }) do
      local calls, err, notices = injection(dir, o)
      T.neq(err, nil)
      local _, _, dispatched = count_calls(calls)
      T.eq(#dispatched, 0)
      T.eq(#notices, 0)
    end
  end)
end)

S.test("dispatch failure does not retry paste", function()
  T.with_tempdir(function(dir)
    local calls, err, notices = injection(dir, { insert_reply = "no-editor", dispatch_error = true })
    T.neq(err, nil)
    T.contains(err_text(err), "dispatch failed")
    local _, _, dispatched = count_calls(calls)
    for _, c in ipairs(calls) do
      T.is_false(c.cmd[1] == "wtype")
      T.is_false(c.cmd[1] == "hyprctl")
    end
    T.eq(#dispatched, 1)
    T.eq(#notices, 0)
  end)
end)

S.test("live commands without a session name the missing tam-pane socket", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    env.TAMLINUX_MACRO_SKIP_RELOAD = nil
    write(dir .. "/macros.json", '[{"key":"M","text":"hello","description":"Greeting"}]')

    local r_list = run_cmd(env, "list")
    T.eq(r_list.code, 0, r_list.stderr)
    T.contains(r_list.stdout, 'Meta + Alt + M (Greeting): "hello"')

    local r_sync_offline = run_cmd(env, "sync", "--pane-only")
    T.eq(r_sync_offline.code, 0, r_sync_offline.stderr)

    local r_sync = run_cmd(env, "sync")
    T.neq(r_sync.code, 0)
    T.contains(r_sync.stderr, "tam-pane")
    T.contains(r_sync.stderr:lower(), "socket")
    T.not_contains(r_sync.stderr, "hyprctl")

    local r_add = run_cmd(env, "add", "N", "next")
    T.neq(r_add.code, 0)
    T.contains(r_add.stderr, "tam-pane")
    T.contains(r_add.stderr:lower(), "socket")
    T.not_contains(r_add.stderr, "hyprctl")

    local r_remove = run_cmd(env, "remove", "M")
    T.neq(r_remove.code, 0)
    T.contains(r_remove.stderr, "tam-pane")
    T.contains(r_remove.stderr:lower(), "socket")
    T.not_contains(r_remove.stderr, "hyprctl")

    local r_replace = replace_cmd(env, '[{"key":"N","text":"next","description":""}]', '[{"key":"M","text":"hello","description":"Greeting"}]')
    T.neq(r_replace.code, 0)
    T.contains(r_replace.stderr, "tam-pane")
    T.contains(r_replace.stderr:lower(), "socket")
    T.not_contains(r_replace.stderr, "hyprctl")

    local r_run = run_cmd(env, "run", "M")
    T.neq(r_run.code, 0)
    T.contains(r_run.stderr, "tam-pane")
    T.contains(r_run.stderr:lower(), "socket")
    T.not_contains(r_run.stderr, "hyprctl")

    env.XDG_RUNTIME_DIR = nil
    local r_run_no_runtime = run_cmd(env, "run", "M")
    T.neq(r_run_no_runtime.code, 0)
    T.contains(r_run_no_runtime.stderr, "tam-pane")
    T.contains(r_run_no_runtime.stderr:lower(), "socket")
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
