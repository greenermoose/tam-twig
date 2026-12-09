local H = require("harness")
local source = debug.getinfo(1, "S").source:match("^@(.*)$") or "."
local tests_dir = source:match("^(.*)/[^/]*$") or "."
local plugin_dir = tests_dir:match("^(.*)/[^/]*$") or "."
local ROOT = os.getenv("TAM_BOUNDARY_ROOT") or plugin_dir
local T = H.suite("fred_clock_no_omarchy")

local SKIP_DIRS = { [".git"] = true, docs = true, tests = true, upstream = true,
  __pycache__ = true, node_modules = true }
local SKIP_SUFFIXES = { [".md"] = true, [".png"] = true, [".svg"] = true,
  [".jpg"] = true, [".ics"] = true }
local COMMENT_PREFIXES = { "//", "#", "/*", "*" }

local function line_forbidden(line)
  if line:find("omarchy%-%l")
    or line:find("omarchy%-%d", 1, false)
    or line:find("/usr/share/omarchy", 1, true)
    or line:find("OMARCHY_%u")
    or line:find("/omarchy/", 1, true)
    or line:find("[\"']omarchy[\"']%s*/")
    or line:find("/%.cache/fred%.clock", 1, false)
    or line:find("/%.cache/fred%.tides", 1, false)
    or line:find("/%.cache/fred%.weather", 1, false)
    or line:find("/%.cache/fred%.sysinfo", 1, false)
    or line:find("/%.config/fred%.clock", 1, false)
    or line:find("/%.config/fred%.tides", 1, false)
    or line:find("/%.config/fred%.weather", 1, false)
    or line:find("/%.config/fred%.sysinfo", 1, false)
    or line:find("[\"']fred%.monitor[\"']")
    or line:find("[\"']fred%.sysinfo[\"']") then
    return true
  end
  return false
end

local function rel_to(root, path)
  if path:sub(1, #root + 1) == root .. "/" then
    return path:sub(#root + 2)
  end
  return path
end

local function shipped_files(root)
  local out = {}
  local pipe = io.popen("find " .. H.q(root) .. " -type f 2>/dev/null")
  if not pipe then return out end
  for path in pipe:lines() do
    local rel = rel_to(root, path)
    local skip = false
    for part in rel:gmatch("[^/]+") do
      if SKIP_DIRS[part] then skip = true; break end
    end
    local name = rel:match("[^/]+$") or rel
    local suffix = name:match("(%.[^.]+)$")
    if not skip and name ~= "LICENSE" and not (suffix and SKIP_SUFFIXES[suffix]) then
      out[#out + 1] = path
    end
  end
  pipe:close()
  table.sort(out)
  return out
end

local function offenders(root, allowed)
  allowed = allowed or {}
  local found = {}
  for _, path in ipairs(shipped_files(root)) do
    local rel = rel_to(root, path)
    local f = io.open(path, "rb")
    if f then
      local data = f:read("*a"); f:close()
      local lineno = 0
      for line in (data .. "\n"):gmatch("(.-)\n") do
        lineno = lineno + 1
        local stripped = line:gsub("^%s+", "")
        local is_comment = false
        for _, p in ipairs(COMMENT_PREFIXES) do
          if stripped:sub(1, #p) == p then is_comment = true; break end
        end
        if not is_comment then
          local check = line
          for _, pair in ipairs(allowed) do
            if pair[1] == rel then
              check = check:gsub(pair[2], "")
            end
          end
          if line_forbidden(check) then
            found[#found + 1] = string.format("%s:%d: %s", rel, lineno,
              (line:gsub("^%s+", ""):gsub("%s+$", "")))
          end
        end
      end
    end
  end
  return found
end

T("no omarchy reference outside comments", function()
  local found = offenders(ROOT, {})
  H.eq(found, {}, "Omarchy references:\n" .. table.concat(found, "\n"))
end)

T("scanner sees what it should", function()
  local base = H.tmpdir("noomarchy")
  H.mkdirp(base .. "/docs")
  H.write(base .. "/docs/x.qml", "omarchy-skipped\n")
  H.write(base .. "/a.qml", table.concat({
    '  // omarchy-in-a-comment',
    '  exe: "/usr/share/omarchy/bin/x"',
    '  path: home + "/.local/state/omarchy/x"',
    '  WlrLayershell.namespace: "omarchy-x-panel"',
    '  env: Quickshell.env("OMARCHY_PATH")',
  }, "\n") .. "\n")
  H.write(base .. "/b.lua", table.concat({
    '-- OMARCHY_X in a comment',
    'local y = os.getenv("OMARCHY_Y")',
  }, "\n") .. "\n")
  -- Note: Lua comments start with "--", which is not in the original
  -- scanner's comment prefixes, so line 1 of b.lua is expected to flag too
  -- if it contained a forbidden pattern; OMARCHY_X matches, so include it.
  local expected = {
    'a.qml:2: exe: "/usr/share/omarchy/bin/x"',
    'a.qml:3: path: home + "/.local/state/omarchy/x"',
    'a.qml:4: WlrLayershell.namespace: "omarchy-x-panel"',
    'a.qml:5: env: Quickshell.env("OMARCHY_PATH")',
    'b.lua:1: -- OMARCHY_X in a comment',
    'b.lua:2: local y = os.getenv("OMARCHY_Y")',
  }
  H.eq(offenders(base, {}), expected)
  H.eq(offenders(base, { { "b.lua", "OMARCHY_Y" } }), {
    'a.qml:2: exe: "/usr/share/omarchy/bin/x"',
    'a.qml:3: path: home + "/.local/state/omarchy/x"',
    'a.qml:4: WlrLayershell.namespace: "omarchy-x-panel"',
    'a.qml:5: env: Quickshell.env("OMARCHY_PATH")',
    'b.lua:1: -- OMARCHY_X in a comment',
  })
end)
