-- Black-box CLI tests for tam-macro.
-- Run: lua tests/vendor/tam_test/run.lua tests/test_tam_macro.lua
-- Override binary with TAM_MACRO_BIN=/path/to/tam-macro.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. root .. "/tests/lua/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local H = require("harness")

local function realpath(p)
  local r = P.run({ "realpath", p })
  return (r.stdout:gsub("\n+$", ""))
end

local CMD = os.getenv("TAM_MACRO_BIN")
if not CMD or CMD == "" then
  CMD = realpath(here .. "/../build/tam-macro")
end
local LEGACY_LUA = os.getenv("TAM_MACRO_LEGACY_LUA") == "1"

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
  env.TAMLINUX_ACTIONS_FILE = dir .. "/actions"
  env.TAMLINUX_MACRO_SKIP_RELOAD = "1"
  env.XDG_RUNTIME_DIR = dir
  return env
end

local function read(p) return P.read(p) end
local function write(p, s) P.write(p, s) end
local function exists(p)
  local f = io.open(p, "rb")
  if f then f:close(); return true end
  return false
end

local function run_cmd(env, ...)
  local argv = { CMD }
  for i = 1, select("#", ...) do argv[#argv + 1] = select(i, ...) end
  return P.run(argv, { env = env, clear_env = true, timeout = 15 })
end

local function replace_cmd(env, macros_json, expected_json)
  local payload = '{"macros":' .. macros_json .. ',"expected":' .. expected_json .. '}'
  return P.run({ CMD, "replace" }, { env = env, clear_env = true, stdin = payload, timeout = 10 })
end

local function make_stubs(dir)
  local bin = dir .. "/stub-bin"
  P.run({ "mkdir", "-p", bin })

  local pane_stub = bin .. "/tam-pane"
  P.write(pane_stub, [==[#!/bin/sh
log="${STUB_LOG:-}"
if [ -n "$log" ]; then
  printf 'tam-pane' >> "$log"
  for a in "$@"; do printf '\t%s' "$a" >> "$log"; done
  printf '\n' >> "$log"
fi
if [ "$1" != "msg" ]; then
  echo "unexpected tam-pane invocation" >&2
  exit 2
fi
shift
sub="$1"
shift
case "$sub" in
  focused)
    cfile="${STUB_FOCUSED_COUNT:-}"
    n=1
    if [ -n "$cfile" ]; then
      if [ -f "$cfile" ]; then n=$(( $(cat "$cfile") + 1 )); fi
      printf '%s\n' "$n" > "$cfile"
    fi
    addr="0x1"
    if [ -n "${STUB_FOCUS_CHANGE:-}" ] && [ "$n" -gt 1 ]; then addr="0x2"; fi
    cls="${STUB_APP_ID:-editor}"
    printf 'window\tid=%s\tapp_id=%s\ttitle=App\n' "$addr" "$cls"
    exit 0
    ;;
  insert-text)
    if [ -n "${STUB_INSERT_STDIN_FILE:-}" ]; then
      cat > "$STUB_INSERT_STDIN_FILE"
    else
      cat >/dev/null
    fi
    if [ -n "${STUB_INSERT_SLEEP:-}" ]; then
      sleep "$STUB_INSERT_SLEEP"
    fi
    if [ -n "${STUB_INSERT_STDERR:-}" ]; then
      printf '%s\n' "$STUB_INSERT_STDERR" >&2
    fi
    if [ "${STUB_INSERT_STDOUT+set}" = "set" ]; then
      printf '%s' "$STUB_INSERT_STDOUT"
    else
      printf '%s\n' "${STUB_INSERT_REPLY:-inserted}"
    fi
    exit "${STUB_INSERT_CODE:-0}"
    ;;
  dispatch)
    if [ -n "${STUB_DISPATCH_FAIL:-}" ]; then
      echo "tam-pane msg: dispatch failed" >&2
      exit 1
    fi
    echo "ok"
    exit 0
    ;;
  reload)
    if [ -n "${STUB_RELOAD_FAIL:-}" ]; then
      echo "reload failed" >&2
      exit 1
    fi
    exit 0
    ;;
  actions)
    if [ -n "${STUB_ACTIONS_STDERR:-}" ]; then
      printf '%s\n' "$STUB_ACTIONS_STDERR" >&2
    fi
    if [ "${STUB_ACTIONS_STDOUT+set}" = "set" ]; then
      printf '%s' "$STUB_ACTIONS_STDOUT"
    fi
    exit "${STUB_ACTIONS_CODE:-0}"
    ;;
  *)
    echo "tam-pane msg: unknown command" >&2
    exit 1
    ;;
