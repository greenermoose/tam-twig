--- Command sources for tests that mix tam-twig and tam-stem commands.
--- The graphical-session commands live here (D303); the workstation
--- commands they call stay in tam-stem, found as a sibling checkout or
--- through TAM_STEM_DIR. Both install into one prefix at runtime.
local H = require("harness")

local M = {}

-- The tam-stem checkout: TAM_STEM_DIR, or the sibling of this repository.
function M.stem()
  local stem = os.getenv("TAM_STEM_DIR")
  if not stem or stem == "" then stem = H.ROOT .. "/../tam-stem" end
  return stem
end

function M.dirs()
  return { H.ROOT .. "/src/commands", M.stem() .. "/src/commands" }
end

-- The source script or compiled binary of a command, from tam-twig first, then tam-stem.
function M.path(name)
  for _, dir in ipairs(M.dirs()) do
    local built = dir .. "/" .. name .. "/build/" .. name
    if H.isfile(built) then return built end
    local exe = dir .. "/" .. name .. "/" .. name
    if H.isfile(exe) then return exe end
  end
  error("command source not found: " .. name, 2)
end

-- Every command directory name with a script of the same name, twig first.
-- The checkouts do not change during a run, so the scan happens once.
local each_cache
function M.each()
  if not each_cache then each_cache = M.scan() end
  local out = {}
  for i, command in ipairs(each_cache) do out[i] = { name = command.name, exe = command.exe } end
  return out
end

function M.scan()
  local seen, out = {}, {}
  for _, dir in ipairs(M.dirs()) do
    if H.isdir(dir) then
      for _, name in ipairs(H.listdir(dir)) do
        local built = dir .. "/" .. name .. "/build/" .. name
        local exe = H.isfile(built) and built or (dir .. "/" .. name .. "/" .. name)
        if not seen[name] and H.isfile(exe) then
          seen[name] = true
          out[#out + 1] = { name = name, exe = exe }
        end
      end
    end
  end
  return out
end

return M
