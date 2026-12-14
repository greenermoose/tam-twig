-- Lua port of test_cursor_usage.py.
local H = require("harness")
local ffi = require("ffi")
ffi.cdef[[int setenv(const char*, const char*, int); int unsetenv(const char*);]]
local function with_env(map, fn)
  local saved = {}
  for k in pairs(map) do saved[k] = os.getenv(k) end
  for k, v in pairs(map) do ffi.C.setenv(k, v, 1) end
  local ok, err = pcall(fn)
  for k, v in pairs(saved) do if v == nil then ffi.C.unsetenv(k) else ffi.C.setenv(k, v, 1) end end
  if not ok then error(err, 0) end
end

local BIN = H.ROOT .. "/src/desktop/plugins/fred.agents/bin"
local M = assert(loadfile(BIN .. "/tam-agent-usage-cursor"))()
local function stub(name, fn)
  local orig = M[name]
  M[name] = fn
  return function() M[name] = orig end
end

local T = H.suite("fred.agents.test_cursor_usage")

T("agent label and id", function()
  H.eq(M.AGENT_ID, "cursor")
  H.eq(M.AGENT_NAME, "Grok Build")
end)

T("parse usage summary payload", function()
  local payload = M.obj({
    membershipType = "pro",
    billingCycleEnd = "2099-01-01T00:00:00Z",
    individualUsage = M.obj({ plan = M.obj({
      totalPercentUsed = 82.5, autoPercentUsed = 100, apiPercentUsed = 100 }) }),
  })
  local limits, tier = M.parse_usage_payload(payload)
  H.eq(tier, "pro")
  H.eq(#limits, 3)
  H.eq(limits[1].label, "Monthly (billing cycle)")
  H.almost_eq(limits[1].percent, 0.825, 7)
  H.eq(limits[2].label, "Auto usage (billing cycle)")
  H.almost_eq(limits[2].percent, 1.0, 7)
  H.eq(limits[3].label, "API usage (billing cycle)")
  H.almost_eq(limits[3].percent, 1.0, 7)
end)

T("parse current period usage payload", function()
  local payload = M.obj({
    billingCycleEnd = "4102444800000",
    planUsage = M.obj({ totalPercentUsed = 100, autoPercentUsed = 100, apiPercentUsed = 100 }),
  })
  local limits, tier = M.parse_usage_payload(payload)
  H.eq(tier, "")
  H.eq(#limits, 2)
  H.almost_eq(limits[1].percent, 1.0, 7)
  H.almost_eq(limits[2].percent, 1.0, 7)
  H.eq(limits[1].resetsAt:sub(1, 19), "2100-01-01T00:00:00")
end)

T("stale fallback never silent when unauthenticated", function()
  local tmp = H.tmpdir("cursor-usage")
  local cache_dir = tmp .. "/tamlinux/agents"
  H.mkdirp(cache_dir)
  H.write(cache_dir .. "/cursor-limits.json", H.json_encode(M.obj({
    fetchedAtMs = 1700000000000,
    limits = { M.obj({ label = "Monthly (billing cycle)", percent = 0.56, resetsAt = "2099-01-01T00:00:00+00:00" }) },
  })))
  local res
  with_env({ XDG_CACHE_HOME = tmp }, function()
    local restore = stub("keyring_read", function() return M.obj({}) end)
    res = M.collect_limits(true)
    restore()
  end)
  H.eq(res.limitsStale, true)
  H.eq(res.usageStatusText, "Last known Grok Build limits")
  H.contains(res.authHelpText, "--login")
  H.ok(res.limitsUpdatedAt ~= "", "limitsUpdatedAt should be derived from fetchedAtMs")
  H.eq(#res.limits, 1)
end)

T("401 triggers refresh and retries probe", function()
  local tmp = H.tmpdir("cursor-401")
  local fresh_limits = { M.obj({ label = "Monthly (billing cycle)", percent = 1.0, resetsAt = "2099-01-01T00:00:00+00:00" }) }
  local refresh_calls, write_calls, probe_calls = {}, {}, 0
  local probe_queue = {
    M.obj({ ok = false, status = 401, helpText = "unauth" }),
    M.obj({ ok = true, limits = fresh_limits, tierLabel = "pro" }),
  }
  local res
  with_env({ XDG_CACHE_HOME = tmp }, function()
    local r1 = stub("keyring_read", function()
      return M.obj({ accessToken = "old", refreshToken = "ref" })
    end)
    local r2 = stub("refresh_access_token", function(rt)
      refresh_calls[#refresh_calls + 1] = rt
      return "new", "ref2"
    end)
    local r3 = stub("keyring_write", function(p) write_calls[#write_calls + 1] = p end)
    local r4 = stub("probe_limits", function()
      probe_calls = probe_calls + 1
      return probe_queue[probe_calls]
    end)
    res = M.collect_limits(true)
    r1(); r2(); r3(); r4()
  end)
  H.eq(refresh_calls, { "ref" })
  H.eq(#write_calls, 1)
  H.eq(write_calls[1].accessToken, "new")
  H.eq(write_calls[1].refreshToken, "ref2")
  H.eq(res.limitsStale, false)
  H.eq(res.usageStatusText, "")
  H.eq(res.tierLabel, "pro")
  H.eq(#res.limits, 1)
  H.eq(res.limits[1].percent, 1.0)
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
