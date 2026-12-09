--- Unit tests for DesktopTestRunner and TelemetryLogger.
local H = require("harness")

local ROOT = H.ROOT

local T = H.suite("test_desktop_battery")

local TB = assert(dofile(ROOT .. "/tests/test-battery"))

T("telemetry logger lifecycle", function()
  local tmp = H.tmpdir("battery")
  local logger = TB.TelemetryLogger.new(tmp)
  logger:log_event("test_step", { step = 1, name = "Init" })
  logger:record_assertion("Phase 0", "Baseline captured", true, "Details here")
  logger:record_assertion("Phase 1", "Bar present", false, "Missing layer")
  logger:write_summary(12.34, nil, "All looks smooth")
  logger:close()
  local events = {}
  for _, line in ipairs(H.splitlines(H.read(logger.events_path))) do
    if line ~= "" then events[#events + 1] = H.json_decode(line) end
  end
  local summary = H.read(logger.summary_path)
  H.ok(H.isfile(tmp .. "/events.jsonl") or H.isfile(logger.events_path), "events file")
  H.ok(H.isfile(logger.summary_path), "summary file")
  H.eq(events[1].kind, "test_step")
  H.eq(events[2].kind, "assertion")
  H.eq(events[2].name, "Baseline captured")
  H.contains(summary, "# Tamlinux Desktop Test Battery — Run Summary")
  H.contains(summary, "1/2 assertions passed")
  H.contains(summary, "All looks smooth")
end)

T("runner pacing calculations", function()
  local tmp = H.tmpdir("battery")
  local r1 = TB.DesktopTestRunner.new({ speed = 1.0, output_dir = tmp, dry_run = true })
  local p1 = { r1:step_pace(), r1:ws_pace() }
  r1.telemetry:close()
  local r2 = TB.DesktopTestRunner.new({ speed = 2.0, output_dir = tmp, dry_run = true })
  local p2 = { r2:step_pace(), r2:ws_pace() }
  r2.telemetry:close()
  H.almost_eq(p1[1], 0.10, 2)
  H.almost_eq(p1[2], 0.50, 2)
  H.almost_eq(p2[1], 0.05, 2)
  H.almost_eq(p2[2], 0.25, 2)
end)

T("runner dry run execution", function()
  local tmp = H.tmpdir("battery")
  local runner = TB.DesktopTestRunner.new({ speed = 2.0, output_dir = tmp,
    staging_workspace = 10, watch = false, dry_run = true })
  local ok = runner:run({ 0, 1, 2, 3, 4, 5, 6 })
  local summary = H.read(runner.telemetry.summary_path)
  H.eq(ok, true)
  H.contains(summary, "PASS")
end)

T("tam pane detection and parsers", function()
  local tags_out = "tag\tmonitor=HEADLESS-1\tview=4\tprev_view=1\toccupied=4\tfocused=1\n"
    .. "tag\tmonitor=HEADLESS-2\tview=2\tprev_view=1\toccupied=0\tfocused=0\n"
  local wins_out = "window\tid=7\tmonitor=HEADLESS-1\ttags=4\tfocused=1\tpid=1234\tx=10\ty=20\tw=800\th=600\tapp_id=tam-last\ttitle=Shell\n"
  local windows = TB._parse_pane_windows(wins_out)
  H.eq(TB.using_tam_pane({ TAM_PANE_SOCKET = "/tmp/pane.sock" }), true)
  H.eq(TB.using_tam_pane({ TAM_PANE_SOCKET = "/tmp/pane.sock",
    HYPRLAND_INSTANCE_SIGNATURE = "sig" }), true)
  H.eq(TB.using_tam_pane({}), false)
  H.eq(TB._parse_pane_active_workspace(tags_out), 3)
  H.eq(#windows, 1)
  H.eq(windows[1].address, "pane:7")
  H.eq(windows[1]["class"], "tam-last")
  H.eq(windows[1].workspace.id, 3)
  H.eq(windows[1].focused, true)
end)

T("an occupied staging tag stops before mutating the desktop", function()
  local orig_rows, orig_msg = TB.pane_rows, TB._tam_pane_msg
  local commands = 0
  TB.pane_rows = function() return { { occupied = "256" } } end
  TB._tam_pane_msg = function() commands = commands + 1; return "" end
  local runner = TB.DesktopTestRunner.new({
    output_dir = H.tmpdir("occupied-tag"), staging_workspace = 9 })
  runner.staging_changed = false
  local ok, err = pcall(function() runner:select_staging_tag() end)
  TB.pane_rows, TB._tam_pane_msg = orig_rows, orig_msg
  runner.telemetry:close()
  H.eq(ok, false)
  H.contains(type(err) == "table" and err.message or tostring(err), "occupied")
  H.eq(commands, 0)
  H.eq(runner.staging_changed, false)
end)

T("dry run does not contact the compositor or take the live lock", function()
  local orig_msg, orig_paths = TB._tam_pane_msg, TB.runtime_state_paths
  TB._tam_pane_msg = function() error("compositor contact", 0) end
  TB.runtime_state_paths = function() error("live lock", 0) end
  local runner = TB.DesktopTestRunner.new({
    output_dir = H.tmpdir("dry-battery"), watch = false, dry_run = true })
  local ok, result = pcall(function() return runner:run() end)
  TB._tam_pane_msg, TB.runtime_state_paths = orig_msg, orig_paths
  H.ok(ok, tostring(result))
  H.eq(result, true)
end)
