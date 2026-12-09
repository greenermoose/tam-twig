-- Lua port of test_no_omarchy.py: fred.monitor must not depend on omarchy layers.
local H = require("harness")

local suite_src = debug.getinfo(1, "S").source:match("^@(.*)$")
local TEST_DIR = suite_src:match("^(.*)/[^/]*$") or "."
local ROOT = os.getenv("TAM_BOUNDARY_ROOT") or (TEST_DIR .. "/..")
local T = H.suite("fred.monitor.test_no_omarchy")

local SKIP_DIRS = { [".git"] = true, docs = true, tests = true, upstream = true, __pycache__ = true, node_modules = true }
local SKIP_SUFFIXES = { [".md"] = true, [".png"] = true, [".svg"] = true, [".jpg"] = true, [".ics"] = true }
local SKIP_NAMES = { LICENSE = true }

local function file_suffix(name)
  local ext = name:match("(%.[^/%.]+)$")
  return ext
end

local function shipped_files(root)
  local out = {}
  local f = io.popen("find " .. H.q(root) .. " -type f -print 2>/dev/null")
  local all = {}
  for line in f:lines() do all[#all + 1] = line end
  f:close()
  table.sort(all)
  for _, path in ipairs(all) do
    local rel = path:sub(#root + 2)
    local skip = false
    for dir in rel:gmatch("([^/]+)/") do
      if SKIP_DIRS[dir] then skip = true end
    end
    local name = rel:match("[^/]+$")
    if not skip and not SKIP_NAMES[name] and not SKIP_SUFFIXES[file_suffix(name)] then
      out[#out + 1] = { path = path, rel = rel }
    end
  end
  return out
end

-- Lua-pattern equivalents of the Python FORBIDDEN regex alternatives.
local FORBIDDEN_PATTERNS = {
  "omarchy%-%w",                       -- omarchy-<alnum>
  "/usr/share/omarchy",
  "OMARCHY_[A-Z]",
  "/omarchy/",
  '["\']omarchy["\']%s*/',
  "/%.cache/fred%.clock", "/%.cache/fred%.tides", "/%.cache/fred%.weather", "/%.cache/fred%.sysinfo",
  "/%.config/fred%.clock", "/%.config/fred%.tides", "/%.config/fred%.weather", "/%.config/fred%.sysinfo",
  '["\']fred%.monitor["\']', '["\']fred%.sysinfo["\']',
}
local function line_forbidden(line)
  for _, pat in ipairs(FORBIDDEN_PATTERNS) do
    if line:find(pat) then
      if pat == '["\']fred%.monitor["\']' or pat == '["\']fred%.sysinfo["\']' then
        -- Python: only when joined with a preceding comma-close or slash.
        if line:find("join%(", 1, true) or line:find("/", 1, true) then return true end
      else
        return true
      end
    end
  end
  return false
end

local function offenders(root, allowed)
  allowed = allowed or {}
  local found = {}
  for _, item in ipairs(shipped_files(root)) do
    local f = io.open(item.path, "rb")
    if f then
      local data = f:read("*a") or ""; f:close()
      local lineno = 0
      for line in (data .. "\n"):gmatch("(.-)\n") do
        lineno = lineno + 1
        local trimmed = line:gsub("^%s+", "")
        local is_comment = trimmed:sub(1, 2) == "//" or trimmed:sub(1, 1) == "#"
          or trimmed:sub(1, 2) == "/*" or trimmed:sub(1, 1) == "*"
        if not is_comment then
          local check = line
          for _, pair in ipairs(allowed) do
            if pair[1] == item.rel then check = check:gsub(pair[2], "") end
          end
          if line_forbidden(check) then
            found[#found + 1] = string.format("%s:%d: %s", item.rel, lineno, trim_line(line))
          end
        end
      end
    end
  end
  return found
end

function trim_line(s) return (tostring(s):gsub("^%s+", ""):gsub("%s+$", "")) end
function offenders_for_test(root, allowed) return offenders(root, allowed) end

local ALLOWED = {}

T("no omarchy reference outside comments", function()
  local found = offenders(ROOT, ALLOWED)
  H.eq(found, {}, "Omarchy references:\n" .. table.concat(found, "\n"))
end)

T("every allowance is still used", function()
  for _, pair in ipairs(ALLOWED) do
    local f = io.open(ROOT .. "/" .. pair[1], "rb")
    local text = f and f:read("*a") or ""
    if f then f:close() end
    H.ok(text:find(pair[2]) ~= nil, "stale allowance: " .. pair[1])
  end
end)

T("scanner sees what it should", function()
  local base = H.tmpdir("no-omarchy")
  H.mkdirp(base .. "/docs")
  H.write(base .. "/docs/x.qml", "omarchy-skipped\n")
  H.write(base .. "/a.qml", table.concat({
    '  // omarchy-in-a-comment',
    '  exe: "/usr/share/omarchy/bin/x"',
    '  path: home + "/.local/state/omarchy/x"',
    '  WlrLayershell.namespace: "omarchy-x-panel"',
    '  env: Quickshell.env("OMARCHY_PATH")',
  }, "\n") .. "\n")
  H.write(base .. "/b.py", '# OMARCHY_X in a comment\nos.environ["OMARCHY_Y"]\n')
  H.eq(offenders(base, {}), {
    'a.qml:2: exe: "/usr/share/omarchy/bin/x"',
    'a.qml:3: path: home + "/.local/state/omarchy/x"',
    'a.qml:4: WlrLayershell.namespace: "omarchy-x-panel"',
    'a.qml:5: env: Quickshell.env("OMARCHY_PATH")',
    'b.py:2: os.environ["OMARCHY_Y"]',
  })
  H.eq(offenders(base, { { "b.py", "OMARCHY_Y" } }), {
    'a.qml:2: exe: "/usr/share/omarchy/bin/x"',
    'a.qml:3: path: home + "/.local/state/omarchy/x"',
    'a.qml:4: WlrLayershell.namespace: "omarchy-x-panel"',
    'a.qml:5: env: Quickshell.env("OMARCHY_PATH")',
  })
end)

return T
