-- Lua port of test_codex_rpc.py. Pipe tests spawn real child processes via
-- the collector's FFI spawn; limit tests use a fake `codex` RPC server
-- binary (a Lua script) driven by a scenario file, instead of Python mocks.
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

local BIN = H.ROOT .. "/src/desktop/plugins/fred.agents/bin"
local M = assert(loadfile(BIN .. "/tam-agent-usage-codex"))()
local T = H.suite("fred.agents.test_codex_rpc")

local function write_child(dir, body)
  local path = dir .. "/child.lua"
  H.write(path, body)
  return path
end

local function start_rpc(body)
  local tmp = H.tmpdir("codex-child")
  local script = write_child(tmp, body)
  local proc = M._spawn_rpc({ "/usr/bin/luajit", script })
  return M.RpcReader.new(proc), proc
end

T("batched notifications and replies across requests", function()
  local rpc, proc = start_rpc([==[
local line = io.read("*l")
io.write('{"method":"account/updated"}\n{"id":1,"result":{"first":true}}\n{"method":"remoteControl/status/changed"}\n{"id":2,"result":{"second":true}}\n')
io.flush()
os.execute("sleep 5")
]==])
  local r1 = rpc:request(1, "initialize", nil, 0.5)
  local r2 = rpc:request(2, "account/read", nil, 0.5)
  M._terminate_rpc(proc)
  H.eq(r1.first, true)
  H.eq(r2.second, true)
end)

T("fragmented reply and non-object messages", function()
  local rpc, proc = start_rpc([==[
local line = io.read("*l")
io.write('garbage\n[]\n{"id":1,"res')
io.flush()
os.execute("sleep 0.03")
io.write('ult":{"workspaceName":null,"ok":true}}\n')
io.flush()
os.execute("sleep 5")
]==])
  local r = rpc:request(1, "account/read", nil, 0.5)
  M._terminate_rpc(proc)
  H.eq(r.workspaceName, M.JSON_NULL)
  H.eq(r.ok, true)
end)

T("silent child times out with request name", function()
  local rpc, proc = start_rpc([==[
local line = io.read("*l")
os.execute("sleep 5")
]==])
  local ok, err = pcall(function() return rpc:request(1, "account/read", nil, 0.05) end)
  M._terminate_rpc(proc)
  H.eq(ok, false)
  H.contains(tostring(err), "waiting for account/read")
end)

T("partial line cannot block past deadline", function()
  local rpc, proc = start_rpc([==[
local line = io.read("*l")
io.write('{')
io.flush()
os.execute("sleep 5")
]==])
  local ok, err = pcall(function() return rpc:request(1, "account/read", nil, 0.05) end)
  M._terminate_rpc(proc)
  H.eq(ok, false)
  H.contains(tostring(err), "Timed out")
end)

T("closed pipe is not reported as timeout", function()
  local rpc, proc = start_rpc([==[
local line = io.read("*l")
]==])
  local ok, err = pcall(function() return rpc:request(1, "account/read", nil, 0.5) end)
  M._terminate_rpc(proc)
  H.eq(ok, false)
  H.contains(tostring(err), "closed the connection")
end)

T("rpc error is not an empty success", function()
  local rpc, proc = start_rpc([==[
local line = io.read("*l")
io.write('{"id":1,"error":{"code":-32000,"message":"private server detail"}}\n')
io.flush()
os.execute("sleep 2")
]==])
  local ok, err = pcall(function() return rpc:request(1, "account/read", nil, 0.5) end)
  M._terminate_rpc(proc)
  H.eq(ok, false)
  H.contains(tostring(err), "account/read failed (RPC error -32000)")
end)

T("unterminated response has size bound", function()
  local rpc, proc = start_rpc([==[
local line = io.read("*l")
io.write(string.rep("x", 1024 * 1024 + 1))
io.flush()
os.execute("sleep 2")
]==])
  local ok, err = pcall(function() return rpc:request(1, "account/read", nil, 1) end)
  M._terminate_rpc(proc)
  H.eq(ok, false)
  H.contains(tostring(err), "1 MiB")
end)

