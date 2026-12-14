-- Lua port of test_antigravity_limits.py, using a fake agy binary on PATH
-- instead of Python mocking. The NaN/Infinity fraction subcases of the
-- Python test cannot be represented in strict JSON; they are omitted here
-- (our decoder rejects them, and format_bucket_entry rejects non-finite).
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
local M = assert(loadfile(BIN .. "/tam-agent-usage-antigravity"))()
local function stub(name, fn)
  local orig = M[name]
  M[name] = fn
  return function() M[name] = orig end
end

local T = H.suite("fred.agents.test_antigravity_limits")

local function usage_report()
  local reset = os.date("!%Y-%m-%dT%H:%M:%S+00:00", os.time() + 86400)
  local groups = {}
  for _, spec in ipairs({
    { "Gemini Models", "gemini", { "weekly", "5h" } },
    { "Claude and GPT models", "3p", { "weekly", "5h" } },
    { "Gemini 4 Argon", "gemini-argon-wtu", { "weekly" } },
  }) do
    local buckets = {}
    for _, window in ipairs(spec[3]) do
      buckets[#buckets + 1] = M.obj({
        id = spec[2] .. "-" .. window, name = "Limit Remaining",
        window = window, remaining_fraction = 0.75, reset_time = reset })
    end
    groups[#groups + 1] = M.obj({ name = spec[1], buckets = buckets })
  end
  return M.obj({ command = M.obj({ name = "usage", data = M.obj({ groups = groups }) }) })
end

local function make_fake_agy(dir, report_path, sleep_secs)
  H.mkdirp(dir)
  local agy = dir .. "/agy"
  if sleep_secs then
    H.write(agy, "#!/bin/sh\nsleep " .. sleep_secs .. "\n")
  else
    H.write(agy, "#!/bin/sh\ncat '" .. report_path .. "'\n")
  end
  H.chmod("755", agy)
  return agy
end

local function with_fake_agy(report, fn)
  local tmp = H.tmpdir("agy-fake")
  local report_path = tmp .. "/report.json"
  H.write(report_path, H.json_encode(report))
  local bin = tmp .. "/bin"
  make_fake_agy(bin, report_path)
  with_env({
    HOME = tmp .. "/home",
    PATH = bin .. ":/usr/bin",
  }, fn)
end

T("all five windows and distinct argon label", function()
  with_fake_agy(usage_report(), function()
    local result = M.probe_limits_cli()
    H.eq(result.ok, true)
    local titles = {}
    for _, e in ipairs(result.limits) do titles[#titles + 1] = e.title end
    H.eq(titles, { "Gemini Weekly", "Gemini 5-hour", "Claude & GPT Weekly",
      "Claude & GPT 5-hour", "Gemini 4 Argon Weekly" })
    for _, e in ipairs(result.limits) do
      H.eq(e.percent, 0.25)
      H.ok(e.resetsAt ~= "")
    end
  end)
end)

T("future gemini group keeps name and explicit window", function()
  local report = usage_report()
  local group = report.command.data.groups[3]
  group.name = "Gemini 5 Special"
  group.buckets[1].name = "Gemini 5 Special Weekly Limit"
  with_fake_agy(report, function()
    local result = M.probe_limits_cli()
    H.eq(result.limits[#result.limits].title, "Gemini 5 Special Weekly")
  end)
end)

T("bad or missing fraction does not invent full allowance", function()
  for _, value in ipairs({ "bad", -0.1, 1.1 }) do
    local report = usage_report()
    report.command.data.groups[3].buckets[1].remaining_fraction = value
    with_fake_agy(report, function()
      H.eq(M.probe_limits_cli().ok, false, tostring(value))
    end)
  end
  local report = usage_report()
  report.command.data.groups[3].buckets[1].remaining_fraction = nil
  with_fake_agy(report, function()
    H.eq(M.probe_limits_cli().ok, false)
  end)
end)

T("empty wrong or malformed report is not success", function()
  local reports = {
    M.obj({}),
    usage_report(),
    M.obj({ command = M.obj({ name = "other" }) }),
    M.obj({ command = M.obj({ name = "usage", data = M.obj({ groups = { M.obj({ name = "Gemini" }) } }) }) }),
  }
  reports[2].command.data.groups = {}
  for _, report in ipairs(reports) do
    with_fake_agy(report, function()
      H.eq(M.probe_limits_cli().ok, false)
    end)
  end
end)

T("missing cli and timeout are failures", function()
  local tmp = H.tmpdir("agy-missing")
  with_env({ HOME = tmp .. "/home", PATH = tmp .. "/empty:/usr/bin" }, function()
    H.mkdirp(tmp .. "/empty")
    H.eq(M.probe_limits_cli().ok, false)
  end)
  local bin = H.tmpdir("agy-slow") .. "/bin"
  make_fake_agy(bin, nil, 20)
  with_env({ HOME = tmp .. "/home", PATH = bin .. ":/usr/bin" }, function()
    H.eq(M.probe_limits_cli().ok, false)
  end)
end)

-- ------------------------------------------------------------ collection
local function collection_setup()
  local tmp = H.tmpdir("agy-collect")
  H.mkdirp(tmp .. "/home")
  local limits = {}
  for _, group in ipairs(usage_report().command.data.groups) do
    for _, bucket in ipairs(group.buckets) do
      limits[#limits + 1] = M.format_bucket_entry(group.name, bucket)
    end
  end
  return tmp, limits
end

local function write_cache(tmp, limits, source)
  local payload = M.obj({
    fetchedAtMs = os.time() * 1000, limits = limits, tierLabel = "Google AI Pro" })
  if source ~= nil then payload.source = source end
  H.mkdirp(tmp .. "/tamlinux/agents")
  H.write(tmp .. "/tamlinux/agents/antigravity-limits.json", H.json_encode(payload))
end

local function with_stubs(tmp, fn)
  with_env({ XDG_CACHE_HOME = tmp, HOME = tmp .. "/home" }, function()
    local saved = { cli = M.probe_limits_cli, keyring = M.keyring_auth, tier = M.probe_tier_http }
    M.keyring_auth = function() return "test-token", 0 end
    M.probe_tier_http = function() return "Google AI Pro" end
    local ok, err = pcall(fn)
    M.probe_limits_cli, M.keyring_auth, M.probe_tier_http = saved.cli, saved.keyring, saved.tier
    if not ok then error(err, 0) end
  end)
end

T("old partial http cache is refreshed even when recent", function()
  local tmp, limits = collection_setup()
  local partial = { limits[3], limits[4] }
  write_cache(tmp, partial, nil)
  with_stubs(tmp, function()
    local probe_calls = 0
    local restore = stub("probe_limits_cli", function()
      probe_calls = probe_calls + 1
      return M.obj({ ok = true, limits = limits })
    end)
    local result = M.collect_limits(false)
    restore()
    H.eq(probe_calls, 1)
    H.eq(result.limits, limits)
    H.eq(result.limitsStale, false)
    H.ok(result.limitsUpdatedAt ~= "")
    local saved = H.json_decode(H.read(tmp .. "/tamlinux/agents/antigravity-limits.json"))
    H.eq(saved.source, M.LIMITS_SOURCE)
    H.eq(saved.limits, limits)
  end)
end)

T("new cache debounces but force fetches", function()
  local tmp, limits = collection_setup()
  write_cache(tmp, limits, M.LIMITS_SOURCE)
  with_stubs(tmp, function()
    local probe_calls = 0
    local restore = stub("probe_limits_cli", function()
      probe_calls = probe_calls + 1
      return M.obj({ ok = true, limits = limits })
    end)
    H.eq(M.collect_limits(false).limits, limits)
    H.eq(probe_calls, 0)
    M.collect_limits(true)
    H.eq(probe_calls, 1)
    restore()
  end)
end)

T("failed refresh marks cache stale and excludes expired window", function()
  local tmp, limits = collection_setup()
  local copy = {}
  for i, e in ipairs(limits) do
    local c = M.obj({})
    for k, v in pairs(e) do c[k] = v end
    copy[i] = c
  end
  copy[1].resetsAt = "2000-01-01T00:00:00Z"
  write_cache(tmp, copy, M.LIMITS_SOURCE)
  local before = H.read(tmp .. "/tamlinux/agents/antigravity-limits.json")
  with_stubs(tmp, function()
    local restore = stub("probe_limits_cli", function() return M.obj({ ok = false }) end)
    local result = M.collect_limits(true)
    restore()
    H.eq(result.limits, { copy[2], copy[3], copy[4], copy[5] })
    H.eq(result.limitsStale, true)
    H.contains(result.usageStatusText, "last known")
    H.ok(result.limitsUpdatedAt ~= "")
  end)
  H.eq(H.read(tmp .. "/tamlinux/agents/antigravity-limits.json"), before)
end)

T("failure without cache is unavailable", function()
  local tmp = collection_setup()
  with_stubs(tmp, function()
    local restore = stub("probe_limits_cli", function() return M.obj({ ok = false }) end)
    local result = M.collect_limits(false)
    restore()
    H.eq(result.limits, {})
    H.eq(result.usageStatusText, "Antigravity limits unavailable")
    H.eq(H.exists(tmp .. "/tamlinux/agents/antigravity-limits.json"), false)
  end)
end)

T("tier failure does not lose quotas or invent plan", function()
  local tmp, limits = collection_setup()
  with_stubs(tmp, function()
    local r1 = stub("probe_limits_cli", function() return M.obj({ ok = true, limits = limits }) end)
    local r2 = stub("probe_tier_http", function() return "" end)
    local result = M.collect_limits(true)
    r1(); r2()
    H.eq(result.limits, limits)
    H.eq(result.tierLabel, "")
  end)
end)

T("json_decode handles null fields", function()
  local v, e = M.json_decode('{"a":null,"b":[null,true,false]}')
  H.ok(e == nil, tostring(e))
  H.eq(v.a, M.JSON_NULL)
  H.eq(v.b[1], M.JSON_NULL)
  H.eq(v.b[2], true)
  H.eq(v.b[3], false)
end)

return T
