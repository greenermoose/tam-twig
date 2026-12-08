local here = arg[0]:match("^(.*)/[^/]+$") or "."
local S = dofile(here .. "/check-support.lua")
local probe, runtime = assert(arg[1]), assert(arg[2])
local result = S.P.run({ probe, "--authorized" }, { timeout = 5, merge_stderr = true })
S.P.write(runtime .. "/authorized", result.stdout)
if result.code == 0 then S.P.write(runtime .. "/passed", "") end
os.exit(result.code == 0 and 0 or 1)