-- ------------------------------------------------------------ fake codex server
local FAKE_CODEX = [==[
#!/usr/bin/luajit
local scenario_path = os.getenv("FAKE_CODEX_SCENARIO")
local sc = assert(loadfile(scenario_path))()
local function enc(v)
  local t = type(v)
  if t == "table" then
    local isarr = #v > 0
    if isarr then
      local p = {}
      for i, x in ipairs(v) do p[#p + 1] = enc(x) end
      return "[" .. table.concat(p, ",") .. "]"
    end
    local keys = {}
    for k in pairs(v) do keys[#keys + 1] = k end
    table.sort(keys)
    local p = {}
    for _, k in ipairs(keys) do p[#p + 1] = string.format("%q:%s", k, enc(v[k])) end
    return "{" .. table.concat(p, ",") .. "}"
  elseif t == "string" then return string.format("%q", v)
  elseif t == "number" or t == "boolean" then return tostring(v)
  else return "null" end
end
for line in io.lines() do
  local id = line:match('"id"%s*:%s*(%d+)')
  local method = line:match('"method"%s*:%s*"([^"]+)"')
  if id and method then
    if sc.fail_method == method then
      io.write(string.format('{"id":%s,"error":{"code":%s,"message":"boom"}}\n', id, tostring(sc.fail_code or -32000)))
    elseif method == "initialize" then
      io.write(string.format('{"id":%s,"result":{}}\n', id))
    elseif method == "account/read" then
      io.write(string.format('{"id":%s,"result":{"account":%s}}\n', id, enc(sc.account or {})))
    elseif method == "account/rateLimits/read" then
      io.write(string.format('{"id":%s,"result":%s}\n', id, enc(sc.limits or {})))
    end
    io.flush()
  end
end
]==]

local function lua_literal(v, indent)
  indent = indent or ""
  local t = type(v)
  if t == "string" then return string.format("%q", v) end
  if t == "number" or t == "boolean" then return tostring(v) end
  if t == "table" then
    local parts = {}
    local isarr = #v > 0
    if isarr then
      for _, x in ipairs(v) do parts[#parts + 1] = lua_literal(x, indent) end
      return "{" .. table.concat(parts, ",") .. "}"
    end
    for k, x in pairs(v) do
      parts[#parts + 1] = string.format("%s=%s", tostring(k), lua_literal(x, indent))
    end
    return "{" .. table.concat(parts, ",") .. "}"
  end
  return "nil"
end

local function setup_limits_env()
  local root = H.tmpdir("codex-rpc")
  local bin = root .. "/bin"; H.mkdirp(bin)
  local fake = bin .. "/codex"
  H.write(fake, FAKE_CODEX)
  H.chmod("755", fake)
  local scen = root .. "/scenario.lua"
  local state_home = root .. "/state"
  local ctx = {
    root = root, fake = fake, scen = scen,
    state_file = state_home .. "/tamlinux/agents/usage/codex.json",
    account = { type = "chatgpt", email = "test@example.test", planType = "pro" },
    reset_ts = os.time() + 3600,
  }
  ctx.limits = function(used)
    return { rateLimits = { primary = { usedPercent = used or 37, windowDurationMins = 300, resetsAt = ctx.reset_ts } } }
  end
  ctx.write_scenario = function(over)
    over = over or {}
    local sc = {
      account = over.account or ctx.account,
      limits = over.limits or ctx.limits(),
      fail_method = over.fail_method,
      fail_code = over.fail_code,
    }
    H.write(scen, "return " .. lua_literal(sc) .. "\n")
  end
  ctx.fetch = function(over)
    ctx.write_scenario(over)
    return M.fetch_codex_rpc()
  end
  ctx.seed = function()
    local rec = ctx.fetch()
    H.mkdirp(state_home .. "/tamlinux/agents/usage")
    H.write(ctx.state_file, H.json_encode(rec))
    return rec
  end
  return ctx
end

local function with_limits_env(ctx, fn)
  with_env({
    XDG_STATE_HOME = ctx.root .. "/state",
    CODEX_HOME = ctx.root .. "/codex",
    XDG_CACHE_HOME = ctx.root .. "/cache",
    HOME = ctx.root .. "/home",
    PATH = ctx.root .. "/bin:/usr/bin",
    FAKE_CODEX_SCENARIO = ctx.scen,
  }, fn)
end

T("success has timestamp and no stale warning", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    local result = ctx.seed()
    H.almost_eq(result.limits[1].percent, 0.37, 7)
    H.eq(result.tierLabel, "pro")
    H.ok(result.limitsUpdatedAt ~= "")
    H.eq(result.limitsStale, false)
    H.eq(result.retryAdvised, false)
    H.eq(result.authHelpText, "")
  end)
end)

T("repeated failures keep original reading time", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    local first = ctx.seed()
    for _, method in ipairs({ "account/read", "account/rateLimits/read", "account/read" }) do
      local result = ctx.fetch({ fail_method = method })
      H.eq(result.limits, first.limits)
      H.eq(result.limitsUpdatedAt, first.limitsUpdatedAt)
      H.eq(result.limitsStale, true)
      H.eq(result.retryAdvised, true)
      H.contains(result.authHelpText, "last successful reading from")
      H.contains(result.authHelpText, method)
      H.mkdirp(ctx.root .. "/state/tamlinux/agents/usage")
      H.write(ctx.state_file, H.json_encode(result))
    end
  end)
end)

T("expired window removed but weekly retained", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    local record = ctx.seed()
    local weekly = {}
    for k, v in pairs(record.limits[1]) do weekly[k] = v end
    weekly.label = "Weekly (7-day)"
    record.limits = { record.limits[1], weekly }
    record.limits[1].resetsAt = os.date("!%Y-%m-%dT%H:%M:%SZ", os.time() - 1)
    H.mkdirp(ctx.root .. "/state/tamlinux/agents/usage")
    H.write(ctx.state_file, H.json_encode(record))
    local result = ctx.fetch({ fail_method = "account/read" })
    H.eq(#result.limits, 1)
    H.eq(result.limits[1].label, "Weekly (7-day)")
  end)
end)

T("recovery replaces fallback", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    ctx.seed()
    local result = ctx.fetch({ limits = ctx.limits(41) })
    H.almost_eq(result.limits[1].percent, 0.41, 7)
    H.eq(result.limitsStale, false)
    H.eq(result.usageStatusText, "")
  end)
end)

T("signout api key and account switch do not reuse limits", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    for _, account in ipairs({
      {},
      { type = "apiKey" },
      { type = "chatgpt", email = "other@example.test", planType = "pro" },
    }) do
      ctx.seed()
      local result = ctx.fetch({ account = account, fail_method = "account/rateLimits/read" })
      H.eq(result.limits, {}, "account type " .. tostring(account.type))
      H.eq(result.limitsStale, false)
      if account.type ~= "chatgpt" then
        H.eq(result.retryAdvised, false)
      end
    end
  end)
end)

T("missing or corrupt state does not hide failure", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    for _, text in ipairs({ nil, "{broken", "[]", '{"limitsSource":"wrong"}' }) do
      if text ~= nil then
        H.mkdirp(ctx.root .. "/state/tamlinux/agents/usage")
        H.write(ctx.state_file, text)
      end
      local result = ctx.fetch({ fail_method = "account/read" })
      H.eq(result.limits, {})
      H.contains(result.authHelpText, "account/read")
      H.eq(result.usageStatusText, "Codex limits unavailable")
    end
  end)
end)

T("rpc error and empty windows are visible", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    local r1 = ctx.fetch({ fail_method = "account/rateLimits/read" })
    H.ok(r1.usageStatusText ~= "")
    H.ok(r1.authHelpText ~= "")
    H.eq(r1.retryAdvised, true)
    local r2 = ctx.fetch({ limits = { rateLimits = {} } })
    H.ok(r2.usageStatusText ~= "")
    H.ok(r2.authHelpText ~= "")
    H.eq(r2.retryAdvised, true)
  end)
end)

T("source and future timestamp cannot reuse limits", function()
  local ctx = setup_limits_env()
  with_limits_env(ctx, function()
    for _, change in ipairs({
      { limitsSource = "other" },
      { limitsUpdatedAt = os.date("!%Y-%m-%dT%H:%M:%SZ", ctx.reset_ts) },
    }) do
      local record = ctx.seed()
      for k, v in pairs(change) do record[k] = v end
      H.write(ctx.state_file, H.json_encode(record))
      local result = ctx.fetch({ fail_method = "account/read" })
      H.eq(result.limits, {})
    end
  end)
end)

return T
