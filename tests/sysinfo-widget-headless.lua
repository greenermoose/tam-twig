local here = arg[0]:match("^(.*)/[^/]+$") or "."
local D = dofile(here .. "/dock-test.lua")
local T, P = D.T, D.P
local binary = D.command({ "realpath", (assert(arg[1], "expected tam-dock binary")) })
local S = T.suite("sysinfo-widget-headless")

local function stage_prefix(runtime)
    local prefix = runtime .. "/prefix"
    local bin_dir = prefix .. "/bin"
    local cwd = runtime .. "/cwd"
    local term_log = runtime .. "/terminal.log"
    D.checked({ "mkdir", "-p", bin_dir, cwd })
    D.checked({ "cp", D.lets() .. "/tam-lets", bin_dir .. "/tam-lets" })
    local staged = bin_dir .. "/tam-dock"
    D.checked({ "cp", binary, staged })
    D.checked({ "chmod", "+x", staged })
    P.write(term_log, "")

    P.write(bin_dir .. "/tam-launch-terminal", string.format([[#!/bin/sh
printf '%%s\n' "$*" >> %q
]], term_log))
    D.checked({ "chmod", "+x", bin_dir .. "/tam-launch-terminal" })

    local menu_path = runtime .. "/menu.jsonc"
    P.write(menu_path, P.read("tests/menu.jsonc"))
    return staged, menu_path, cwd, term_log
end

S.test("staged prefix stock layout, live probe, private cache, settings reload, the gear, and both edges", function()
    local pane = D.command({ "realpath", D.pane() })
    local stock = P.read("data/dock-layout.json")
    T.with_tempdir(function(runtime)
        local staged, menu_path, cwd = stage_prefix(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        env.TAMLINUX_DOCK_ROW_LOG = runtime .. "/rows.log"
        P.write(env.TAMLINUX_BAR_LAYOUT, stock)

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
tp.monitor{ output = "HEADLESS-2", mode = "500x480@60", position = "1920x0", scale = 1.25 }
]], 2, function(henv, spawn)
            -- Deliberately unset TAMLINUX_BIN and offline overrides so tam-dock
            -- runs the live C-native sysinfo probe and resolves helpers from prefix.
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_SYSINFO_OFFLINE = nil
            henv.TAMLINUX_SYSINFO_FIXTURE = nil
            henv.TAMLINUX_BAR_LAYOUT = env.TAMLINUX_BAR_LAYOUT
            henv.TAMLINUX_DOCK_ROW_LOG = env.TAMLINUX_DOCK_ROW_LOG
            henv.HOME = env.HOME
            henv.XDG_CONFIG_HOME = env.XDG_CONFIG_HOME
            henv.XDG_CACHE_HOME = env.XDG_CACHE_HOME
            henv.XDG_STATE_HOME = env.XDG_STATE_HOME
            henv.XDG_DATA_HOME = env.XDG_DATA_HOME
            local opts = { env = henv, clear_env = true, cwd = cwd, timeout = 10 }
            local function call(...)
                return D.command({ staged, ... }, opts)
            end
            local function pane_msg(...)
                return D.checked({ pane, "msg", "-S", henv.TAM_PANE_SOCKET, ... }, opts)
            end

            spawn({ "/bin/sh", "-c", 'cd "$1" && shift && exec "$@"', "sh",
                cwd, staged, "--menu", menu_path, "--menu-control" }, henv)
            T.ok(D.wait_until(function()
                return P.run({ staged, "menu", "ping" }, opts).code == 0
            end, 5), "staged tam-dock did not start")

            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "top"
            end, 5), "top-edge work areas did not appear")

            T.ok(D.wait_until(function()
                local log = P.read(env.TAMLINUX_DOCK_ROW_LOG)
                return log:find("HEADLESS-1", 1, true) and log:find("HEADLESS-2", 1, true)
            end, 5), "row log did not record both wide and narrow outputs")

            -- Exercise fred.sysinfo panel toggle, refresh, and hide on top edge.
            T.ok(D.wait_until(function()
                return call("shell", "toggle", "fred.sysinfo") == "ok"
            end, 5), "the system information panel did not open")
            T.eq(call("shell", "call", "fred.sysinfo", "refresh"), "ok")
            -- Opening the panel should populate private cache under XDG_RUNTIME_DIR/tamlinux/sysinfo.
            local cache_dir = henv.XDG_RUNTIME_DIR .. "/tamlinux/sysinfo"
            local static_cache = cache_dir .. "/static_cache.json"
            local cpu_cache = cache_dir .. "/cpu_stat.json"
            T.ok(D.wait_until(function()
                return P.run({ "test", "-f", static_cache }).code == 0
                    and P.run({ "test", "-f", cpu_cache }).code == 0
            end, 5), "live sysinfo probe did not write private cache files")
            T.eq(D.command({ "stat", "-c", "%a", cache_dir }), "700")
            T.eq(D.command({ "stat", "-c", "%a", static_cache }), "600")
            T.eq(D.command({ "stat", "-c", "%a", cpu_cache }), "600")

            T.eq(call("shell", "hide", "fred.sysinfo"), "ok")

            -- Write settings.json with a fred.sysinfo entry and verify live reload.
            P.write(shell_cfg .. "/settings.json", [[{
  "version": 1,
  "entries": {
    "fred.sysinfo": {
      "notes": "preserved"
    }
  }
}
]])
            T.eq(call("shell", "call", "fred.sysinfo", "refresh"), "ok")
            T.ok(D.wait_until(function()
                return call("shell", "toggle", "fred.sysinfo") == "ok"
            end, 5), "the system information panel did not open")
            T.eq(call("shell", "hide", "fred.sysinfo"), "ok")

            -- Switch to bottom edge and verify fred.sysinfo toggle/hide still succeeds.
            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
                    and D.work_area(pane_msg("monitors"), "HEADLESS-2", 34) == "bottom"
            end, 5), "bottom-edge work areas did not appear")
            T.ok(D.wait_until(function()
                return call("shell", "toggle", "fred.sysinfo") == "ok"
            end, 5), "the system information panel did not open")
            T.eq(call("shell", "hide", "fred.sysinfo"), "ok")
        end)
    end)
