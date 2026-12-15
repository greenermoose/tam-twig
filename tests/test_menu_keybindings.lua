--- tam-menu-keybindings hands every request to tam-keys.
local H = require("harness")
local C = require("commands")

local T = H.suite("test_menu_keybindings")

H.skip_unless(H.which("bash"), "bash unavailable")

local function setup()
  local home = H.tmpdir("menu keybindings ")
  local bin = home .. "/bin"
  H.mkdirp(bin)
  return { home = home, bin = bin, env = { HOME = home, PATH = bin .. ":/usr/bin:/bin" } }
end

local function fake(path, name)
  H.write(path, "#!/bin/bash\necho \"" .. name .. ":$*\"\n")
  H.chmod("755", path)
end

local function run(s, ...)
  return H.run({ C.path("tam-menu-keybindings"), ... }, { env = s.env, timeout = 30 })
end

T("options reach tam-keys", function()
  local s = setup()
  fake(s.bin .. "/tam-keys", "path")
  local r = run(s, "--print")
  H.eq(r.code, 0, r.err)
  H.eq(r.out, "path:--print\n")
  H.eq(run(s).out, "path:\n")
end)

T("a development build in ~/.local/bin wins", function()
  local s = setup()
  fake(s.bin .. "/tam-keys", "path")
  H.mkdirp(s.home .. "/.local/bin")
  fake(s.home .. "/.local/bin/tam-keys", "local")
  H.eq(run(s, "--print").out, "local:--print\n")
end)

T("the retired shell service is never called", function()
  local s = setup()
  fake(s.bin .. "/tam-shell", "shell")
  fake(s.bin .. "/tam-keys", "path")
  local r = run(s, "--print")
  H.eq(r.out:find("shell", 1, true), nil)
end)
