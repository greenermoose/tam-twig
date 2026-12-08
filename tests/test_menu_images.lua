--- tam-menu-images offers a text list when the dock has no picture grid.
local H = require("harness")
local C = require("commands")

local T = H.suite("test_menu_images")

H.skip_unless(H.which("bash") and H.which("python3"), "bash or python3 unavailable")

local function setup()
  local home = H.tmpdir("menu images ")
  local s = { home = home, bin = home .. "/bin", log = home .. "/calls.jsonl" }
  H.mkdirp(s.bin)
  local python = H.which("python3")
  -- The dock refuses the picture grid; tam-menu-select records its options and
  -- answers with CHOOSE (or fails, as a cancel does); vipsthumbnail copies.
  local fake = "#!" .. python .. "\n" .. [==[
import json, os, shutil, sys
name = os.path.basename(sys.argv[0])
args = sys.argv[1:]
with open(os.environ['CALL_LOG'], 'a') as f:
    f.write(json.dumps([name, *args]) + '\n')
if name == 'tam-shell':
    sys.exit(1)
if name == 'tam-menu-select':
    choice = os.environ.get('CHOOSE', '')
    if not choice:
        sys.exit(1)
    print(choice)
if name == 'vipsthumbnail':
    out = args[args.index('--path') + 1].split('[')[0]
    shutil.copyfile(args[0], out)
]==]
  for _, name in ipairs({ "tam-shell", "tam-menu-select", "vipsthumbnail" }) do
    H.write(s.bin .. "/" .. name, fake)
    H.chmod("755", s.bin .. "/" .. name)
  end
  s.a, s.b = home .. "/a", home .. "/b"
  H.mkdirp(s.a)
  H.mkdirp(s.b)
  H.write(s.a .. "/lake.jpg", "lake")
  H.write(s.a .. "/road.png", "road")
  H.write(s.b .. "/lake.jpg", "other lake")
  s.env = {
    HOME = home,
    XDG_CACHE_HOME = home .. "/cache",
    XDG_CONFIG_HOME = home .. "/config",
    XDG_STATE_HOME = home .. "/state",
    PATH = s.bin .. ":/usr/bin:/bin",
    CALL_LOG = s.log,
  }
  return s
end

local function calls(s, name)
  local out = {}
  local text = H.isfile(s.log) and H.read(s.log) or ""
  for line in text:gmatch("[^\n]+") do
    local call = H.json_decode(line)
    if call[1] == name then out[#out + 1] = call end
  end
  return out
end

local function run(s, args, choose)
  local env = {}
  for k, v in pairs(s.env) do env[k] = v end
  env.CHOOSE = choose
  local argv = { C.path("tam-menu-images") }
  for _, a in ipairs(args) do argv[#argv + 1] = a end
  return H.run(argv, { env = env, timeout = 30 })
end

T("names list, repeated names carry the folder, choice returns the path", function()
  local s = setup()
  local r = run(s, { "--selected", s.a .. "/road.png", s.a, s.b }, "lake (" .. s.b .. ")")
  H.eq(r.code, 0, r.err)
  H.eq(r.out, s.b .. "/lake.jpg")
  local menu = calls(s, "tam-menu-select")
  H.eq(#menu, 1)
  local options = {}
  for i = 3, #menu[1] do options[menu[1][i]] = true end
  H.eq(menu[1][2], "Images")
  H.ok(options["lake (" .. s.a .. ")"], "first lake carries its folder")
  H.ok(options["lake (" .. s.b .. ")"], "second lake carries its folder")
  H.ok(options["road (current)"], "current image is marked")
end)

T("print-name returns the bare name", function()
  local s = setup()
  local r = run(s, { "--print-name", s.a }, "road")
  H.eq(r.code, 0, r.err)
  H.eq(r.out, "road\n")
end)

T("a cancel selects nothing and does not wait", function()
  local s = setup()
  local r = run(s, { s.a }, nil)
  H.eq(r.code, 0, r.err)
  H.eq(r.out, "")
  H.eq(#calls(s, "tam-shell"), 1)
end)
