--- Check shadow evidence accounting for recorded compositor trials.
local H = require("harness")

local ROOT = H.ROOT
local DRIVER = ROOT .. "/tests/lua/shadow_driver.py"

local T = H.suite("test_protocol_shadow")

local IDENTITY = string.rep("a", 64)
local REVISION = string.rep("b", 40)

local consts = nil
local function C()
  if not consts then
    consts = sh({ op = "consts" })
  end
  return consts
end

function sh(prog)
  local r = H.run({ "python3", "-I", DRIVER }, {
    env = { SHADOW_DESKTOP_DIR = ROOT .. "/src/desktop",
      PATH = os.getenv("PATH") or "/usr/bin" },
    input = H.json_encode(prog), timeout = 60 })
  H.eq(r.code, 0, r.err .. r.out)
  local emitted = nil
  for line in (r.out .. "\n"):gmatch("(.-)\n") do
    if line:sub(1, 8) == "__EMIT__" then emitted = H.json_decode(line:sub(9)) end
  end
  H.not_nil(emitted, "driver emitted nothing: " .. r.out)
  return emitted
end

local function entry(number, when, status, identity, invocation)
  status = status or "equal"
  identity = identity or IDENTITY
  invocation = invocation or "one"
  local payload = { schema = 1, identity = identity, revision = REVISION,
    sequence = number + 1, comparisons = number + 1, status = status,
    differences = status == "equal" and {} or { "workspaces" },
    problems = {}, outputs = 3, workspaces = 4 }
  return {
    __CURSOR = tostring(number),
    __REALTIME_TIMESTAMP = string.format("%.0f", when * 1000000),
    _BOOT_ID = "boot",
    _SYSTEMD_INVOCATION_ID = invocation,
    MESSAGE = "qml: " .. C().marker .. H.json_encode(payload),
  }
end

local function entry_json(number, when, status, identity, invocation)
  return H.json_encode(entry(number, when, status, identity, invocation))
end

local S
local function setup()
  local tmp = H.tmpdir("shadow")
  S = { path = tmp .. "/evidence.sqlite3" }
  local r = sh({ op = "database", path = S.path })
  H.eq(r.ok, true, r.message)
end

