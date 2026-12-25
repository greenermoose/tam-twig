-- tam-timezone without systemd, on a zone folder made here.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local S = T.suite("tam-timezone")
local command = here .. "/../tam-timezone"

local function with_zones(fn)
  T.with_tempdir(function(dir)
    local zones = dir .. "/zoneinfo"
    P.run({ "mkdir", "-p", zones .. "/America/Argentina", zones .. "/Etc", zones .. "/posix", zones .. "/right" })
    for _, name in ipairs({ "UTC", "America/New_York", "America/Argentina/Ushuaia", "Etc/GMT+5", "Factory",
      "posixrules", "localtime", "posix/UTC", "right/UTC" }) do
      P.write(zones .. "/" .. name, "TZif2\0\0\0")
    end
    P.write(zones .. "/zone.tab", "# not a zone\n")
    P.write(dir .. "/outside", "TZif2\0\0\0")
    P.run({ "ln", "-s", "UTC", zones .. "/Zulu" })
    fn(function(...) return P.run({ "env", "TAMLINUX_ZONEINFO=" .. zones, command, ... }) end, dir)
  end)
end

S.test("lists each place once and no other files", function()
  with_zones(function(run)
    local r = run("list-timezones")
    T.eq(r.code, 0, r.stderr)
    T.eq(r.stdout, "America/Argentina/Ushuaia\nAmerica/New_York\nEtc/GMT+5\nUTC\nZulu\n")
  end)
end)

S.test("says so when no zones are installed", function()
  T.with_tempdir(function(dir)
    local r = P.run({ "env", "TAMLINUX_ZONEINFO=" .. dir .. "/none", command, "list-timezones" })
    T.eq(r.code, 1)
    T.contains(r.stderr, "no time zones are installed")
    r = P.run({ "env", "TAMLINUX_ZONEINFO=" .. dir, command, "list-timezones" })
    T.eq(r.code, 1)
    T.contains(r.stderr, "no time zones are installed")
  end)
end)

S.test("refuses a name that is not a zone before asking for root", function()
  with_zones(function(run)
    for _, name in ipairs({ "", "Mars/Olympus", "../outside", "America/../../outside", "/etc/passwd", "zone.tab",
      "America", "-f", "UTC\nx", "UTC|x" }) do
      local r = run("set-timezone", name)
      T.eq(r.code, 1, name)
      T.contains(r.stderr, "there is no time zone")
    end
  end)
end)

S.test("a copy that is not installed never asks for root", function()
  with_zones(function(run)
    local r = run("set-timezone", "America/New_York")
    T.eq(r.code, 1)
    T.contains(r.stderr, "refusing to run")
  end)
end)

S.test("takes only its two verbs", function()
  with_zones(function(run)
    for _, words in ipairs({ {}, { "status" }, { "set-timezone" }, { "list-timezones", "x" },
      { "set-timezone", "UTC", "x" } }) do
      T.eq(run(table.unpack(words)).code, 2)
    end
  end)
end)
return S
