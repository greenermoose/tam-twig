-- Lua port of test_muse_usage.py.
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
local M = assert(loadfile(BIN .. "/tam-agent-usage-muse"))()
local T = H.suite("fred.agents.test_muse_usage")

T("scan sessions and exhausted quota", function()
  local tmp = H.tmpdir("muse-usage")
  local now_us = math.floor(ffi.os == "Linux" and os.time() or os.time()) * 1000000
  -- Use current epoch microseconds via os.time (seconds precision is enough:
  -- recorded_at ordering and today-bucket are what the assertions use).
  now_us = os.time() * 1000000
  local sdir = tmp .. "/muse/sessions/2026/12/03/sess-1"
  H.mkdirp(sdir)
  local function line(t)
    return H.json_encode(M.obj(t))
  end
  local lines = {
    line({ recorded_at = now_us - 3000, payload_type = "runtime.user_intent.accepted",
      payload = M.obj({}) }),
    line({ recorded_at = now_us - 2000, payload_type = "runtime.session",
      payload = M.obj({ event = M.obj({ kind = "model_completed", model = "muse-spark-1.3",
        usage = M.obj({ input_tokens = 50000, cache_read_tokens = 40000, cache_write_tokens = 0,
          cached_tokens = 40000, output_tokens = 500, reasoning_tokens = 200 }) }) }) }),
    line({ recorded_at = now_us - 1000, payload_type = "runtime.session",
      payload = M.obj({ event = M.obj({ kind = "model_failure_terminal_intent",
        reason = "API error 429 [request_id=abc]: Subscription quota exhausted. Your usage window resets at 2099-01-01T00:00:00Z. (rate_limit_error)" }) }) }),
  }
  H.write(sdir .. "/session.jsonl", table.concat(lines, "\n") .. "\n")
  with_env({ XDG_DATA_HOME = tmp, XDG_CACHE_HOME = tmp }, function()
    local stats = M.scan_muse_sessions()
    H.eq(stats.totalPrompts, 1)
    H.eq(stats.todayPrompts, 1)
    H.eq(stats.totalSessions, 1)
    local bucket = stats.modelUsage["muse-spark-1.3"]
    H.eq(bucket.inputTokens, 10000)
    H.eq(bucket.cacheReadInputTokens, 40000)
    H.eq(bucket.outputTokens, 500)
    H.eq(stats.todayTotalTokens, 50500)
    local orig = M.probe_muse_usage
    M.probe_muse_usage = function()
      return M.obj({ ok = false, retry = false, reason = "server_sent_no_usage", helpText = "no usage" })
    end
    local limits = M.collect_limits(stats, true)
    M.probe_muse_usage = orig
    H.eq(#limits.limits, 1)
    H.eq(limits.limits[1].label, "Allowance")
    H.eq(limits.limits[1].percent, 1.0)
    H.ok(limits.limits[1].resetsAt:sub(1, 19) == "2099-01-01T00:00:00", limits.limits[1].resetsAt)
    H.eq(limits.limitsStale, false)
  end)
end)

T("parse allowance windows", function()
  local limits, tier = M.parse_allowance(M.obj({
    plan = "pro",
    windows = {
      M.obj({ label = "Session", usedPercent = 42, resetsAt = "2099-01-01T05:00:00Z" }),
      M.obj({ label = "Weekly", usedPercent = 18, resetsAt = "2099-01-07T00:00:00Z" }),
    },
  }))
  H.eq(tier, "pro")
  H.eq(#limits, 2)
  H.almost_eq(limits[1].percent, 0.42, 7)
  H.almost_eq(limits[2].percent, 0.18, 7)
end)

T("json_decode handles null fields", function()
  local v, e = M.json_decode('{"hint":null,"reason":null,"allowance":{"tier":"pro"}}')
  H.ok(e == nil, tostring(e))
  H.eq(v.hint, M.JSON_NULL)
  H.eq(v.allowance.tier, "pro")
end)

T("parse allowance live muse shape", function()
  local limits, tier = M.parse_allowance(M.json_decode(
    '{"tier":"Muse Code Everyday Usage",'
    .. '"window":{"usedPercent":3,"resetsAtMs":1797302539000},'
    .. '"weekly":{"usedPercent":1,"resetsAtMs":1797811200000}}'))
  H.eq(tier, "Muse Code Everyday Usage")
  H.eq(#limits, 2)
  H.eq(limits[1].label, "Session")
  H.almost_eq(limits[1].percent, 0.03, 7)
  H.ok(limits[1].resetsAt ~= "", "session resetsAt populated")
  H.eq(limits[2].label, "Weekly")
  H.almost_eq(limits[2].percent, 0.01, 7)
  H.ok(limits[2].resetsAt ~= "", "weekly resetsAt populated")
end)

return T
