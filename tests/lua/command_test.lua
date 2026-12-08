local T = require("tam_test")
local P = require("tam_test.process")
local H = require("harness")
local M = { T = T, P = P, H = H }

function M.checked(argv, opts)
  local result = P.run(argv, opts)
  T.eq(result.code, 0, table.concat(argv, " ") .. "\n" .. result.stderr)
  return result.stdout
end

return M