end)

S.test("custom user layout and unavailable-sensor fixture on both bar edges", function()
    local pane = D.command({ "realpath", D.pane() })
    T.with_tempdir(function(runtime)
        local staged, menu_path, cwd = stage_prefix(runtime)
        local env = D.env()
        env.HOME = runtime .. "/home"
        env.XDG_CONFIG_HOME = runtime .. "/config"
        env.XDG_CACHE_HOME = runtime .. "/cache"
        env.XDG_STATE_HOME = runtime .. "/state"
        env.XDG_DATA_HOME = runtime .. "/data"
        local shell_cfg = env.XDG_CONFIG_HOME .. "/tamlinux/shell"
        local fixture = runtime .. "/unavailable.json"
        D.checked({ "mkdir", "-p", env.HOME, shell_cfg, env.XDG_CACHE_HOME, env.XDG_STATE_HOME, env.XDG_DATA_HOME })

        P.write(fixture, [[{
  "system": {
    "vendor": "",
    "product": "",
    "board": "--",
    "bios_version": "--",
    "bios_date": "--",
    "ec_version": "--",
    "chassis": "Desktop (x86_64)",
    "kernel": "Linux 7.3",
    "uptime": "0h 12m"
  },
  "cpu": {
    "model": "Generic CPU",
    "topology": "4C / 4T",
    "usage_percent": 15,
    "load_avg": "0.10, 0.12, 0.08",
    "governor": "powersave",
    "cache": "--",
    "avg_freq_mhz": null,
    "min_limit_mhz": null,
    "max_limit_mhz": null,
    "power_profile": "balanced",
    "temp_c": null
  },
  "gpu": {
    "model": "Integrated Graphics",
    "power_w": null,
    "clock_mhz": null,
    "voltage_v": null
  },
  "temperatures": {
    "cpu": null,
    "gpu": null,
    "nvme": null,
    "wifi": null,
    "lan1": null,
    "lan2": null
  },
  "memory": {
    "total_gb": 16.0,
    "used_gb": 4.0,
    "avail_gb": 12.0,
    "used_percent": 25.0,
    "swap_total_gb": 0.0,
    "swap_used_gb": 0.0,
    "swap_used_percent": 0.0
  },
  "storage": {
    "model": "System Drive",
    "total_gb": 100.0,
    "used_gb": 20.0,
    "free_gb": 80.0,
    "used_percent": 20.0
  },
  "network": {
    "iface": null,
    "rx_kbps": null,
    "tx_kbps": null,
    "available": false
  },
  "io": {
    "ethernet": "--",
    "wifi": "--",
    "graphics": "Integrated Graphics",
    "audio": "HD Audio",
    "usb_peripherals": []
  }
}
]])

        env.TAMLINUX_BAR_LAYOUT = shell_cfg .. "/layout.json"
        P.write(env.TAMLINUX_BAR_LAYOUT, [[{
  "centerAnchor": "fred.clock",
  "position": "top",
  "transparent": false,
  "layout": {
    "left": ["tamlinux.menu", "fred.sysinfo"],
    "center": ["fred.clock"],
    "right": ["tamlinux.network", "tamlinux.power"]
  }
}
]])

        D.headless(runtime, [[
tp.monitor{ output = "HEADLESS-1", mode = "1920x1080@60", position = "0x0", scale = 1.0 }
]], 1, function(henv, spawn)
            henv.TAMLINUX_BIN = nil
            henv.TAMLINUX_SYSINFO_OFFLINE = "1"
            henv.TAMLINUX_SYSINFO_FIXTURE = fixture
            henv.TAMLINUX_BAR_LAYOUT = env.TAMLINUX_BAR_LAYOUT
            henv.HOME = env.HOME
            henv.XDG_CONFIG_HOME = env.XDG_CONFIG_HOME
            henv.XDG_CACHE_HOME = env.XDG_CACHE_HOME
            henv.XDG_STATE_HOME = env.XDG_STATE_HOME
            henv.XDG_DATA_HOME = env.XDG_DATA_HOME
            local opts = { env = henv, clear_env = true, cwd = cwd, timeout = 10 }
            local function call(...)
                return D.command({ staged, ... }, opts)
            end
            local function pane_msg(...)
                return D.checked({ pane, "msg", "-S", henv.TAM_PANE_SOCKET, ... }, opts)
            end

            spawn({ "/bin/sh", "-c", 'cd "$1" && shift && exec "$@"', "sh",
                cwd, staged, "--menu", menu_path, "--menu-control" }, henv)
            T.ok(D.wait_until(function()
                return P.run({ staged, "menu", "ping" }, opts).code == 0
            end, 5), "staged tam-dock did not start for custom layout")

            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "top"
            end, 5), "top-edge work area did not appear")
            T.ok(D.wait_until(function()
                return call("shell", "toggle", "fred.sysinfo") == "ok"
            end, 5), "the system information panel did not open")
            T.eq(call("shell", "call", "fred.sysinfo", "refresh"), "ok")
            T.eq(call("shell", "hide", "fred.sysinfo"), "ok")

            T.eq(call("shell", "setBarPosition", "bottom"), "bottom")
            T.ok(D.wait_until(function()
                return D.work_area(pane_msg("monitors"), "HEADLESS-1", 34) == "bottom"
            end, 5), "bottom-edge work area did not appear")
            T.ok(D.wait_until(function()
                return call("shell", "toggle", "fred.sysinfo") == "ok"
            end, 5), "the system information panel did not open")
            T.eq(call("shell", "hide", "fred.sysinfo"), "ok")
        end)
    end)
end)

local ok = S.run()
os.exit(ok and 0 or 1)
