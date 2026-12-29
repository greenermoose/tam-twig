#!/usr/bin/env lua
-- Write workshops/support/components.json: each component's version in one
-- Tamlinux version, and what the version notes said about it, newest first.
-- An installed system keeps neither, so the workshop's dock reads this.
--
--   lua tools/workshop-components.lua VERSION [REPOSITORIES]
package.path = (os.getenv("TAM_LUA_DIR") or "/usr/lib/tamlinux/current/share/tamlinux/lua")
  .. "/?.lua;" .. package.path
local json = require("tam.json")
local version = assert(arg[1], "which Tamlinux version?")
local repos = arg[2] or ".."
local OLDEST = { 0, 8, 10 } -- earlier notes read as records of the work

local function read(command)
  local pipe = assert(io.popen(command))
  local text = pipe:read("a")
  pipe:close()
  return text
end

-- The rail has the first ones, in this order. The rest are under More programs.
local rail = {
  { "tam-pane", "The desktop: windows, workspaces, displays and keys." },
  { "tam-twig", "The dock, its panels and menus, and the session." },
  { "tam-lets", "The dock's applets, such as weather, tides and agents." },
  { "tam-atom", "The toolkit that draws the dock and its panels." },
  { "tam-stem", "Settings, themes and the commands beneath the desktop." },
  { "tam", "The tam command: help, and Grow, which installs Tamlinux.", "tam-bud" },
  { "tam knowledge", "The Guide and the reference pages that tam shows.", "tam-alot" },
  { "libtam", "The library that every Tamlinux program shares." },
  { "tam-balm", "The desktop for a text console." },
  { "tam-last", "The terminal." },
}
local more = { "tam-clam", "tam-clif", "tam-dump", "tam-edit", "tam-file", "tam-glot",
  "tam-grid", "tam-hide", "tam-keys", "tam-knox", "tam-math", "tam-moon", "tam-ring",
  "tam-taos", "tam-view" }

local delivery = json.decode(assert(io.open(("%s/tamlinux/deliveries/tamlinux-%s.json")
  :format(repos, version))):read("a"))
local out, known = { version = version, components = {} }, {}
local function add(name, about, repo, rest)
  repo = repo or name
  local commit = assert(delivery.components[repo], name .. " is not in " .. version)
  local item = { name = name, about = about, more = rest,
    version = read(("git -C %s/%s show %s:VERSION"):format(repos, repo, commit)):match("%S+"),
    notes = {} }
  assert(item.version, name .. " has no VERSION")
  known[name] = item
  out.components[#out.components + 1] = item
end
local all = { name = "Tamlinux", version = version, about = "", notes = {} }
out.components[1] = all
for _, item in ipairs(rail) do add(item[1], item[2], item[3], false) end
for _, name in ipairs(more) do add(name, "", nil, true) end

-- "tam-edit 1.5.2 and tam-clam 0.5.3" names two; other words name none.
local function subjects(head)
  local found = {}
  head = head:gsub("%b()", "")
  for part in (head:gsub(" and ", ", ") .. ","):gmatch("%s*([^,]-)%s*,") do
    local name, number = part:match("^(.-)%s+([%d.]+%d)$")
    name = name or part
    if name ~= "" then
      if not known[name] then return {} end
      found[#found + 1] = { known[name], number }
    end
  end
  return found
end

local releases = {}
for file in read("ls " .. repos .. "/tamlinux/notes"):gmatch("tamlinux%-([%d.]+)%.txt") do
  local a, b, c = file:match("^(%d+)%.(%d+)%.(%d+)$")
  if a then releases[#releases + 1] = { tonumber(a), tonumber(b), tonumber(c), name = file } end
end
local function older(x, y)
  for i = 1, 3 do if x[i] ~= y[i] then return x[i] < y[i] end end
  return false
end
table.sort(releases, function(x, y) return older(y, x) end)
local wanted = { version:match("(%d+)%.(%d+)%.(%d+)") }
for i = 1, 3 do wanted[i] = tonumber(wanted[i]) end
for _, release in ipairs(releases) do
  if not older(wanted, release) and not older(release, OLDEST) then
    local text = io.open(("%s/tamlinux/notes/tamlinux-%s.txt"):format(repos, release.name)):read("a")
    for part in ("\n" .. text):gsub("\n%- ", "\0- "):gmatch("\0%- ([^\0]*)") do
      local bullet = part:gsub("\n\n.*", ""):gsub("%s+", " "):gsub("%s$", "")
      local head, rest = bullet:match("^([^:]+): (.+)$")
      local about = head and subjects(head) or {}
      if bullet ~= "" and head ~= "Delivery" then
        if #about == 0 then about, rest = { { all } }, bullet
        elseif not rest:find("^tam%-") then rest = rest:gsub("^%l", string.upper) end
        for _, item in ipairs(about) do
          local notes = item[1].notes
          notes[#notes + 1] = { release = release.name, version = item[2] or "", text = rest }
          if release.name == version then item[1].changed = true end
        end
      end
    end
  end
end
local file = assert(io.open("workshops/support/components.json", "w"))
file:write('{ "version": "', version, '", "components": [\n')
for i, item in ipairs(out.components) do
  item.changed = item.changed or false
  item.more = item.more or false
  if #item.notes == 0 then item.notes = nil end
  file:write(json.encode(item), i < #out.components and ",\n" or "\n")
end
file:write("] }\n")
file:close()
