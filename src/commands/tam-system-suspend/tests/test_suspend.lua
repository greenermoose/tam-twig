-- Every command that could lock or sleep is replaced. PATH holds nothing else.
local T = require("tam_test")
local P = require("tam_test.process")
local suite = T.suite("tam-system-suspend")

local RECORDER = [=[#!/bin/bash
name=${0##*/}
printf '%s\n' "$name${*:+ $*}" >>"$TEST_LOG"
if [[ $name == busctl ]]; then
  if [[ $CAN == fail ]]; then exit 1; fi
  printf 's "%s"\n' "$CAN"
fi
if [[ $name == "${TEST_FAIL:-}" ]]; then exit 1; fi
]=]
local QUERY = "busctl call org.freedesktop.login1 /org/freedesktop/login1 org.freedesktop.login1.Manager CanSuspendThenHibernate\n"
local LOCK = "tam-system-sleep-lock\n"
local STH = "suspend-then-hibernate"

for _, c in ipairs({
  { "systemd suspend", {}, {}, LOCK .. "systemctl suspend\n", 0 },
  { "systemd hibernate", { "hibernate" }, {}, LOCK .. "systemctl hibernate\n", 0 },
  { "systemd suspend then hibernate", { STH }, { CAN = "yes" }, QUERY .. LOCK .. "systemctl " .. STH .. "\n", 0 },
  { "query failure keeps the request", { STH }, { CAN = "fail" }, QUERY .. LOCK .. "systemctl " .. STH .. "\n", 0 },
  { "openrc suspend", {}, { TAM_SESSION_INIT = "openrc" }, LOCK .. "loginctl suspend\n", 0 },
  { "openrc without hibernation", { STH }, { TAM_SESSION_INIT = "openrc", CAN = "na" }, QUERY .. LOCK .. "loginctl suspend\n", 0 },
  { "runit suspend", {}, { TAM_SESSION_INIT = "runit" }, LOCK .. "loginctl suspend\n", 0 },
  { "runit without hibernation", { STH }, { TAM_SESSION_INIT = "runit", CAN = "na" }, QUERY .. LOCK .. "loginctl suspend\n", 0 },
  { "runit hibernate", { "hibernate" }, { TAM_SESSION_INIT = "runit" }, LOCK .. "loginctl hibernate\n", 0 },
  { "runit no lock, no sleep", {}, { TAM_SESSION_INIT = "runit", TEST_FAIL = "tam-system-sleep-lock" }, LOCK, 1 },
  { "runit refusal is reported", {}, { TAM_SESSION_INIT = "runit", TEST_FAIL = "loginctl" },
    LOCK .. "loginctl suspend\ntam-osd -i suspend -m Could not suspend -d 5000\n", 1 },
  { "no lock, no sleep", {}, { TEST_FAIL = "tam-system-sleep-lock" }, LOCK, 1 },
  { "refusal is reported", {}, { TAM_SESSION_INIT = "openrc", TEST_FAIL = "loginctl" },
    LOCK .. "loginctl suspend\ntam-osd -i suspend -m Could not suspend -d 5000\n", 1 },
  { "unknown action", { "reboot" }, {}, "", 2 },
}) do
  suite.test(c[1], function()
    T.with_tempdir(function(dir)
      local bin, log = dir .. "/bin", dir .. "/log"
      P.run({ "mkdir", bin })
      P.write(log, "")
      for _, name in ipairs({ "busctl", "systemctl", "loginctl", "tam-osd", "tam-system-sleep-lock" }) do
        P.write(bin .. "/" .. name, RECORDER)
        T.eq(P.run({ "chmod", "+x", bin .. "/" .. name }).code, 0)
      end
      local env = { PATH = bin, TEST_LOG = log }
      for k, v in pairs(c[3]) do env[k] = v end
      local argv = { "/bin/bash", "./tam-system-suspend" }
      for _, a in ipairs(c[2]) do argv[#argv + 1] = a end
      T.eq(P.run(argv, { env = env, clear_env = true, timeout = 10 }).code, c[5])
      T.eq(P.read(log), c[4])
    end)
  end)
end

return suite
