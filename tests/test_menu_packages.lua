--- Menu items that install or remove Arch packages show only with pacman,
--- and AUR only with yay too.
--- Search looks at each item by itself, so each needs its own condition.
local H = require("harness")

local T = H.suite("test_menu_packages")

local function package_items()
  local items = {}
  for line in H.read(H.ROOT .. "/src/desktop/menu/default.jsonc"):gmatch("[^\n]+") do
    local action = line:match('"action":"(.-[^\\])"')
    if action and (action:find("tam-pkg-", 1, true) or action:find("tam-install-font", 1, true)) then
      items[#items + 1] = { id = line:match('"([^"]+)"'), when = line:match('"when":"(.-[^\\])"') }
    end
  end
  return items
end

T("each package item asks for pacman", function()
  local bin = H.tmpdir("menu packages ") .. "/bin"
  H.mkdirp(bin)
  H.write(bin .. "/tam-cmd-present", '#!/bin/bash\nfor name; do [[ " $HAVE " == *" $name "* ]] || exit 1; done\n')
  H.chmod("755", bin .. "/tam-cmd-present")
  local items = package_items()
  H.eq(#items, 9)
  for _, item in ipairs(items) do
    H.ok(item.when, item.id .. " has no condition")
    local function shown(have)
      return H.run({ "bash", "-c", item.when }, { env = { PATH = bin .. ":/usr/bin:/bin", HAVE = have } }).code == 0
    end
    H.ok(shown("pacman yay"), item.id .. " is hidden on Arch")
    H.eq(shown("pacman"), item.id ~= "install.aur", item.id .. " without yay")
    H.ok(not shown("apk"), item.id .. " shows without pacman")
  end
end)
