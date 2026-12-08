--- Unit tests for DesktopTestRunner and TelemetryLogger.
local H = require("harness")
local P = require("pydriver")

local ROOT = H.ROOT
local DESKTOP = ROOT .. "/src/desktop"

local T = H.suite("test_desktop_battery")

local PRE = [==[
import importlib.machinery, importlib.util, json, sys
from pathlib import Path
DESKTOP = Path("DESKTOPDIR")
sys.path.insert(0, str(DESKTOP))
loader = importlib.machinery.SourceFileLoader("test_battery", str(DESKTOP.parent.parent / "tests" / "test-battery"))
spec = importlib.util.spec_from_loader(loader.name, loader)
tb = importlib.util.module_from_spec(spec)
sys.modules["test_battery"] = tb
loader.exec_module(tb)
]==]
PRE = (PRE:gsub("DESKTOPDIR", DESKTOP))

local function battery(body, outdir)
  local snippet = PRE .. body
  local opts = { cwd = ROOT }
  if outdir then
    snippet = PRE .. "import os as _os\nOUTDIR = _os.environ['OUTDIR']\n" .. body
    opts.env = { OUTDIR = outdir }
  end
  return P.eval(snippet, opts)
end

T("telemetry logger lifecycle", function()
  local tmp = H.tmpdir("battery")
  local out = battery([==[
logger = tb.TelemetryLogger(Path(OUTDIR))
logger.log_event("test_step", step=1, name="Init")
logger.record_assertion("Phase 0", "Baseline captured", True, "Details here")
logger.record_assertion("Phase 1", "Bar present", False, "Missing layer")
logger.write_summary(12.34, aborted_reason=None, human_notes="All looks smooth")
logger.close()
events = [json.loads(line) for line in Path(logger.events_path).read_text().splitlines() if line]
summary = Path(logger.summary_path).read_text()
emit({"events_path": str(logger.events_path), "summary_path": str(logger.summary_path),
      "events": events, "summary": summary})
]==], tmp)
  H.ok(H.isfile(tmp .. "/events.jsonl") or H.isfile(out.events_path), "events file")
  H.ok(H.isfile(out.summary_path), "summary file")
  H.eq(out.events[1].kind, "test_step")
  H.eq(out.events[2].kind, "assertion")
  H.eq(out.events[2].name, "Baseline captured")
  H.contains(out.summary, "# Tamlinux Desktop Test Battery — Run Summary")
  H.contains(out.summary, "1/2 assertions passed")
  H.contains(out.summary, "All looks smooth")
end)

T("runner pacing calculations", function()
  local tmp = H.tmpdir("battery")
  local out = battery([==[
r1 = tb.DesktopTestRunner(speed=1.0, output_dir=Path(OUTDIR), dry_run=True)
p1 = (r1.step_pace(), r1.ws_pace())
r1.telemetry.close()
r2 = tb.DesktopTestRunner(speed=2.0, output_dir=Path(OUTDIR), dry_run=True)
p2 = (r2.step_pace(), r2.ws_pace())
r2.telemetry.close()
emit({"p1": list(p1), "p2": list(p2)})
]==], tmp)
  H.almost_eq(out.p1[1], 0.10, 2)
  H.almost_eq(out.p1[2], 0.50, 2)
  H.almost_eq(out.p2[1], 0.05, 2)
  H.almost_eq(out.p2[2], 0.25, 2)
end)

T("runner dry run execution", function()
  local tmp = H.tmpdir("battery")
  local out = battery([==[
runner = tb.DesktopTestRunner(speed=2.0, output_dir=Path(OUTDIR),
                              staging_workspace=10, watch=False, dry_run=True)
ok = runner.run(phases=[0, 1, 2, 3, 4, 5, 6])
summary = Path(runner.telemetry.summary_path).read_text()
emit({"ok": ok, "summary": summary})
]==], tmp)
  H.eq(out.ok, true)
  H.contains(out.summary, "PASS")
end)

T("tam pane detection and parsers", function()
  local out = battery([==[
tags_out = ("tag\tmonitor=HEADLESS-1\tview=4\tprev_view=1\toccupied=4\tfocused=1\n"
            "tag\tmonitor=HEADLESS-2\tview=2\tprev_view=1\toccupied=0\tfocused=0\n")
wins_out = ("window\tid=7\tmonitor=HEADLESS-1\ttags=4\tfocused=1\tpid=1234\tx=10\ty=20\tw=800\th=600\tapp_id=tam-last\ttitle=Shell\n")
emit({"using1": tb.using_tam_pane({"TAM_PANE_SOCKET": "/tmp/pane.sock"}),
      "using2": tb.using_tam_pane({"TAM_PANE_SOCKET": "/tmp/pane.sock",
                                   "HYPRLAND_INSTANCE_SIGNATURE": "sig"}),
      "using3": tb.using_tam_pane({}),
      "active": tb._parse_pane_active_workspace(tags_out),
      "windows": tb._parse_pane_windows(wins_out)})
]==])
  H.eq(out.using1, true)
  H.eq(out.using2, true)
  H.eq(out.using3, false)
  H.eq(out.active, 3)
  H.eq(#out.windows, 1)
  H.eq(out.windows[1].address, "pane:7")
  H.eq(out.windows[1]["class"], "tam-last")
  H.eq(out.windows[1].workspace.id, 3)
  H.eq(out.windows[1].focused, true)
end)

T("an occupied staging tag stops before mutating the desktop", function()
  local out = battery([==[
from unittest.mock import patch
runner = tb.DesktopTestRunner(output_dir=Path(OUTDIR), staging_workspace=9)
runner.staging_changed = False
with patch.object(tb, "pane_rows", return_value=[{"occupied": "256"}]), patch.object(tb, "_tam_pane_msg") as ipc:
    try:
        runner.select_staging_tag()
    except RuntimeError as error:
        emit({"error": str(error), "commands": ipc.call_count, "changed": runner.staging_changed})
runner.telemetry.close()
]==], H.tmpdir("occupied-tag"))
  H.contains(out.error, "occupied")
  H.eq(out.commands, 0)
  H.eq(out.changed, false)
end)

T("dry run does not contact the compositor or take the live lock", function()
  local out = battery([==[
from unittest.mock import patch
runner = tb.DesktopTestRunner(output_dir=Path(OUTDIR), watch=False, dry_run=True)
with patch.object(tb, "_tam_pane_msg", side_effect=AssertionError("compositor contact")),      patch.object(tb, "runtime_state_paths", side_effect=AssertionError("live lock")):
    emit({"ok": runner.run()})
]==], H.tmpdir("dry-battery"))
  H.eq(out.ok, true)
end)
