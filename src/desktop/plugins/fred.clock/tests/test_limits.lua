local H = require("harness")
local source = debug.getinfo(1, "S").source:match("^@(.*)$") or "."
local tests_dir = source:match("^(.*)/[^/]*$") or "."
local plugin_dir = tests_dir:match("^(.*)/[^/]*$") or "."
local fixtures = tests_dir .. "/fixtures"
local FETCH = plugin_dir .. "/fetch-events.lua"
local MANAGE = plugin_dir .. "/manage-event.lua"
local LUAJIT = H.which("luajit") or "/usr/bin/luajit"
local T = H.suite("fred_clock_limits")

local fetch = dofile(FETCH)
local utc = fetch.zone_by_name("UTC")

local function run_fetch(cfg, out, extra, env_over)
  local argv = { LUAJIT, FETCH, "--config", cfg, "--output", out, "--no-rlimits" }
  if extra then
    for _, a in ipairs(extra) do argv[#argv + 1] = a end
  end
  local env = H.full_env({ TZ = "America/New_York" })
  if env_over then
    for k, v in pairs(env_over) do env[k] = v end
  end
  return H.run(argv, { env = env, timeout = 30 })
end

T("config caps", function()
  local tmp = H.tmpdir("clocklimits")
  local cfg, out = tmp .. "/calendars.json", tmp .. "/events.json"
  local huge = {}
  for i = 1, 2000 do huge[i] = { name = "Feed" .. i, path = "/dev/null" } end
  H.write(cfg, H.json_encode(huge))
  H.ok(#H.read(cfg) > fetch.MAX_CONFIG_BYTES, "huge config exceeds cap")
  local r = run_fetch(cfg, out)
  H.eq(r.code, 0, r.err)
  H.contains(r.err, "exceeds MAX_CONFIG_BYTES")

  H.write(cfg, '{"invalid": "dictionary"}')
  r = run_fetch(cfg, out)
  H.eq(r.code, 0, r.err)
  H.contains(r.err, "must be a JSON list")

  local many = {}
  for i = 0, fetch.MAX_FEEDS do
    many[#many + 1] = { account = "Acc" .. i, name = "Feed" .. i, path = fixtures .. "/all_day.ics" }
  end
  H.write(cfg, H.json_encode(many))
  r = run_fetch(cfg, out)
  H.eq(r.code, 0, r.err)
  H.contains(r.err, string.format("exceeds MAX_FEEDS (%d), truncating", fetch.MAX_FEEDS))
end)

T("line vevent and instance caps", function()
  local long_line = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\n"
    .. "UID:long-line@test\r\nDTSTART:20260920T100000Z\r\nDTEND:20260920T110000Z\r\n"
    .. "SUMMARY:Normal Title\r\nDESCRIPTION:" .. string.rep("A", fetch.MAX_LINE_BYTES + 100)
    .. "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
  local lines = fetch.unfold_ics(long_line)
  local found = false
  for _, l in ipairs(lines) do
    if l:sub(1, 21) == "SUMMARY:Normal Title" then found = true end
  end
  H.ok(found, "summary line survives long-line unfolding")

  local parts = { "BEGIN:VCALENDAR\r\nVERSION:2.0" }
  for i = 0, fetch.MAX_VEVENTS_PER_FEED + 4 do
    parts[#parts + 1] = string.format(
      "BEGIN:VEVENT\r\nUID:ev%d@test\r\nDTSTART:20260915T100000Z\r\nDTEND:20260915T110000Z\r\nSUMMARY:Ev%d\r\nEND:VEVENT",
      i, i)
  end
  parts[#parts + 1] = "END:VCALENDAR\r\n"
  local w_start = fetch.make_dt(fetch.timegm(2026, 9, 1), utc)
  local w_end = fetch.make_dt(fetch.timegm(2026, 9, 30), utc)
  local parsed = fetch.parse_ics_content(table.concat(parts, "\r\n"), w_start, w_end, utc)
  H.eq(#parsed, fetch.MAX_VEVENTS_PER_FEED)

  local bomb = {
    id = "bomb@test", summary = "Recurrence Bomb",
    start_dt = fetch.dt_from_wall(utc, 2026, 1, 1, 10, 0, 0),
    duration = 3600, all_day = false,
    rrule = { FREQ = "DAILY", INTERVAL = 1 }, exdates = {},
  }
  local far_end = fetch.make_dt(fetch.timegm(2030, 1, 1), utc)
  local instances = fetch.expand_event(bomb, w_start, far_end, utc)
  H.ok(#instances <= fetch.MAX_INSTANCES_PER_EVENT,
    "instance cap respected, got " .. #instances)
end)

T("rrule bombs", function()
  local w_start = fetch.make_dt(fetch.timegm(2026, 9, 1), utc)
  local w_end = fetch.make_dt(fetch.timegm(2026, 9, 30), utc)
  local bombs = {
    "FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR,SA,SU;INTERVAL=1;COUNT=999999999",
    "FREQ=DAILY;INTERVAL=0",
    "FREQ=DAILY;UNTIL=99991231T235959Z",
    "FREQ=DAILY;COUNT=" .. string.rep("9", 5000),
  }
  for _, s in ipairs(bombs) do
    local ev = {
      id = "rrule-bomb@test", summary = "Bomb Event",
      start_dt = fetch.dt_from_wall(utc, 2026, 9, 1, 10, 0, 0),
      duration = 3600, all_day = false,
      rrule = fetch.parse_rrule(s), exdates = {},
    }
    local res = fetch.expand_event(ev, w_start, w_end, utc)
    H.ok(type(res) == "table" and #res <= fetch.MAX_INSTANCES_PER_EVENT,
      "bounded for " .. s:sub(1, 40))
  end
end)

T("field truncation", function()
  local huge_desc = "https://meet.google.com/abc-defg-hij " .. string.rep("X", 1000000)
  local ics = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\n"
    .. "UID:trunc@test\r\nDTSTART:20260915T100000Z\r\nDTEND:20260915T110000Z\r\n"
    .. "SUMMARY:" .. string.rep("S", 1000) .. "\r\n"
    .. "LOCATION:" .. string.rep("L", 3000) .. "\r\n"
    .. "DESCRIPTION:" .. huge_desc .. "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
  local w_start = fetch.make_dt(fetch.timegm(2026, 9, 1), utc)
  local w_end = fetch.make_dt(fetch.timegm(2026, 9, 30), utc)
  local parsed = fetch.parse_ics_content(ics, w_start, w_end, utc)
  H.eq(#parsed, 1)
  local ev = parsed[1]
  H.ok(#ev.summary <= fetch.MAX_SUMMARY, "summary truncated")
  H.ok(#ev.location <= fetch.MAX_LOCATION, "location truncated")
  H.ok(#ev.description <= fetch.MAX_DESCRIPTION, "description truncated")
  H.eq(ev.meetingUrl, "https://meet.google.com/abc-defg-hij")
end)

T("output cap", function()
  local events = {}
  for i = 0, 999 do
    events[#events + 1] = {
      id = "ev-" .. i, summary = "Event " .. i,
      start = "2026-09-15T10:00:00", ["end"] = "2026-09-15T11:00:00",
      startTs = 1726394400 + i * 3600, endTs = 1726398000 + i * 3600,
      dateKey = "2026-09-15", endDateKey = "2026-09-15",
      timeStr = "10:00 \226\128\147 11:00", allDay = false,
      location = "Room 101", description = string.rep("D", 4000), meetingUrl = "",
      account = "A", calendar = "C", color = "#4285f4", isLocal = false,
    }
  end
  local bytes = fetch.make_payload_bytes(1726394400, events, nil)
  H.ok(#bytes <= fetch.MAX_OUTPUT_BYTES, "payload within cap: " .. #bytes)
  local parsed = H.json_decode(bytes)
  H.not_nil(parsed.events)
end)

T("cache dir refusals", function()
  local tmp = H.tmpdir("clocklimits")
  local real_dir = tmp .. "/real_target"
  H.mkdirp(real_dir)
  H.chmod("700", real_dir)
  local symlink_dir = tmp .. "/symlink_dir"
  H.symlink(real_dir, symlink_dir)
  local ok = pcall(fetch.write_private_file, symlink_dir, "events.json", "test")
  H.eq(ok, false, "symlink dir refused")

  local gw_dir = tmp .. "/group_write"
  H.mkdirp(gw_dir)
  H.chmod("700", gw_dir)
  H.chmod("777", gw_dir)
  ok = pcall(fetch.write_private_file, gw_dir, "events.json", "test")
  H.eq(ok, false, "group-writable dir refused")
  H.chmod("700", gw_dir)

  local cfg, out = tmp .. "/calendars.json", symlink_dir .. "/events.json"
  H.write(cfg, "[]")
  local r = run_fetch(cfg, out)
  H.eq(r.code, 1, r.err)
  H.contains(r.err, "error saving cache")
  H.eq(H.exists(real_dir .. "/events.json"), false)
end)

T("nofollow replace", function()
  local tmp = H.tmpdir("clocklimits")
  local decoy = tmp .. "/decoy.txt"
  H.write(decoy, "ORIGINAL_DECOY_CONTENT")
  H.symlink(decoy, tmp .. "/events.json")
  fetch.write_private_file(tmp, "events.json", '{"status": "new"}')
  H.eq(H.read(decoy), "ORIGINAL_DECOY_CONTENT")
  H.eq(H.stat_mode(tmp .. "/events.json"), "600")
end)

T("temp cleanup", function()
  local tmp = H.tmpdir("clocklimits")
  local ok = pcall(fetch.write_private_file, tmp, "events.json", 12345)
  H.eq(ok, false)
  for _, name in ipairs(H.listdir(tmp)) do
    H.ok(name:sub(-4) ~= ".tmp", "no temp files left: " .. name)
  end
end)

T("manage validation and no trigger fetch", function()
  local manage = dofile(MANAGE)
  H.eq(rawget(manage, "trigger_fetch"), nil)
  H.not_contains(H.read(MANAGE), "trigger_fetch")
  local bad = {
    { "add", "--date", "2026-02-30", "--summary", "Bad Date" },
    { "add", "--date", "invalid-date", "--summary", "Bad Date" },
    { "add", "--date", "2026-09-20", "--summary", "" },
    { "add", "--date", "2026-09-20", "--summary", string.rep("X", 600) },
    { "add", "--date", "2026-09-20", "--summary", "OK", "--start-time", "25:00" },
    { "add", "--date", "2026-09-20", "--summary", "OK", "--end-time", "10:70" },
    { "add", "--date", "2026-09-20", "--summary", "OK", "--color", "not-a-color" },
    { "delete", "--uid", "bad uid with spaces!" },
    { "delete", "--uid", "bad/slash" },
  }
  for _, args in ipairs(bad) do
    local argv = { LUAJIT, MANAGE }
    for _, a in ipairs(args) do argv[#argv + 1] = a end
    local r = H.run(argv, { env = H.full_env({}), timeout = 30 })
    H.eq(r.code, 2, H.fmt(args) .. " stderr=" .. r.err)
    H.eq(H.json_decode(r.out).status, "error")
  end
end)

-- HTTPS scenarios use a throwaway local server (test-only helper, LuaJIT+libssl).
local SERVER_LUA = [==[
local ffi = require("ffi")
ffi.cdef[[
typedef struct ssl_st SSL; typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_method_st SSL_METHOD;
const SSL_METHOD *TLS_server_method(void);
SSL_CTX *SSL_CTX_new(const SSL_METHOD *m);
int SSL_CTX_use_certificate_chain_file(SSL_CTX *c, const char *f);
int SSL_CTX_use_PrivateKey_file(SSL_CTX *c, const char *f, int t);
SSL *SSL_new(SSL_CTX *c); int SSL_set_fd(SSL *s, int fd);
void SSL_shutdown(SSL *s); void SSL_free(SSL *s); void SSL_CTX_free(SSL_CTX *c);
int SSL_accept(SSL *s); int SSL_read(SSL *s, void *b, int n); int SSL_write(SSL *s, const void *b, int n);
struct in_addr { uint32_t s_addr; };
struct sockaddr_in { unsigned short sin_family; unsigned short sin_port; struct in_addr sin_addr; unsigned char sin_zero[8]; };
struct sockaddr { unsigned short sa_family; char sa_data[14]; };
int socket(int d, int t, int p); int bind(int fd, const struct sockaddr *a, unsigned int n);
int listen(int fd, int n); int accept(int fd, struct sockaddr *a, unsigned int *n);
int getsockname(int fd, struct sockaddr *a, unsigned int *n); int close(int fd);
struct timespec { long tv_sec; long tv_nsec; };
int nanosleep(const struct timespec *r, struct timespec *rem);
unsigned short htons(unsigned short h); unsigned short ntohs(unsigned short n);
unsigned int htonl(unsigned int h);
void *memset(void *d, int c, unsigned long n);
]]
local ssl = ffi.load("ssl"); local C = ffi.C
local cert, key, portfile = arg[1], arg[2], arg[3]
local MAXF = 8 * 1024 * 1024
local ctx = ssl.SSL_CTX_new(ssl.TLS_server_method())
assert(ctx ~= nil, "SSL_CTX_new failed")
assert(ssl.SSL_CTX_use_certificate_chain_file(ctx, cert) == 1, "cert load failed")
assert(ssl.SSL_CTX_use_PrivateKey_file(ctx, key, 1) == 1, "key load failed")
local fd = C.socket(2, 1, 0); assert(fd >= 0, "socket failed")
local addr = ffi.new("struct sockaddr_in"); C.memset(addr, 0, ffi.sizeof(addr))
addr.sin_family = 2; addr.sin_port = 0; addr.sin_addr.s_addr = ffi.C.htonl(0x7f000001)
assert(C.bind(fd, ffi.cast("struct sockaddr *", addr), ffi.sizeof(addr)) == 0, "bind failed")
assert(C.listen(fd, 16) == 0, "listen failed")
local bound = ffi.new("struct sockaddr_in"); local blen = ffi.new("unsigned int[1]", ffi.sizeof(bound))
assert(C.getsockname(fd, ffi.cast("struct sockaddr *", bound), blen) == 0, "getsockname failed")
local pf = assert(io.open(portfile, "w")); pf:write(tostring(C.ntohs(bound.sin_port))); pf:close()
local function w(s, data)
  local buf = ffi.new("char[?]", #data + 1); ffi.copy(buf, data)
  local off = 0
  while off < #data do
    local n = ssl.SSL_write(s, buf + off, #data - off)
    if n <= 0 then return false end
    off = off + n
  end
  return true
end
while true do
  local cfd = C.accept(fd, nil, nil)
  if cfd >= 0 then
    local s = ssl.SSL_new(ctx)
    ssl.SSL_set_fd(s, cfd)
    if ssl.SSL_accept(s) == 1 then
      local buf = ffi.new("char[8192]")
      local n = ssl.SSL_read(s, buf, 8192)
      local req = n > 0 and ffi.string(buf, n) or ""
      local path = req:match("^GET%s+(%S+)") or "/"
      if path == "/oversized_cl" then
        local cl = MAXF + 1024
        w(s, "HTTP/1.0 200 OK\r\nContent-Type: text/calendar\r\nContent-Length: " .. cl .. "\r\n\r\n")
        w(s, "BEGIN:VCALENDAR\r\n")
        local chunk = string.rep("X", 65536); local left = cl
        while left > 0 do local c = chunk:sub(1, math.min(left, #chunk)); if not w(s, c) then break end; left = left - #c end
      elseif path == "/oversized_stream" then
        w(s, "HTTP/1.0 200 OK\r\nContent-Type: text/calendar\r\n\r\n")
        local chunk = string.rep("X", 65536); local written = 0
        while written <= MAXF + 65536 do if not w(s, chunk) then break end; written = written + #chunk end
      elseif path == "/redirect" then
        w(s, "HTTP/1.0 302 Found\r\nLocation: http://example.com/insecure.ics\r\nContent-Length: 0\r\n\r\n")
      elseif path == "/slow" then
        local ts = ffi.new("struct timespec"); ts.tv_sec = 10; ts.tv_nsec = 0
        C.nanosleep(ts, nil)
        w(s, "HTTP/1.0 200 OK\r\nContent-Length: 0\r\n\r\n")
      else
        w(s, "HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\n\r\n")
      end
    end
    ssl.SSL_shutdown(s); ssl.SSL_free(s)
  end
  C.close(cfd)
end
]==]

local function with_server(fn)
  local openssl = H.which("openssl")
  H.skip_unless(openssl, "openssl unavailable for HTTPS test server")
  local tmp = H.tmpdir("clockhttps")
  local cert, key = tmp .. "/cert.pem", tmp .. "/key.pem"
  local r = H.run({ openssl, "req", "-x509", "-newkey", "rsa:2048",
    "-keyout", key, "-out", cert, "-days", "1", "-nodes", "-subj", "/CN=localhost" },
    { timeout = 30 })
  H.eq(r.code, 0, r.err)
  local server_lua = tmp .. "/server.lua"
  local portfile = tmp .. "/port"
  H.write(server_lua, SERVER_LUA)
  local handle = H.spawn({ LUAJIT, server_lua, cert, key, portfile })
  local ok, err = pcall(function()
    H.wait_for(function()
      return H.isfile(portfile) and H.read(portfile) ~= ""
    end, H.now() + 10, "test server did not start")
    local port = H.read(portfile):match("%d+")
    fn(tonumber(port), cert, tmp)
  end)
  handle:kill()
  if not ok then error(err, 2) end
end

T("oversized remote feed", function()
  with_server(function(port, cert, tmp)
    local cfg, out = tmp .. "/calendars.json", tmp .. "/events.json"
    local now = "1791902400" -- 2026-09-15T12:00:00Z approx within window use date below
    local dr = H.run({ "/usr/bin/date", "-d", "2026-09-15 12:00:00 UTC", "+%s" })
    now = dr.out:match("%d+")
    for _, path in ipairs({ "oversized_cl", "oversized_stream" }) do
      local feeds = {
        { account = "Good", name = "Sibling", path = fixtures .. "/all_day.ics", enabled = true },
        { account = "Bad", name = "BigFeed",
          url = "https://localhost:" .. port .. "/" .. path, enabled = true },
      }
      H.write(cfg, H.json_encode(feeds))
      local r = run_fetch(cfg, out, { "--now", now }, { SSL_CERT_FILE = cert })
      H.eq(r.code, 0, r.err)
      local data = H.json_decode(H.read(out))
      H.eq(#data.events, 1, path)
      H.eq(data.events[1].calendar, "Sibling")
    end
  end)
end)

T("http and cross scheme redirect refused", function()
  local tmp = H.tmpdir("clockhttps")
  local cfg, out = tmp .. "/calendars.json", tmp .. "/events.json"
  H.write(cfg, H.json_encode({ {
    account = "Insecure", name = "HttpFeed",
    url = "http://example.com/cal.ics", enabled = true,
  } }))
  local r = run_fetch(cfg, out)
  H.eq(r.code, 0, r.err)
  H.contains(r.err, "refusing non-HTTPS")
  H.contains(r.err, "http://example.com/cal.ics")

  with_server(function(port, cert, _)
    H.write(cfg, H.json_encode({ {
      account = "Redirect", name = "RedirectFeed",
      url = "https://localhost:" .. port .. "/redirect", enabled = true,
    } }))
    local r2 = run_fetch(cfg, out, nil, { SSL_CERT_FILE = cert })
    H.eq(r2.code, 0, r2.err)
    H.contains(r2.err, "RedirectFeed")
  end)
end)

T("slow server deadline", function()
  with_server(function(port, cert, tmp)
    local cfg, out = tmp .. "/calendars.json", tmp .. "/events.json"
    local original = '{"updatedAt": 12345, "events": []}'
    H.write(out, original)
    H.write(cfg, H.json_encode({ {
      account = "Slow", name = "SlowFeed",
      url = "https://localhost:" .. port .. "/slow", enabled = true,
    } }))
    local start = H.now()
    local r = run_fetch(cfg, out, { "--deadline", "2" }, { SSL_CERT_FILE = cert })
    local elapsed = H.now() - start
    H.ok(r.code ~= 0, "deadline exit nonzero, got " .. tostring(r.code))
    H.ok(elapsed < 5, "deadline fast, elapsed " .. tostring(elapsed))
    H.eq(H.read(out), original)
  end)
end)