local function insert_list(rows)
  -- chunked: one driver call per two thousand rows
  local i = 1
  while i <= #rows do
    local chunk = {}
    for j = i, math.min(i + 1999, #rows) do chunk[#chunk + 1] = rows[j] end
    local r = sh({ op = "insert_records", db = S.path, rows = chunk })
    H.eq(r.ok, true, r.message)
    i = i + 2000
  end
end

local function insert(...)
  insert_list({ ... })
end

local function complete_trial()
  local rows = {}
  for i = 0, 14 * 24 * 60 do
    rows[#rows + 1] = entry_json(i, 1000 + i * 60)
  end
  insert_list(rows)
  local events = {}
  for _, kind in ipairs(C().kinds) do
    for i = 0, 2 do
      events[#events + 1] = { kind, 1100 + i * 120, 1110 + i * 120, IDENTITY, "observed" }
    end
  end
  local r = sh({ op = "insert_events", db = S.path, events = events })
  H.eq(r.ok, true, r.message)
end

local function summarize(now)
  local r = sh({ op = "summarize", db = S.path, now = now })
  H.eq(r.ok, true, r.message)
  return r.result
end

T("complete period needs time health and all events", function()
  setup()
  complete_trial()
  local result = summarize(1000 + 14 * 86400)
  H.eq(result.readyForAuthority, true, H.fmt(result))
  local expected = {}
  for _, kind in ipairs(C().kinds) do expected[kind] = 3 end
  H.eq(result.events, expected)
  H.eq(summarize(1000 + 14 * 86400 + 181).readyForAuthority, false)
end)

T("difference cannot be hidden by later agreement", function()
  setup()
  complete_trial()
  local row = entry(100, 7000, "different")
  sh({ op = "update_payload", db = S.path, cursor = "100",
    row = H.json_encode(row) })
  local result = summarize(1000 + 14 * 86400)
  H.eq(result.readyForAuthority, false)
  H.eq(result.nonEqualRecords, 1)
end)

T("code change and restart period", function()
  setup()
  insert(entry_json(0, 1000), entry_json(1, 2000, "equal", string.rep("c", 64)),
    entry_json(2, 3000))
  local result = summarize(3000)
  H.eq(result.firstEqual, 3000)
  H.eq(result.observedDays, 0)
end)

T("logging gap needs supported sleep or boot note", function()
  setup()
  insert(entry_json(0, 1000), entry_json(1, 1060), entry_json(2, 5000, "equal", nil, "two"))
  H.eq(summarize(5000).unexplainedGapCount, 1)
  local r = sh({ op = "insert_events", db = S.path, events = {
    { "suspend-resume", 1100, 4980, IDENTITY, "observed sleep" },
  } })
  H.eq(r.ok, true, r.message)
  H.eq(summarize(5000).unexplainedGapCount, 0)
end)

T("overlapping or unsupported notes do not inflate coverage", function()
  setup()
  local rows = {}
  for i = 0, 9 do rows[#rows + 1] = entry_json(i, 1000 + i * 60) end
  insert_list(rows)
  local r = sh({ op = "insert_events", db = S.path, events = {
    { "workspace-move", 1100, 1200, IDENTITY, "observation" },
    { "workspace-move", 1150, 1250, IDENTITY, "observation" },
    { "workspace-move", 3000, 3010, IDENTITY, "observation" },
  } })
  H.eq(r.ok, true, r.message)
  local result = summarize(4000)
  H.eq(result.events["workspace-move"], 1)
  H.eq(result.unsupportedEvents, 1)
end)

T("collector retries are idempotent and failure is atomic", function()
  setup()
  local rows = { entry(0, 1000), entry(1, 1060) }
  local function rowjson(r) return H.json_encode(r) end
  local writes = { rowjson(rows[1]) .. "\n" .. rowjson(rows[2]) .. "\n" }
  local r = sh({ op = "collect_sequence", db = S.path, steps = {
    { write = writes[1], code = 0 },
    { write = writes[1], code = 0 },
    { write = writes[1] .. H.json_encode(
      { __CURSOR = "2", __REALTIME_TIMESTAMP = "1120000", _BOOT_ID = "boot",
        _SYSTEMD_INVOCATION_ID = "one", MESSAGE = C().marker .. "{}" }) .. "\n",
      code = 0 },
  } })
  H.eq(r.ok, true, r.message)
  H.eq(r.outcomes[1].result, 2)
  H.eq(r.outcomes[2].result, 0)
  H.eq(r.outcomes[3].error, "ValueError")
  H.eq(r.count, 2)
end)

T("collector treats no match as empty and fails on real errors", function()
  setup()
  local r = sh({ op = "collect_sequence", db = S.path, steps = {
    { code = 1, stderr = "" },
  } })
  H.eq(r.outcomes[1].result, 0)
  r = sh({ op = "collect_sequence", db = S.path, steps = {
    { code = 1, stderr = "Failed to parse timestamp", raise_called_process = true },
  } })
  H.eq(r.outcomes[1].error, "CalledProcessError")
  r = sh({ op = "collect_sequence", db = S.path, steps = {
    { write = "{}\n", code = 1, stderr = "" },
  } })
  H.eq(r.outcomes[1].error, "CalledProcessError")
  r = sh({ op = "collect_sequence", db = S.path, steps = {
    { code = 2, stderr = "" },
  } })
  H.eq(r.outcomes[1].error, "CalledProcessError")
end)

T("missing identity invalid counters and symlink are rejected", function()
  setup()
  local marker = C().marker
  for _, c in ipairs({ { "identity", "development" }, { "outputs", true }, { "status", "equal" } }) do
    local row = entry(0, 1000, "different")
    local payload = H.json_decode(row.MESSAGE:sub(#marker + 6))
    payload[c[1]] = c[2]
    row.MESSAGE = "qml: " .. marker .. H.json_encode(payload)
    local r = sh({ op = "parse_record", row = H.json_encode(row) })
    H.eq(r.ok, false, c[1])
    H.eq(r.error, "ValueError", c[1])
  end
  local link = S.path:match("^(.*)/[^/]*$") .. "/link.sqlite3"
  H.symlink(S.path, link)
  local r = sh({ op = "database", path = link })
  H.eq(r.ok, false)
  H.eq(r.error, "ValueError")
end)

T("timezone is required", function()
  local r = sh({ op = "timestamp", s = "2026-10-09T12:00:00" })
  H.eq(r.ok, false)
  H.eq(r.error, "ValueError")
end)

T("journal binary color messages are decoded and checked", function()
  setup()
  local row = entry(0, 1000)
  local rowjson = H.json_encode(row)
  local esc = string.char(27)
  local raw = {}
  local prefix = esc .. "[34m DEBUG" .. esc .. "[0m "
  for i = 1, #prefix do raw[#raw + 1] = prefix:byte(i) end
  for i = 1, #row.MESSAGE do raw[#raw + 1] = row.MESSAGE:byte(i) end
  row.MESSAGE = raw
  local r = sh({ op = "parse_compare", row_a = rowjson,
    row_b = H.json_encode(row) })
  H.eq(r.ok, true, r.message)
  H.eq(r.equal, true)
  local big = {}
  for i = 1, 4097 do big[i] = 0 end
  for _, invalid in ipairs({ { true }, { 256 }, { -1 }, { "text" }, { 255 }, big }) do
    row.MESSAGE = invalid
    r = sh({ op = "parse_record", row = H.json_encode(row) })
    H.eq(r.ok, false, H.fmt(invalid):sub(1, 20))
    H.eq(r.error, "ValueError", H.fmt(invalid):sub(1, 20))
  end
end)

T("dropped difference is detected even between healthy heartbeats", function()
  setup()
  insert(entry_json(0, 1000), entry_json(2, 1060))
  local result = summarize(1060)
  H.eq(result.sequenceGaps, 1)
  local found = false
  for _, b in ipairs(result.blockers or {}) do
    if b:find("missing or reordered journal sequences", 1, true) then found = true end
  end
  H.ok(found, H.fmt(result.blockers))
end)
