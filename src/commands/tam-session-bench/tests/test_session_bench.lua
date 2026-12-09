-- LuaJIT port of test_session_bench.py.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local CMD = P.run({ "realpath", here .. "/../tam-session-bench" }).stdout:gsub("\n+$", "")
local M = dofile(CMD)
local S = T.suite("tam-session-bench")

S.test("unescape systemd instance", function()
  T.eq(M.unescape_systemd_instance("tam\\x2dpane"), "tam-pane")
  T.eq(M.unescape_systemd_instance("Hyprland"), "Hyprland")
  T.eq(M.escape_systemd_instance("tam-pane"), "tam\\x2dpane")
end)

S.test("parse smaps rollup", function()
  local text = table.concat({
    "56171a141000-7ffce6412000 ---p 00000000 00:00 0 [rollup]",
    "Rss:              126204 kB",
    "Pss:               61040 kB",
    "Pss_Anon:          23772 kB",
    "Pss_Shmem:         21404 kB",
    "Private_Dirty:     23772 kB",
  }, "\n") .. "\n"
  local p = M.parse_smaps_rollup(text)
  T.eq(p.rss_bytes, 126204 * 1024)
  T.eq(p.pss_bytes, 61040 * 1024)
  T.eq(p.pss_anon_bytes, 23772 * 1024)
  T.eq(p.private_dirty_bytes, 23772 * 1024)
end)

S.test("parse drm fdinfo deduplicates client id", function()
  local fd14 = "drm-driver:\tamdgpu\ndrm-client-id:\t130\ndrm-resident-gtt:\t2 MiB\ndrm-resident-vram:\t12 KiB\n"
  local fd16 = "drm-driver:\tamdgpu\ndrm-client-id:\t131\ndrm-resident-gtt:\t16400 KiB\ndrm-resident-vram:\t205168 KiB\ndrm-shared-vram:\t171136 KiB\ndrm-engine-gfx:\t12688467793 ns\n"
  local drm = M.parse_drm_fdinfo_entries({ fd14, fd14, fd16, fd16 })
  T.eq(drm.drm_clients, 2)
  T.eq(drm.vram_bytes, (12 + 205168) * 1024)
  T.eq(drm.shared_vram_bytes, 171136 * 1024)
  T.eq(drm.gtt_bytes, 2 * 1024 * 1024 + 16400 * 1024)
  T.eq(drm.gfx_ns, 12688467793)
end)

S.test("parse systemctl show", function()
  local text = table.concat({
    "Id=wayland-wm@tam\\x2dpane.service", "ActiveState=active", "SubState=running",
    "MainPID=859534", "MemoryCurrent=40013824", "MemoryPeak=88653824",
    "MemorySwapCurrent=0", "CPUUsageNSec=16426661000", "TasksCurrent=18",
  }, "\n") .. "\n"
  local p = M.parse_systemctl_show(text)
  T.eq(p.main_pid, 859534)
  T.eq(p.memory_current_bytes, 40013824)
  T.eq(p.memory_peak_bytes, 88653824)
  T.eq(p.cpu_usage_nsec, 16426661000)
  T.eq(p.tasks_current, 18)
end)