esac
]==])
  P.run({ "chmod", "+x", pane_stub })

  local copy_stub = bin .. "/tam-copy"
  P.write(copy_stub, [==[#!/bin/sh
log="${STUB_LOG:-}"
if [ -n "$log" ]; then
  printf 'tam-copy' >> "$log"
  for a in "$@"; do printf '\t%s' "$a" >> "$log"; done
  printf '\n' >> "$log"
fi
if [ -n "${STUB_COPY_STDIN_FILE:-}" ]; then
  cat > "$STUB_COPY_STDIN_FILE"
else
  cat >/dev/null
fi
if [ -n "${STUB_COPY_FAIL:-}" ]; then
  exit 1
fi
exit 0
]==])
  P.run({ "chmod", "+x", copy_stub })
  return bin
end

local function parse_stub_log(path)
  local calls = {}
  if not exists(path) then return calls end
  for line in (read(path) .. "\n"):gmatch("(.-)\n") do
    if line ~= "" then
      local parts = {}
      for p in (line .. "\t"):gmatch("(.-)\t") do parts[#parts + 1] = p end
      calls[#calls + 1] = parts
    end
  end
  return calls
end

local function count_calls(calls)
  local inserted, copied, dispatched = {}, {}, {}
  for _, c in ipairs(calls) do
    if c[1] == "tam-pane" and c[2] == "msg" and c[3] == "insert-text" then
      inserted[#inserted + 1] = c
    elseif c[1] == "tam-copy" then
      copied[#copied + 1] = c
    elseif c[1] == "tam-pane" and c[2] == "msg" and c[3] == "dispatch" then
      dispatched[#dispatched + 1] = c
    end
  end
  return inserted, copied, dispatched
end

local function lua_string(text)
  local out = { '"' }
  for i = 1, #text do
    local ch = text:sub(i, i); local b = text:byte(i)
    if ch == '"' or ch == "\\" then out[#out + 1] = "\\" .. ch
    elseif b < 32 or b == 127 then out[#out + 1] = "\\" .. string.format("%03d", b)
    else out[#out + 1] = ch end
  end
  out[#out + 1] = '"'
  return table.concat(out)
end

local S = T.suite("tam-macro")

-- ========================================================================= --
-- Existing CLI parity tests (must pass identically for Lua and C)           --
-- ========================================================================= --

S.test("startup sync --pane-only works offline without socket or hyprctl", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    env.TAMLINUX_MACRO_SKIP_RELOAD = nil
    write(dir .. "/macros.json", '[{"key":"m","text":"hello","description":"Greeting"}]')
    local r = run_cmd(env, "sync", "--pane-only")
    T.eq(r.code, 0, r.stderr)
    T.contains(read(dir .. "/pane.lua"), "Meta+Alt+m")
    T.contains(read(dir .. "/pane.lua"), ", true)")
    T.eq(exists(dir .. "/hypr/macros.lua"), false)
  end)
end)

S.test("version", function()
  T.with_tempdir(function(dir)
    local r = run_cmd(base_env(dir), "--version")
    T.eq(r.code, 0)
    T.contains(r.stdout, "tam-macro 0.5.1")
  end)
end)

S.test("config directory uses xdg then home", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    env.TAMLINUX_MACROS_FILE = nil
    env.TAMLINUX_PANE_MACROS_FILE = nil
    env.TAMLINUX_ACTIONS_FILE = nil
    env.XDG_CONFIG_HOME = dir .. "/xdg"
    env.HOME = dir .. "/home"
    T.eq(run_cmd(env, "add", "M", "from-xdg").code, 0)
    T.eq(exists(dir .. "/xdg/tamlinux/macros.json"), true)
    T.eq(exists(dir .. "/home/.config/tamlinux/macros.json"), false)

    env.XDG_CONFIG_HOME = ""
    T.eq(run_cmd(env, "add", "N", "from-home").code, 0)
    T.eq(exists(dir .. "/home/.config/tamlinux/macros.json"), true)
  end)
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
    local data = H.json_decode(r.stdout)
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
    local data = H.json_decode(run_cmd(env, "list", "--json").stdout)
    T.eq(#data, 1); T.eq(data[1].key, "M"); T.eq(data[1].description, "Updated"); T.eq(data[1].text, "Second version")
  end)
end)

S.test("remove macro", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "A", "Alpha"); run_cmd(env, "add", "B", "Beta")
    T.eq(run_cmd(env, "remove", "A").code, 0)
    local data = H.json_decode(run_cmd(env, "list", "--json").stdout)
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
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    env.TAMLINUX_MACRO_ENTRY = "/usr/bin/tam-macro"
    write(dir .. "/macros.json", H.json_encode({
      { key = "m", text = "hello", description = "Greeting" },
      { key = "/", text = "/exit", description = 'Quote " and \\' },
      { key = "code:38", text = "a", description = "" },
    }))
    local r = run_cmd(env, "sync")
    T.eq(r.code, 0, r.stderr)
    local expected = table.concat({
      "-- Generated by tam-macro for tam-pane. Meta+Alt assignments take precedence.",
      'tp.bind("Meta+Alt+m", tp.dsp.spawn("/usr/bin/tam-macro run m", true), { release = true, desc = "Macro: Greeting" })',
      'tp.bind("Meta+Alt+slash", tp.dsp.spawn("/usr/bin/tam-macro run slash", true), { release = true, desc = "Macro: Quote \\" and \\\\" })',
      'tp.bind("Meta+Alt+code:38", tp.dsp.spawn("/usr/bin/tam-macro run code:38", true), { release = true, desc = "Macro: CODE:38" })',
    }, "\n") .. "\n"
    T.eq(read(dir .. "/pane.lua"), expected)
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

S.test("named and symbol keys share identity", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    local pairs_list = {
      { "/", "SLASH" }, { "backspace", "BACKSPACE" }, { "'", "APOSTROPHE" },
      { "\\", "BACKSLASH" }, { ";", "SEMICOLON" }, { " ", "SPACE" },
      { "PageUp", "PRIOR" }, { "KP_Enter", "KP_ENTER" }, { "F24", "F24" },
      { "code:38", "CODE:38" }, { "XF86AudioMute", "XF86AUDIOMUTE" },
    }
    for _, p in ipairs(pairs_list) do
      write(dir .. "/macros.json", "[]")
      local r1 = run_cmd(env, "add", p[1], "v1")
      T.eq(r1.code, 0, "add " .. p[1] .. ": " .. r1.stderr)
      local d1 = H.json_decode(run_cmd(env, "list", "--json").stdout)
      T.eq(d1[1].key, p[2])
      local r2 = run_cmd(env, "add", p[2], "v2")
      T.eq(r2.code, 0, "add " .. p[2] .. ": " .. r2.stderr)
      local d2 = H.json_decode(run_cmd(env, "list", "--json").stdout)
      T.eq(#d2, 1)
      T.eq(d2[1].key, p[2])
    end
    for _, bad in ipairs({ "$(touch /tmp/bad)", "BOGUS", "Super_L", "code:0", "code:999" }) do
      local rb = run_cmd(env, "add", bad, "text")
      T.neq(rb.code, 0, "expected failure for bad key: " .. bad)
    end
  end)
end)

S.test("alias update and corrupt file preserved", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    T.eq(run_cmd(env, "add", "/", "first").code, 0)
    T.eq(run_cmd(env, "add", "slash", "second").code, 0)
    T.eq(#H.json_decode(read(dir .. "/macros.json")), 1)
    write(dir .. "/macros.json", "invalid JSON")
    T.neq(run_cmd(env, "add", "B", "text").code, 0)
    T.eq(read(dir .. "/macros.json"), "invalid JSON")
  end)
end)

S.test("replace renames and rejects stale or duplicate data", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    local old = '[{"key":"/","text":"hello","description":""}]'
    T.eq(replace_cmd(env, old, "[]").code, 0)
    local new = '[{"key":"Backspace","text":"bye","description":""}]'
    T.eq(replace_cmd(env, new, old).code, 0)
    T.eq(H.json_decode(read(dir .. "/macros.json"))[1].key, "BACKSPACE")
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
    local env = base_env(dir)
    env.TAMLINUX_MACRO_ENTRY = "/usr/bin/tam-macro"
    local raw = {}
    for _, k in ipairs({ "/", "Backspace", "'", '"', ";", "\\", "`", "$", "(", "+", "code:38" }) do
      raw[#raw + 1] = { key = k, text = "arbitrary text", description = "quote \" newline\nbackslash \\ café" }
    end
    write(dir .. "/macros.json", H.json_encode(raw))
    local rs = run_cmd(env, "sync")
    T.eq(rs.code, 0, rs.stderr)
    local lua = read(dir .. "/pane.lua")
    local harness = "local bindings = {}\ntp = { dsp = { spawn = function(c, s) return { cmd = c, shell = s } end }, bind = function(k, a, o) bindings[k] = { a, o } end }\n"
    local check = "local n = 0; for k, b in pairs(bindings) do n = n + 1; assert(b[1].shell == true); assert(b[2].release == true); assert(b[2].desc == "
      .. lua_string("Macro: quote \" newline\nbackslash \\ café") .. ") end; assert(n == 11)\n"
    write(dir .. "/harness.lua", harness .. lua .. check)
    local r = P.run({ os.getenv("LUA") or "lua5.5", dir .. "/harness.lua" }, { timeout = 10 })
    T.eq(r.code, 0, r.stderr)
  end)
end)

S.test("failed reload restores both files", function()
  T.with_tempdir(function(dir)
    local env = base_env(dir)
    run_cmd(env, "add", "A", "old")
    local before = { read(dir .. "/macros.json"), read(dir .. "/pane.lua") }
    env.PATH = make_stubs(dir) .. ":" .. env.PATH
    env.TAMLINUX_MACRO_SKIP_RELOAD = nil
    env.STUB_RELOAD_FAIL = "1"
    local r = run_cmd(env, "add", "B", "new")
    T.neq(r.code, 0)
    T.contains(r.stderr, "reload failed")
    T.eq(read(dir .. "/macros.json"), before[1])
    T.eq(read(dir .. "/pane.lua"), before[2])
  end)
end)

local function run_injection(dir, o)
  o = o or {}
  local env = base_env(dir)
  env.PATH = make_stubs(dir) .. ":" .. env.PATH
  env.STUB_LOG = dir .. "/stub.log"
  env.STUB_FOCUSED_COUNT = dir .. "/focused.count"
  env.STUB_INSERT_STDIN_FILE = dir .. "/insert.stdin"
  env.STUB_COPY_STDIN_FILE = dir .. "/copy.stdin"
  env.STUB_APP_ID = o.app_id or (o.terminal and "foot" or "editor")
  if o.focus_change then env.STUB_FOCUS_CHANGE = "1" end
  if o.insert_reply ~= nil then env.STUB_INSERT_REPLY = o.insert_reply end
  if o.insert_stdout ~= nil then env.STUB_INSERT_STDOUT = o.insert_stdout end
  if o.insert_stderr ~= nil then env.STUB_INSERT_STDERR = o.insert_stderr end
  if o.insert_code ~= nil then env.STUB_INSERT_CODE = tostring(o.insert_code) end
  if o.insert_sleep ~= nil then env.STUB_INSERT_SLEEP = tostring(o.insert_sleep) end
  if o.copy_fail then env.STUB_COPY_FAIL = "1" end
  if o.dispatch_fail then env.STUB_DISPATCH_FAIL = "1" end

  local text = o.text ~= nil and o.text or "hello\n世界"
  write(dir .. "/macros.json", H.json_encode({ { key = "M", text = text, description = "Test" } }))
  -- A stuck compositor costs the test build half a second, not five.
  if o.insert_sleep and not os.getenv("TAM_MACRO_BIN") then CMD = CMD .. "-test" end
  local r
  if o.expected_address then
    r = run_cmd(env, "run", "M", "--target", o.expected_address)
  else
    r = run_cmd(env, "run", "M")
  end
  CMD = CMD:gsub("%-test$", "")
  local calls = parse_stub_log(env.STUB_LOG)
  return r, calls, exists(env.STUB_INSERT_STDIN_FILE) and read(env.STUB_INSERT_STDIN_FILE) or nil,
         exists(env.STUB_COPY_STDIN_FILE) and read(env.STUB_COPY_STDIN_FILE) or nil
end

S.test("insert-text inserted leaves clipboard unchanged", function()
  T.with_tempdir(function(dir)
    local text = "hello\n世界"
    local r, calls, insert_stdin = run_injection(dir, { insert_reply = "inserted", text = text })
    T.eq(r.code, 0, r.stderr)
    local inserted, copied, dispatched = count_calls(calls)
    T.eq(#inserted, 1)
    T.eq(inserted[1][4], "0x1")
    T.eq(inserted[1][5], tostring(#text))
    T.eq(insert_stdin, text)
    T.eq(#copied, 0)
    T.eq(#dispatched, 0)
    T.eq(r.stderr, "")
  end)
end)

S.test("no-editor falls back to guarded copy and paste and reports clipboard replacement", function()
  T.with_tempdir(function(dir)
    for _, tc in ipairs({
      { app_id = "cursor", chord = "Ctrl+v" },
      { app_id = "Foot", chord = "Ctrl+Shift+v" },
      { app_id = "tam-last", chord = "Ctrl+Shift+v" },
    }) do
      T.with_tempdir(function(sub)
        local r, calls, _, copy_stdin = run_injection(sub, { insert_reply = "no-editor", app_id = tc.app_id })
        T.eq(r.code, 0, r.stderr)
        local inserted, copied, dispatched = count_calls(calls)
        T.eq(#inserted, 1)
        T.eq(#copied, 1)
        T.eq(copy_stdin, "hello\n世界")
        T.eq(#dispatched, 1)
        T.eq(dispatched[1][4], "send_key_if_focused")
        T.eq(dispatched[1][5], "0x1")
        T.eq(dispatched[1][6], tc.chord)
        T.contains(r.stderr:lower(), "replaced clipboard")
      end)
    end
  end)
end)

S.test("terminal-multiline falls back to guarded terminal paste and reports clipboard replacement", function()
  T.with_tempdir(function(dir)
    local r, calls = run_injection(dir, { insert_reply = "terminal-multiline", terminal = true })
    T.eq(r.code, 0, r.stderr)
    local inserted, copied, dispatched = count_calls(calls)
    T.eq(#inserted, 1)
    T.eq(#copied, 1)
    T.eq(#dispatched, 1)
    T.eq(dispatched[1][6], "Ctrl+Shift+v")
    T.contains(r.stderr:lower(), "replaced clipboard")
  end)
end)

S.test("older tam-pane without insert-text uses guarded copy and paste", function()
  T.with_tempdir(function(dir)
    local r, calls = run_injection(dir, {
      insert_code = 1,
      insert_stdout = "",
      insert_stderr = "tam-pane msg: unknown command",
    })
    T.eq(r.code, 0, r.stderr)
    local inserted, copied, dispatched = count_calls(calls)
    T.eq(#inserted, 1)
    T.eq(#copied, 1)
    T.eq(#dispatched, 1)
    T.eq(dispatched[1][6], "Ctrl+v")
    T.contains(r.stderr:lower(), "replaced clipboard")
  end)
end)

S.test("non-fallback insert-text refusals stop with clear reason and never paste", function()
  local cases = {
    { reply = "sensitive", expect = "sensitive" },
    { reply = "focus-changed", expect = "focus changed" },
    { reply = "composing", expect = "compose" },
    { reply = "locked", expect = "locked" },
  }
  for _, tc in ipairs(cases) do
    T.with_tempdir(function(dir)
      local r, calls = run_injection(dir, { insert_reply = tc.reply })
      T.neq(r.code, 0)
      T.contains(r.stderr:lower(), tc.expect)
      local inserted, copied, dispatched = count_calls(calls)
      T.eq(#inserted, 1)
      T.eq(#copied, 0)
      T.eq(#dispatched, 0)
      T.not_contains(r.stderr:lower(), "replaced clipboard")
    end)
  end
end)

S.test("uncertain insert-text results never paste", function()
  local uncertain = {
    { opts = { insert_sleep = 6, insert_stdout = "" }, expect = "timed out" },
    { opts = { insert_stdout = "", insert_code = 0 }, expect = "uncertain" },
    { opts = { insert_stdout = "maybe\n", insert_code = 0 }, expect = "uncertain" },
    { opts = { insert_stdout = "inserted\nextra\n", insert_code = 0 }, expect = "uncertain" },
    { opts = { insert_stdout = "", insert_stderr = "tam-pane msg: empty reply from compositor", insert_code = 1 }, expect = "empty reply" },
    { opts = { insert_stdout = "", insert_stderr = "tam-pane msg: invalid UTF-8", insert_code = 1 }, expect = "invalid utf-8" },
    { opts = { insert_stdout = "", insert_stderr = "tam-pane msg: insert-text expects <0xID> [length]", insert_code = 2 }, expect = "insert-text expects" },
  }
  for _, tc in ipairs(uncertain) do
    T.with_tempdir(function(dir)
      local r, calls = run_injection(dir, tc.opts)
      T.neq(r.code, 0)
      T.contains(r.stderr:lower(), tc.expect)
      local inserted, copied, dispatched = count_calls(calls)
      T.eq(#inserted, 1)
      T.eq(#copied, 0)
      T.eq(#dispatched, 0)
      T.not_contains(r.stderr:lower(), "replaced clipboard")
    end)
  end
end)

S.test("focus change and clipboard failure do not paste", function()
  for _, o in ipairs({
    { insert_reply = "no-editor", focus_change = true },
    { insert_reply = "no-editor", copy_fail = true },
    { expected_address = "0x2" },
  }) do
    T.with_tempdir(function(dir)
      local r, calls = run_injection(dir, o)
      T.neq(r.code, 0)
      local _, _, dispatched = count_calls(calls)
      T.eq(#dispatched, 0)
      T.not_contains(r.stderr:lower(), "replaced clipboard")
    end)
  end
end)

S.test("dispatch failure does not retry paste", function()
  T.with_tempdir(function(dir)
    local r, calls = run_injection(dir, { insert_reply = "no-editor", dispatch_fail = true })
    T.neq(r.code, 0)
    T.contains(r.stderr, "dispatch failed")
    local _, _, dispatched = count_calls(calls)
    for _, c in ipairs(calls) do
      T.is_false(c[1] == "wtype")
      T.is_false(c[1] == "hyprctl")
    end
    T.eq(#dispatched, 1)
    T.not_contains(r.stderr:lower(), "replaced clipboard")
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
    local r = P.run({ "flock", "-x", dir .. "/macros.lock", CMD, "add", "M", "text" },
                    { env = env, clear_env = true, timeout = 10 })
    T.neq(r.code, 0)
    T.contains(r.stderr, "still running")
  end)
end)

-- ========================================================================= --
-- KB10 tests: C implementation, import (--preview), export, post-import     --
-- ========================================================================= --

if not LEGACY_LUA then
  S.test("binary links neither libxkbcommon nor liblua", function()
    local r = P.run({ "ldd", CMD }, { timeout = 10 })
    T.eq(r.code, 0, r.stderr)
    T.not_contains(r.stdout:lower(), "xkbcommon")
    T.not_contains(r.stdout:lower(), "liblua")
  end)

  S.test("import --preview prints actions offline without modifying disk", function()
    T.with_tempdir(function(dir)
      local env = base_env(dir)
      env.TAMLINUX_MACRO_SKIP_RELOAD = nil
      write(dir .. "/macros.json", H.json_encode({
        { key = "M", text = "Best wishes,\nSam", description = "Signature" },
        { key = "/", text = "/exit", description = "Exit" },
        { key = "code:38", text = "alpha", description = "" },
      }))
      local r = run_cmd(env, "import", "--preview")
      T.eq(r.code, 0, r.stderr)
      T.contains(r.stdout, "version 1")
      T.contains(r.stdout, "action macro.m")
      T.contains(r.stdout, "title Signature")
      T.contains(r.stdout, "chord Meta+Alt+m")
      T.contains(r.stdout, "action macro.slash")
      T.contains(r.stdout, "chord Meta+Alt+slash")
      T.contains(r.stdout, "action macro.code.38")
      T.contains(r.stdout, "chord Meta+Alt+code:38")
      T.eq(exists(dir .. "/actions"), false)
    end)
  end)

  S.test("import refuses when running tam-pane does not answer actions query", function()
    T.with_tempdir(function(dir)
      local env = base_env(dir)
      env.TAMLINUX_MACRO_SKIP_RELOAD = nil
      write(dir .. "/macros.json", '[{"key":"M","text":"hello","description":"Greeting"}]')
      T.eq(run_cmd(env, "sync", "--pane-only").code, 0)
      local old_lua = read(dir .. "/pane.lua")

      -- No running tam-pane socket.
      local r1 = run_cmd(env, "import")
      T.neq(r1.code, 0)
      T.contains(r1.stderr:lower(), "actions")
      T.eq(exists(dir .. "/actions"), false)
      T.eq(read(dir .. "/pane.lua"), old_lua)

      -- Older tam-pane returning unknown command.
      env.PATH = make_stubs(dir) .. ":" .. env.PATH
      env.STUB_ACTIONS_CODE = "1"
      env.STUB_ACTIONS_STDERR = "tam-pane msg: unknown command"
      local r2 = run_cmd(env, "import")
      T.neq(r2.code, 0)
      T.contains(r2.stderr:lower(), "actions")
      T.eq(exists(dir .. "/actions"), false)
      T.eq(read(dir .. "/pane.lua"), old_lua)
    end)
  end)

  S.test("failed import reload rolls back actions and restores pane.lua", function()
    T.with_tempdir(function(dir)
      local env = base_env(dir)
      env.TAMLINUX_MACRO_SKIP_RELOAD = nil
      write(dir .. "/macros.json", '[{"key":"M","text":"hello","description":"Greeting"}]')
      T.eq(run_cmd(env, "sync", "--pane-only").code, 0)
      local old_lua = read(dir .. "/pane.lua")
      local old_json = read(dir .. "/macros.json")

      env.PATH = make_stubs(dir) .. ":" .. env.PATH
      env.STUB_ACTIONS_CODE = "0"
      env.STUB_ACTIONS_STDOUT = "actions\tsha256=0000\tcount=0\tconflicts=0\n"
      env.STUB_RELOAD_FAIL = "1"

      local r = run_cmd(env, "import")
      T.neq(r.code, 0)
      T.contains(r.stderr, "reload failed")
      T.eq(exists(dir .. "/actions"), false)
      T.eq(read(dir .. "/pane.lua"), old_lua)
      T.eq(read(dir .. "/macros.json"), old_json)
    end)
  end)

  S.test("import, second import, export round-trip, and post-import behavior", function()
    T.with_tempdir(function(dir)
      local env = base_env(dir)
      env.TAMLINUX_MACRO_SKIP_RELOAD = nil
      local original = {
        { key = "M", text = "Best wishes,\nSam", description = "Signature" },
        { key = "SLASH", text = "/exit", description = "Exit command" },
        { key = "CODE:38", text = "alpha", description = "" },
      }
      write(dir .. "/macros.json", H.json_encode(original))
      local orig_json_bytes = read(dir .. "/macros.json")
      T.eq(run_cmd(env, "sync", "--pane-only").code, 0)
      T.eq(exists(dir .. "/pane.lua"), true)

      env.PATH = make_stubs(dir) .. ":" .. env.PATH
      env.STUB_ACTIONS_CODE = "0"
      env.STUB_ACTIONS_STDOUT = "actions\tsha256=0000\tcount=0\tconflicts=0\n"

      -- First import.
      local r1 = run_cmd(env, "import")
      T.eq(r1.code, 0, r1.stderr)
      T.eq(exists(dir .. "/actions"), true)
      T.eq(exists(dir .. "/pane.lua"), false)
      T.eq(read(dir .. "/macros.json"), orig_json_bytes)

      -- Export after first import matches original macros.
      local re1 = run_cmd(env, "export")
      T.eq(re1.code, 0, re1.stderr)
      local exp1 = H.json_decode(re1.stdout)
      T.eq(#exp1, 3)
      for i = 1, 3 do
        T.eq(exp1[i].key, original[i].key)
        T.eq(exp1[i].text, original[i].text)
        T.eq(exp1[i].description, original[i].description)
      end

      -- Add an unrelated comment and desktop action, then run a second import.
      local extra = "\n# User comment preserved\naction custom.note\n  title Note\n  context desktop\n  chord Meta+n\n  command note\nend\n"
      write(dir .. "/actions", read(dir .. "/actions") .. extra)
      local r2 = run_cmd(env, "import")
      T.eq(r2.code, 0, r2.stderr)
      T.contains(read(dir .. "/actions"), "# User comment preserved")
      T.contains(read(dir .. "/actions"), "action custom.note")

      -- Export after second import still gives the exact original macros.
      local re2 = run_cmd(env, "export", "--output", dir .. "/exported.json")
      T.eq(re2.code, 0, re2.stderr)
      local exp2 = H.json_decode(read(dir .. "/exported.json"))
      T.eq(#exp2, 3)
      for i = 1, 3 do
        T.eq(exp2[i].key, original[i].key)
        T.eq(exp2[i].text, original[i].text)
        T.eq(exp2[i].description, original[i].description)
      end

      -- Post-import sync and sync --pane-only never regenerate pane.lua.
      T.eq(run_cmd(env, "sync", "--pane-only").code, 0)
      T.eq(exists(dir .. "/pane.lua"), false)
      T.eq(run_cmd(env, "sync").code, 0)
      T.eq(exists(dir .. "/pane.lua"), false)

      -- Post-import replace refuses without losing anything.
      local actions_before = read(dir .. "/actions")
      local rr = replace_cmd(env, '[{"key":"Z","text":"wipe","description":""}]', orig_json_bytes)
      T.neq(rr.code, 0)
      T.contains(rr.stderr:lower(), "replace")
      T.eq(read(dir .. "/actions"), actions_before)
      T.eq(read(dir .. "/macros.json"), orig_json_bytes)

      -- Post-import add, list, remove, and run work against actions without generating pane.lua.
      T.eq(run_cmd(env, "add", "K", "Kind regards", "--desc", "Closing").code, 0)
      T.eq(exists(dir .. "/pane.lua"), false)
      T.eq(read(dir .. "/macros.json"), orig_json_bytes)
      local rl = run_cmd(env, "list")
      T.eq(rl.code, 0)
      T.contains(rl.stdout, 'Meta + Alt + K (Closing): "Kind regards"')

      env.STUB_LOG = dir .. "/run.log"
      env.STUB_INSERT_STDIN_FILE = dir .. "/run.stdin"
      env.STUB_INSERT_REPLY = "inserted"
      local rrun = run_cmd(env, "run", "K")
      T.eq(rrun.code, 0, rrun.stderr)
      T.eq(read(dir .. "/run.stdin"), "Kind regards")

      T.eq(run_cmd(env, "remove", "K").code, 0)
      T.eq(exists(dir .. "/pane.lua"), false)
      T.not_contains(run_cmd(env, "list").stdout, "Kind regards")
    end)
  end)
end

return S
