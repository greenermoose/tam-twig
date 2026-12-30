local T = require("tam_test")
local P = require("tam_test.process")
local suite = T.suite("sleep choice")
local cases = {
    { "hibernate available", "yes", false, "--check-inhibitors=yes suspend-then-hibernate" },
    { "hibernate not applicable", "na", false, "--check-inhibitors=yes suspend" },
    { "hibernate unavailable", "no", false, "--check-inhibitors=yes suspend" },
    { "hibernate query fails", "fail", false, "--check-inhibitors=yes suspend" },
    { "stay awake", "yes", true },
    { "blocked by inhibitor", "yes", false, nil, "sleep:idle" },
    { "inhibitor query fails", "yes", false, nil, "fail" },
    { "lock fails", "yes", false, nil, "", "1" },
    { "openrc", "na", false, "loginctl suspend", "", "0", "openrc" },
    { "openrc blocked by inhibitor", "na", false, nil, "sleep:idle", "0", "openrc" },
    { "runit", "na", false, "loginctl suspend", "", "0", "runit" },
    { "runit blocked by inhibitor", "na", false, nil, "sleep:idle", "0", "runit" },
    { "runit stay awake", "na", true, nil, "", "0", "runit" },
    { "runit lock fails", "na", false, nil, "", "1", "runit" },
}

local tools = {
    busctl = [[
if arg[#arg] == "BlockWeakInhibited" and (os.getenv("TAM_SESSION_INIT") or "") ~= "" then os.exit(1) end
local value = os.getenv(arg[1] == "get-property" and "BLOCKED" or "CAN")
if value == "fail" then os.exit(1) end
print(('s "%s"'):format(value))
]],
    systemctl = [[
local f = assert(io.open(os.getenv("CALLED"), "w"))
assert(f:write(table.concat(arg, " "), "\n"))
assert(f:close())
]],
    loginctl = [[
local f = assert(io.open(os.getenv("CALLED"), "w"))
assert(f:write("loginctl ", table.concat(arg, " "), "\n"))
assert(f:close())
]],
    logger = 'io.read("*a")\n',
    ["tam-system-sleep-lock"] = 'os.exit(tonumber(os.getenv("LOCK_STATUS")))\n',
}
for _, case in ipairs(cases) do
    suite.test(case[1], function()
        T.with_tempdir(function(dir)
            local bin = dir .. "/bin"
            local state = dir .. "/state/tamlinux"
            T.eq(P.run({ "mkdir", "-p", bin, state }).code, 0)
            for name, code in pairs(tools) do
                local path = bin .. "/" .. name
                P.write(path, "#!/usr/bin/env lua5.5\n" .. code)
                T.eq(P.run({ "chmod", "+x", path }).code, 0)
            end
            if case[3] then P.write(state .. "/stay-awake", "") end
            local called = dir .. "/called"
            P.run({ "bash", "./tam-suspend-unless-stay-awake" }, { env = {
                CAN = case[2], BLOCKED = case[5] or "", LOCK_STATUS = case[6] or "0",
                CALLED = called, XDG_STATE_HOME = dir .. "/state", TAMLINUX_STAY_AWAKE_FILE = "", TAM_SESSION_INIT = case[7] or "",
                PATH = bin .. ":" .. os.getenv("PATH"),
            } })
            if case[4] then
                T.eq(P.read(called), case[4] .. "\n")
            else
                T.eq(P.run({ "test", "-e", called }).code, 1)
            end
        end)
    end)
end

return suite