local function entry(t) return t end
S.test("parse journal sessions and compare", function()
  local STARTED, STARTING, STOPPED, RES = M.MSG_UNIT_STARTED, M.MSG_UNIT_STARTING, M.MSG_UNIT_STOPPED, M.MSG_UNIT_RESOURCES
  local function e(unit, msgid, mono, real, extra)
    local r = { _BOOT_ID = "boot1", USER_UNIT = unit, MESSAGE_ID = msgid, __MONOTONIC_TIMESTAMP = mono }
    if real then r.__REALTIME_TIMESTAMP = real end
    if extra then for k, v in pairs(extra) do r[k] = v end end
    return r
  end
  local entries = M.json.array({
    e("wayland-session-envelope@Hyprland.target", STARTED, "10000000", "1795638000000000"),
    e("wayland-wm@Hyprland.service", STARTING, "10160000"),
    e("wayland-wm@Hyprland.service", STARTED, "11160000"),
    e("graphical-session.target", STARTED, "11560000"),
    e("tamlinux-shell.service", STARTED, "11580000"),
    { _BOOT_ID = "boot1", _SYSTEMD_USER_UNIT = "tamlinux-shell.service", MESSAGE = "TAMLINUX_EVIDENCE ipc-owner tamlinux-shell", __MONOTONIC_TIMESTAMP = "12360000" },
    e("tamlinux-shell.service", RES, "111580000", nil, { CPU_USAGE_NSEC = "5000000000", MEMORY_PEAK = tostring(500 * 1024 * 1024), MEMORY_SWAP_PEAK = "0" }),
    e("wayland-wm@Hyprland.service", STOPPED, "110160000"),
    e("wayland-wm@Hyprland.service", RES, "110160500", nil, { CPU_USAGE_NSEC = "3000000000", MEMORY_PEAK = tostring(240 * 1024 * 1024), MEMORY_SWAP_PEAK = tostring(10 * 1024 * 1024) }),
    e("wayland-session-envelope@tam\\x2dpane.target", STARTED, "200000000", "1795640000000000"),
    e("wayland-wm@tam\\x2dpane.service", STARTING, "200170000"),
    { _BOOT_ID = "boot1", _SYSTEMD_USER_UNIT = "wayland-wm@tam\\x2dpane.service", MESSAGE = "tam-pane startup: lua=4.2ms init=310.5ms start=15.1ms total=329.8ms", __MONOTONIC_TIMESTAMP = "200500000" },
    e("wayland-wm@tam\\x2dpane.service", STARTED, "200650000"),
    e("graphical-session.target", STARTED, "200990000"),
    e("tamlinux-shell.service", STARTED, "201010000"),
  })
  -- ANSI byte-list message for the tam-pane shell-ready marker
  local bytes = M.json.array({})
  for c in ("[32m DEBUG[0m qml: TAMLINUX_EVIDENCE ipc-owner tamlinux-shell"):gmatch(".") do bytes[#bytes + 1] = c:byte() end
  entries[#entries + 1] = { _BOOT_ID = "boot1", _SYSTEMD_USER_UNIT = "tamlinux-shell.service", MESSAGE = bytes, __MONOTONIC_TIMESTAMP = "201760000" }
  entries[#entries + 1] = e("wayland-wm@tam\\x2dpane.service", STOPPED, "300170000")
  entries[#entries + 1] = e("wayland-wm@tam\\x2dpane.service", RES, "300170500", nil, { CPU_USAGE_NSEC = "1500000000", MEMORY_PEAK = tostring(80 * 1024 * 1024), MEMORY_SWAP_PEAK = "0" })

  local sessions = M.parse_journal_sessions(entries)
  T.eq(#sessions, 2)
  local hypr, pane = sessions[1], sessions[2]
  T.eq(hypr.compositor, "Hyprland")
  T.eq(hypr.stages_ms.env_preload_ms, 160.0)
  T.eq(hypr.stages_ms.compositor_ms, 1000.0)
  T.eq(hypr.stages_ms.session_target_ms, 400.0)
  T.eq(hypr.stages_ms.shell_ready_ms, 800.0)
  T.eq(hypr.stages_ms.total_ms, 2360.0)
  T.eq(hypr.resources.compositor.avg_cpu_pct, 3.0)
  T.eq(pane.compositor, "tam-pane")
  T.eq(pane.stages_ms.compositor_ms, 480.0)
  T.eq(pane.stages_ms.total_ms, 1760.0)
  T.eq(pane.tam_pane_phases_ms.lua_ms, 4.2)
  T.eq(pane.tam_pane_phases_ms.init_ms, 310.5)
  T.eq(pane.resources.compositor.avg_cpu_pct, 1.5)
  local agg = M.aggregate_comparison(sessions)
  T.eq(agg.compositors.Hyprland.compositor_ms.median, 1000.0)
  T.eq(agg.compositors["tam-pane"].compositor_ms.median, 480.0)
  T.eq(agg.compositors.Hyprland.wm_mem_peak_mib.median, 240.0)
  T.eq(agg.compositors["tam-pane"].wm_mem_peak_mib.median, 80.0)
  local table_str = M.format_compare_human(agg)
  T.contains(table_str, "Hyprland")
  T.contains(table_str, "tam-pane")
  T.contains(table_str, "-520 ms (-52.0%)")
end)

S.test("save and load sample roundtrip", function()
  T.with_tempdir(function(dir)
    local rec = {
      kind = "sample", compositor = "tam-pane", duration_s = 10.0,
      components = { compositor = {
        delta_cpu_pct = 1.25, delta_gpu_gfx_pct = 0.4,
        pss_mib = { n = 5, median = 60.0, min = 59.0, max = 61.0 },
        vram_mib = { n = 5, median = 200.0, min = 200.0, max = 200.0 },
      } },
      system_power_w = { n = 5, median = 3.1, min = 2.9, max = 3.4 },
    }
    local path = M.save_sample_record(rec, dir)
    T.eq(P.run({ "test", "-f", path }).code, 0)
    local loaded = M.load_saved_samples(dir)
    T.eq(#loaded, 1)
    T.eq(loaded[1].compositor, "tam-pane")
    local agg = M.aggregate_comparison(M.json.array({}), loaded)
    T.eq(agg.saved_samples["tam-pane"].wm_cpu_pct.median, 1.25)
    T.eq(agg.saved_samples["tam-pane"].power_w.median, 3.1)
  end)
end)

S.test("wm ready without shell ready does not count as total", function()
  local entries = M.json.array({
    { MESSAGE_ID = M.MSG_UNIT_STARTED, USER_UNIT = "wayland-session-envelope@Hyprland.target", __MONOTONIC_TIMESTAMP = "1000" },
    { MESSAGE_ID = M.MSG_UNIT_STARTING, USER_UNIT = "wayland-wm@Hyprland.service", __MONOTONIC_TIMESTAMP = "2000" },
    { MESSAGE_ID = M.MSG_UNIT_STARTED, USER_UNIT = "wayland-wm@Hyprland.service", __MONOTONIC_TIMESTAMP = "3000" },
  })
  local result = M.aggregate_comparison(M.parse_journal_sessions(entries))
  T.eq(result.compositors.Hyprland.compositor_ms.n, 1)
  T.eq(result.compositors.Hyprland.total_ms, M.json.null)
end)

S.test("comparison time uses record offsets", function()
  local since = M.comparison_time("2026-11-26T15:00:00-05:00")
  T.eq(M.at_or_after("2026-11-26T20:00:00Z", since), true)
  T.eq(M.at_or_after("2026-11-26T19:59:59Z", since), false)
  T.eq(M.at_or_after("", since), false)
end)

return S
