-- Lua tests for tam-agent-usage-claude (no Python predecessor for this file).
-- Covers transcript scan, plan labels, utilization scaling, scoped limits
-- via a fake curl, and the expired-token cache fallback.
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
local M = assert(loadfile(BIN .. "/tam-agent-usage-claude"))()
local T = H.suite("fred.agents.test_claude_usage")

T("scan projects counts today usage and dedupes messages", function()
  local tmp = H.tmpdir("claude-scan")
  local proj = tmp .. "/projects/p1"
  H.mkdirp(proj)
  local today = os.date("%Y-%m-%d")
  local function entry(mid, ts, usage)
    return H.json_encode(M.obj({
      type = "assistant", timestamp = ts, sessionId = "s1",
      message = M.obj({ id = mid, role = "assistant", model = "claude-x",
        usage = M.obj(usage) }),
    }))
  end
  local u = { input_tokens = 100, output_tokens = 10, cache_read_input_tokens = 5, cache_creation_input_tokens = 2 }
  H.write(proj .. "/a.jsonl", table.concat({
    entry("m1", today .. "T10:00:00Z", u),
    entry("m1", today .. "T10:00:00Z", u), -- duplicate id: counted once
    entry("m2", today .. "T11:00:00Z", { input_tokens = 50, output_tokens = 5 }),
    H.json_encode(M.obj({ type = "user", message = M.obj({ usage = M.obj(u) }) })),
    "not json",
  }, "\n") .. "\n")
  local stats = M.scan_projects(tmp .. "/projects")
  H.eq(stats.totalPrompts, 2)
  H.eq(stats.todayPrompts, 2)
  H.eq(stats.todaySessions, 1)
  H.eq(stats.todayTotalTokens, 117 + 55)
  H.eq(stats.modelUsage["claude-x"].inputTokens, 150)
  H.eq(stats.activeDays, 1)
end)

T("plan label from tier and subscription", function()
  H.eq(M._plan_label("rate_limit_tier_max_20x", ""), "Max 20x")
  H.eq(M._plan_label("", "pro"), "Pro")
  H.eq(M._plan_label("", ""), "")
end)

T("normalize utilization percent scale", function()
  H.eq(M._normalize_utilization("37%", true), 0.37)
  H.eq(M._normalize_utilization(1.0, true), 0.01)
  H.eq(M._normalize_utilization(0.5, false), 0.5)
  H.eq(M._normalize_utilization("bad", true), -1.0)
  H.eq(M._normalize_utilization(nil, true), -1.0)
end)

T("oauth login reads token expiry and plan", function()
  local tmp = H.tmpdir("claude-oauth")
  H.write(tmp .. "/.credentials.json", H.json_encode(M.obj({
    claudeAiOauth = M.obj({ accessToken = "tok-1", expiresAt = 9999999999999,
      rateLimitTier = "max_5x", subscriptionType = "max" }),
  })))
  local token, expires, plan = M.oauth_login(tmp)
  H.eq(token, "tok-1")
  H.eq(expires, 9999999999999)
  H.eq(plan, "Max 5x")
  local t2, e2, p2 = M.oauth_login(tmp .. "/missing")
  H.eq(t2, ""); H.eq(e2, 0); H.eq(p2, "")
end)

local function make_fake_curl(bin_dir, body_path, status)
  H.mkdirp(bin_dir)
  local curl = bin_dir .. "/curl"
  H.write(curl, "#!/bin/sh\n"
    .. "hdr=''\n"
    .. "prev=''\n"
    .. "for a in \"$@\"; do\n"
    .. "  if [ \"$prev\" = '-D' ]; then hdr=\"$a\"; fi\n"
    .. "  prev=\"$a\"\n"
    .. "done\n"
    .. "[ -n \"$hdr\" ] && : > \"$hdr\"\n"
    .. "cat '" .. body_path .. "'\n"
    .. "printf '\\n" .. tostring(status or 200) .. "\\n'\n"
    .. "exit 0\n")
  H.chmod("755", curl)
end

T("probe limits parses buckets and scoped windows via curl", function()
  local tmp = H.tmpdir("claude-probe")
  local body_path = tmp .. "/body.json"
  local payload = M.obj({
    five_hour = M.obj({ utilization = 37, resets_at = "2099-01-01T00:00:00Z" }),
    seven_day = M.obj({ utilization = 1, resets_at = "2099-01-02T00:00:00Z" }),
    limits = {
      M.obj({ kind = "weekly_scoped", percent = 50, resets_at = "2099-01-03T00:00:00Z",
        scope = M.obj({ model = M.obj({ display_name = "Opus" }) }) }),
    },
  })
  H.write(body_path, H.json_encode(payload))
  local bin = tmp .. "/bin"
  make_fake_curl(bin, body_path, 200)
  with_env({ PATH = bin .. ":/usr/bin" }, function()
    local result = M.probe_limits("tok")
    H.eq(result.ok, true)
    H.eq(#result.limits, 3)
    H.eq(result.limits[1].label, "Session (5-hour)")
    H.almost_eq(result.limits[1].percent, 0.37, 7)
    H.eq(result.limits[2].label, "Weekly (7-day)")
    H.almost_eq(result.limits[2].percent, 0.01, 7)
    H.eq(result.limits[3].title, "Opus Weekly")
    H.almost_eq(result.limits[3].percent, 0.5, 7)
  end)
end)

T("expired token shows cached limits with explanation", function()
  local tmp = H.tmpdir("claude-expired")
  local cache_dir = tmp .. "/tamlinux/agents"
  H.mkdirp(cache_dir)
  H.write(cache_dir .. "/claude-limits.json", H.json_encode(M.obj({
    fetchedAtMs = 1700000000000,
    limits = { M.obj({ label = "Weekly (7-day)", percent = 0.4, resetsAt = "2099-01-01T00:00:00+00:00" }) },
  })))
  with_env({ XDG_CACHE_HOME = tmp }, function()
    local result = M.collect_limits("tok", 1, false)
    H.eq(#result.limits, 1)
    H.eq(result.usageStatusText, "Sign-in expired")
    H.contains(result.authHelpText, "last known limits")
  end)
  with_env({ XDG_CACHE_HOME = tmp }, function()
    local result = M.collect_limits("", 0, false)
    H.eq(#result.limits, 1)
    H.eq(result.usageStatusText, "Waiting for auth")
  end)
end)

T("stats cache fallback when no transcripts", function()
  local tmp = H.tmpdir("claude-fallback")
  local today = os.date("%Y-%m-%d")
  local start_ms = os.time({ year = tonumber(today:sub(1, 4)), month = tonumber(today:sub(6, 7)),
    day = tonumber(today:sub(9, 10)), hour = 12, min = 0, sec = 0 }) * 1000
  H.write(tmp .. "/stats-cache.json", H.json_encode(M.obj({
    totalMessages = 42, totalSessions = 7,
    dailyModelTokens = { M.obj({ date = today, tokensByModel = M.obj({ ["claude-x"] = 100 }) }) },
    dailyActivity = {
      M.obj({ date = "2026-01-01", messageCount = 3 }),
      M.obj({ date = "2026-01-02", messageCount = 0 }),
    },
    modelUsage = M.obj({}),
  })))
  H.write(tmp .. "/history.jsonl", H.json_encode(M.obj({
    timestamp = start_ms, sessionId = "hs1" })) .. "\n")
  local stats = M.stats_cache_fallback(tmp)
  H.eq(stats.totalPrompts, 42)
  H.eq(stats.todayTotalTokens, 100)
  H.eq(stats.todayPrompts, 1)
  H.eq(stats.activeDates, { "2026-01-01" })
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
