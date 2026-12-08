import importlib.util
import importlib.machinery
import pathlib
import os
import stat
import subprocess
import tempfile
import unittest
from unittest import mock


PLUGIN = pathlib.Path(__file__).resolve().parents[1]
candidate = PLUGIN.parents[1] / "shell" / "host"
if not candidate.is_dir():
    candidate = PLUGIN.parents[1] / "tamlinux" / "desktop" / "shell" / "host"
HOST = candidate
os.environ["TAMLINUX_COMPOSITOR_COMMANDS"] = str(HOST)
LOADER = importlib.machinery.SourceFileLoader("fred_monitor_layout", str(PLUGIN / "fred-monitor-layout"))
SPEC = importlib.util.spec_from_loader(LOADER.name, LOADER)
LAYOUT = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(LAYOUT)


SAMPLE = [
    {"name": "DP-2", "enabled": True, "width": 1920, "height": 1080, "refreshRate": 60, "x": 0, "y": 720, "scale": 1.5, "transform": 0},
    {"name": "DP-1", "enabled": True, "width": 2560, "height": 1440, "refreshRate": 59.951, "x": 1280, "y": 0, "scale": 1, "transform": 0},
    {"name": "HDMI-A-1", "enabled": True, "width": 1920, "height": 1080, "refreshRate": 60, "x": 3840, "y": 360, "scale": 1, "transform": 0},
]


class LayoutTests(unittest.TestCase):
    def test_preview_reverts_when_live_readback_differs(self):
        before = LAYOUT.validate_layout(SAMPLE)
        proposed = [dict(item) for item in before]
        proposed[0]["x"] += 10
        with mock.patch.object(LAYOUT, "read_stdin_layout", return_value=proposed), \
             mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=None), \
             mock.patch.object(LAYOUT, "capture_layout", side_effect=[before, before, before]), \
             mock.patch.object(LAYOUT, "write_json_at"), \
             mock.patch.object(LAYOUT, "spawn_guard"), \
             mock.patch.object(LAYOUT, "clear_state") as clear, \
             mock.patch.object(LAYOUT, "apply_layout") as apply, \
             mock.patch.object(LAYOUT, "live_actions", return_value=True), \
             mock.patch.object(LAYOUT, "emit") as emit:
            with self.assertRaisesRegex(LAYOUT.LayoutError, "readback"):
                LAYOUT.preview()
            self.assertEqual(apply.call_args_list, [mock.call(proposed), mock.call(before)])
            clear.assert_called_once_with(1)
            emit.assert_not_called()

    def test_preview_preserves_recovery_state_when_restoration_fails(self):
        before = LAYOUT.validate_layout(SAMPLE)
        proposed = [dict(item) for item in before]
        proposed[0]["x"] += 10
        with mock.patch.object(LAYOUT, "read_stdin_layout", return_value=proposed), \
             mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=None), \
             mock.patch.object(LAYOUT, "capture_layout", return_value=before), \
             mock.patch.object(LAYOUT, "write_json_at"), \
             mock.patch.object(LAYOUT, "spawn_guard"), \
             mock.patch.object(LAYOUT, "clear_state") as clear, \
             mock.patch.object(
                 LAYOUT,
                 "apply_layout",
                 side_effect=[LAYOUT.LayoutError("rejected"), LAYOUT.LayoutError("restore failed")],
             ) as apply, \
             mock.patch.object(LAYOUT, "live_actions", return_value=True), \
             mock.patch.object(LAYOUT, "emit") as emit:
            with self.assertRaisesRegex(LAYOUT.LayoutError, "recovery state preserved"):
                LAYOUT.preview()
            self.assertEqual(apply.call_args_list, [mock.call(proposed), mock.call(before)])
            clear.assert_not_called()
            emit.assert_not_called()

    def test_preview_preserves_recovery_state_when_restoration_readback_mismatches(self):
        before = LAYOUT.validate_layout(SAMPLE)
        proposed = [dict(item) for item in before]
        proposed[0]["x"] += 10
        drifted = [dict(item) for item in before]
        drifted[0]["y"] += 50
        with mock.patch.object(LAYOUT, "read_stdin_layout", return_value=proposed), \
             mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=None), \
             mock.patch.object(LAYOUT, "capture_layout", side_effect=[before, drifted, drifted]), \
             mock.patch.object(LAYOUT, "write_json_at"), \
             mock.patch.object(LAYOUT, "spawn_guard"), \
             mock.patch.object(LAYOUT, "clear_state") as clear, \
             mock.patch.object(LAYOUT, "apply_layout") as apply, \
             mock.patch.object(LAYOUT, "live_actions", return_value=True), \
             mock.patch.object(LAYOUT, "emit") as emit:
            with self.assertRaisesRegex(LAYOUT.LayoutError, "recovery state preserved"):
                LAYOUT.preview()
            self.assertEqual(apply.call_args_list, [mock.call(proposed), mock.call(before)])
            clear.assert_not_called()
            emit.assert_not_called()

    def test_revert_preserves_recovery_state_when_restoration_fails(self):
        before = LAYOUT.validate_layout(SAMPLE)
        state = {"token": "tok-1", "before": before, "proposed": before, "deadline": 0}
        with mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=state), \
             mock.patch.object(LAYOUT, "apply_layout", side_effect=LAYOUT.LayoutError("restore failed")), \
             mock.patch.object(LAYOUT, "clear_state") as clear, \
             mock.patch.object(LAYOUT, "live_actions", return_value=True):
            with self.assertRaisesRegex(LAYOUT.LayoutError, "restore failed"):
                LAYOUT.revert("tok-1")
            clear.assert_not_called()

    def test_tam_pane_apply_layout_uses_single_transaction_and_closed_env(self):
        layout = LAYOUT.validate_layout([
            dict(SAMPLE[0], transform=1),
            dict(SAMPLE[1], enabled=False, width=0, height=0, refreshRate=0),
        ])
        with tempfile.TemporaryDirectory() as temp:
            bin_dir = pathlib.Path(temp) / "bin"
            bin_dir.mkdir()
            helper = bin_dir / "tam-pane-output"
            helper.write_text("#!/bin/sh\nexit 0\n")
            helper.chmod(0o755)
            env = {
                "TAM_PANE_SOCKET": "/run/user/1000/tam-pane/wayland-0.sock",
                "HYPRLAND_INSTANCE_SIGNATURE": "",
                "TAMLINUX_COMPOSITOR_LIVE_ACTIONS": "1",
                "TAMLINUX_BIN": str(bin_dir),
                "XDG_RUNTIME_DIR": "/run/user/1000",
                "WAYLAND_DISPLAY": "wayland-0",
                "UNRELATED_SECRET": "do-not-pass",
            }
            completed = subprocess.CompletedProcess([], 0, "", "")
            with mock.patch.dict(os.environ, env, clear=False), \
                 mock.patch.object(subprocess, "run", return_value=completed) as run_mock:
                LAYOUT.apply_layout(layout)
            run_mock.assert_called_once()
            args, kwargs = run_mock.call_args
            self.assertEqual(
                args[0],
                [
                    str(helper),
                    "DP-2,1,1920,1080,60000,0,720,1.5,1",
                    "DP-1,0,0,0,0,1280,0,1,0",
                ],
            )
            self.assertEqual(
                kwargs["env"],
                {"XDG_RUNTIME_DIR": "/run/user/1000", "WAYLAND_DISPLAY": "wayland-0"},
            )
            self.assertEqual(kwargs["timeout"], LAYOUT.OUTPUT_CLIENT_DEADLINE)
            self.assertEqual(kwargs["stdin"], subprocess.DEVNULL)

    def test_find_tam_pane_output_enforces_installed_paths(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            with mock.patch.dict(os.environ, {"TAMLINUX_BIN": "relative/bin"}, clear=False):
                with self.assertRaisesRegex(LAYOUT.LayoutError, "absolute"):
                    LAYOUT.find_tam_pane_output()
            empty_bin = root / "empty-bin"
            empty_bin.mkdir()
            with mock.patch.dict(os.environ, {"TAMLINUX_BIN": str(empty_bin)}, clear=False):
                with self.assertRaisesRegex(LAYOUT.LayoutError, "unavailable"):
                    LAYOUT.find_tam_pane_output()
            staged_script = root / "share" / "tamlinux" / "plugins" / "fred.monitor" / "fred-monitor-layout"
            staged_script.parent.mkdir(parents=True)
            staged_script.write_text("#!/usr/bin/env python3\n")
            staged_bin = root / "bin"
            staged_bin.mkdir()
            staged_helper = staged_bin / "tam-pane-output"
            staged_helper.write_text("#!/bin/sh\nexit 0\n")
            staged_helper.chmod(0o755)
            with mock.patch.dict(os.environ, {"TAMLINUX_BIN": ""}, clear=False), \
                 mock.patch.object(LAYOUT, "__file__", str(staged_script)):
                self.assertEqual(LAYOUT.find_tam_pane_output(), str(staged_helper))

    def test_validation_and_rule(self):
        validated = LAYOUT.validate_layout(SAMPLE)
        self.assertEqual(validated[1]["name"], "DP-1")
        with mock.patch.dict(os.environ, {"TAM_PANE_SOCKET": ""}, clear=False):
            self.assertEqual(
                LAYOUT.lua_rule(validated[1]),
                'hl.monitor({ output = "DP-1", mode = "2560x1440@59.951", position = "1280x0", scale = 1, transform = 0, disabled = false })',
            )

    def test_rejects_unsafe_name_and_all_disabled(self):
        unsafe = [dict(SAMPLE[0], name='DP-1" }) os.execute("bad") --')]
        with self.assertRaises(LAYOUT.LayoutError):
            LAYOUT.validate_layout(unsafe)
        with self.assertRaises(LAYOUT.LayoutError):
            LAYOUT.validate_layout([dict(item, enabled=False) for item in SAMPLE])

    def test_disabled_output_may_have_zero_sized_runtime_state(self):
        layout = [dict(SAMPLE[0]), dict(SAMPLE[1], enabled=False, width=0, height=0, refreshRate=0)]
        validated = LAYOUT.validate_layout(layout)
        self.assertFalse(validated[1]["enabled"])

    def test_managed_block_replacement_preserves_surroundings(self):
        text = "before\n" + LAYOUT.START_MARKER + "\nold\n" + LAYOUT.END_MARKER + "\nafter\n"
        updated = LAYOUT.replace_managed_block(text, LAYOUT.validate_layout(SAMPLE))
        self.assertTrue(updated.startswith("before\n"))
        self.assertTrue(updated.endswith("\nafter\n"))
        self.assertIn('output = "HDMI-A-1"', updated)
        self.assertNotIn("\nold\n", updated)

    def test_layout_comparison_tolerates_refresh_rounding_but_not_geometry(self):
        expected = LAYOUT.validate_layout(SAMPLE)
        rounded = [dict(item) for item in expected]
        rounded[1]["refreshRate"] = 59.95
        self.assertTrue(LAYOUT.layouts_match(expected, rounded))
        moved = [dict(item) for item in rounded]
        moved[1]["x"] += 1
        self.assertFalse(LAYOUT.layouts_match(expected, moved))
        self.assertFalse(LAYOUT.layouts_match(expected[:-1], rounded))

    def test_persist_layout_only_replaces_managed_block(self):
        with tempfile.TemporaryDirectory() as temp:
            config = pathlib.Path(temp)
            hypr = config / "tamlinux" / "hypr"
            hypr.mkdir(parents=True)
            target = hypr / "monitors.lua"
            target.write_text("before\n" + LAYOUT.START_MARKER + "\nold\n" + LAYOUT.END_MARKER + "\nafter\n")
            with mock.patch.dict(
                os.environ,
                {
                    "TAM_PANE_SOCKET": "",
                    "XDG_CONFIG_HOME": temp,
                    "XDG_STATE_HOME": str(config / "state"),
                    "TAMLINUX_COMPOSITOR_LIVE_ACTIONS": "1",
                },
                clear=False,
            ):
                LAYOUT.persist_layout(LAYOUT.validate_layout(SAMPLE))
            updated = target.read_text()
            self.assertTrue(updated.startswith("before\n"))
            self.assertTrue(updated.endswith("\nafter\n"))
            self.assertNotIn("\nold\n", updated)
            backups = list((config / "state" / "tamlinux" / "monitor" / "backups").glob("*.lua"))
            self.assertEqual(len(backups), 1)
            self.assertEqual(stat.S_IMODE(backups[0].stat().st_mode), 0o600)

    def test_persist_layout_records_without_the_live_flag(self):
        with tempfile.TemporaryDirectory() as temp:
            config = pathlib.Path(temp)
            hypr = config / "tamlinux" / "hypr"
            hypr.mkdir(parents=True)
            target = hypr / "monitors.lua"
            original = "before\n" + LAYOUT.START_MARKER + "\nold\n" + LAYOUT.END_MARKER + "\nafter\n"
            target.write_text(original)
            previous = os.environ.get("XDG_CONFIG_HOME")
            os.environ["XDG_CONFIG_HOME"] = temp
            os.environ.pop("TAMLINUX_COMPOSITOR_LIVE_ACTIONS", None)
            try:
                with self.assertRaises(LAYOUT.LayoutError):
                    LAYOUT.persist_layout(LAYOUT.validate_layout(SAMPLE))
            finally:
                if previous is None:
                    os.environ.pop("XDG_CONFIG_HOME", None)
                else:
                    os.environ["XDG_CONFIG_HOME"] = previous
            self.assertEqual(target.read_text(), original)

    def test_named_and_automatic_profiles_round_trip_privately(self):
        with tempfile.TemporaryDirectory() as temp:
            previous_state = os.environ.get("XDG_STATE_HOME")
            original_capture = LAYOUT.capture_layout
            os.environ["XDG_STATE_HOME"] = temp
            LAYOUT.capture_layout = lambda: LAYOUT.validate_layout(SAMPLE)
            try:
                LAYOUT.save_profile("Desk")
                LAYOUT.remember_automatic_profiles(SAMPLE, [dict(item, y=0) for item in SAMPLE])
                dir_fd = LAYOUT.open_profile_directory()
                try:
                    store = LAYOUT.read_profiles_at(dir_fd)
                    listing = LAYOUT.profile_listing(store)
                    self.assertEqual(
                        [item["id"] for item in listing],
                        ["automatic:previous", "automatic:last-saved", "user:Default", "user:Desk"],
                    )
                    self.assertEqual(LAYOUT.find_profile_layout(store, "user:Desk")[1]["name"], "DP-1")
                finally:
                    os.close(dir_fd)

                profile_file = pathlib.Path(temp) / "tamlinux" / "monitor" / LAYOUT.PROFILES_FILE
                self.assertEqual(stat.S_IMODE(profile_file.stat().st_mode), 0o600)
                with self.assertRaises(LAYOUT.LayoutError):
                    LAYOUT.save_profile("desk")
                LAYOUT.delete_profile("user:Desk")
                dir_fd = LAYOUT.open_profile_directory()
                try:
                    ids = [item["id"] for item in LAYOUT.profile_listing(LAYOUT.read_profiles_at(dir_fd))]
                    self.assertNotIn("user:Desk", ids)
                finally:
                    os.close(dir_fd)
            finally:
                LAYOUT.capture_layout = original_capture
                if previous_state is None:
                    os.environ.pop("XDG_STATE_HOME", None)
                else:
                    os.environ["XDG_STATE_HOME"] = previous_state

    def test_default_profile_is_seeded_and_last_layout_cannot_be_deleted(self):
        with tempfile.TemporaryDirectory() as temp:
            previous_state = os.environ.get("XDG_STATE_HOME")
            original_capture = LAYOUT.capture_layout
            os.environ["XDG_STATE_HOME"] = temp
            LAYOUT.capture_layout = lambda: LAYOUT.validate_layout(SAMPLE)
            try:
                dir_fd = LAYOUT.open_profile_directory()
                try:
                    store = LAYOUT.ensure_default_profile(dir_fd, LAYOUT.read_profiles_at(dir_fd))
                    self.assertEqual(
                        [item["id"] for item in LAYOUT.profile_listing(store)],
                        ["user:Default"],
                    )
                finally:
                    os.close(dir_fd)

                with self.assertRaisesRegex(LAYOUT.LayoutError, "at least one saved layout"):
                    LAYOUT.delete_profile("user:Default")

                LAYOUT.save_profile("Desk")
                LAYOUT.delete_profile("user:Default")
                dir_fd = LAYOUT.open_profile_directory()
                try:
                    self.assertEqual(
                        [item["id"] for item in LAYOUT.profile_listing(LAYOUT.read_profiles_at(dir_fd))],
                        ["user:Desk"],
                    )
                finally:
                    os.close(dir_fd)
            finally:
                LAYOUT.capture_layout = original_capture
                if previous_state is None:
                    os.environ.pop("XDG_STATE_HOME", None)
                else:
                    os.environ["XDG_STATE_HOME"] = previous_state

    def test_profile_names_are_bounded(self):
        self.assertEqual(LAYOUT.validate_profile_name("Desk setup"), "Desk setup")
        with self.assertRaises(LAYOUT.LayoutError):
            LAYOUT.validate_profile_name("../escape")
        with self.assertRaises(LAYOUT.LayoutError):
            LAYOUT.validate_profile_name("x" * (LAYOUT.MAX_PROFILE_NAME + 1))

    def test_tam_pane_lua_rule_formats_enabled_and_disabled(self):
        validated = LAYOUT.validate_layout([
            dict(SAMPLE[1], transform=2),
            dict(SAMPLE[0], enabled=False, width=0, height=0, refreshRate=0),
        ])
        with mock.patch.dict(
            os.environ,
            {"TAM_PANE_SOCKET": "/run/user/1000/tam-pane/wayland-0.sock", "HYPRLAND_INSTANCE_SIGNATURE": ""},
            clear=False,
        ):
            self.assertEqual(
                LAYOUT.lua_rule(validated[0]),
                'tp.monitor({ output = "DP-1", mode = "2560x1440@59.951", position = { 1280, 0 }, scale = 1, transform = 2 })',
            )
            self.assertEqual(
                LAYOUT.lua_rule(validated[1]),
                'tp.monitor({ output = "DP-2", disabled = true })',
            )

    def test_reconcile_restoration_layout_drops_disconnected_and_keeps_one_enabled(self):
        before = LAYOUT.validate_layout([
            dict(SAMPLE[0], enabled=False, width=0, height=0, refreshRate=0),
            dict(SAMPLE[1], enabled=True),
        ])
        current_remaining = LAYOUT.validate_layout([
            dict(SAMPLE[0], enabled=True, width=1280, height=720, refreshRate=60, x=0, y=0, scale=1, transform=0),
        ])
        reconciled = LAYOUT.reconcile_restoration_layout(before, current_remaining)
        self.assertEqual(len(reconciled), 1)
        self.assertEqual(reconciled[0]["name"], "DP-2")
        self.assertTrue(reconciled[0]["enabled"])
        self.assertEqual((reconciled[0]["width"], reconciled[0]["height"]), (1280, 720))

    def test_keep_rejects_disconnect_without_writing_config_and_restores_surviving(self):
        before = LAYOUT.validate_layout(SAMPLE[:2])
        proposed = [dict(item, x=item["x"] + 20) for item in before]
        surviving = [dict(proposed[0])]
        expected_restore = [dict(before[0])]
        state = {"token": "tok-disc", "before": before, "proposed": proposed, "deadline": 0}
        with mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=state), \
             mock.patch.object(LAYOUT, "live_actions", return_value=True), \
             mock.patch.object(LAYOUT, "capture_layout", side_effect=[surviving, expected_restore]), \
             mock.patch.object(LAYOUT, "persist_layout") as persist, \
             mock.patch.object(LAYOUT, "apply_layout") as apply, \
             mock.patch.object(LAYOUT, "clear_state") as clear:
            with self.assertRaisesRegex(LAYOUT.LayoutError, "connected outputs changed"):
                LAYOUT.keep("tok-disc")
            persist.assert_not_called()
            apply.assert_called_once_with(expected_restore)
            clear.assert_called_once_with(1)

    def test_keep_restores_live_layout_when_persist_fails(self):
        before = LAYOUT.validate_layout(SAMPLE[:2])
        proposed = [dict(item, x=item["x"] + 20) for item in before]
        state = {"token": "tok-pfail", "before": before, "proposed": proposed, "deadline": 0}
        with mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=state), \
             mock.patch.object(LAYOUT, "live_actions", return_value=True), \
             mock.patch.object(LAYOUT, "capture_layout", side_effect=[proposed, before]), \
             mock.patch.object(LAYOUT, "persist_layout", side_effect=LAYOUT.LayoutError("missing block")), \
             mock.patch.object(LAYOUT, "apply_layout") as apply, \
             mock.patch.object(LAYOUT, "clear_state") as clear:
            with self.assertRaisesRegex(LAYOUT.LayoutError, "restored previous layout"):
                LAYOUT.keep("tok-pfail")
            apply.assert_called_once_with(before)
            clear.assert_called_once_with(1)

    def test_keep_reload_failure_restores_config_and_live_layout_or_preserves_state(self):
        before = LAYOUT.validate_layout(SAMPLE[:2])
        proposed = [dict(item, x=item["x"] + 20) for item in before]
        state = {"token": "tok-rfail", "before": before, "proposed": proposed, "deadline": 0}
        target = pathlib.Path("/tmp/monitors.lua")
        # Verified live rollback clears transaction state.
        with mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=state), \
             mock.patch.object(LAYOUT, "live_actions", return_value=True), \
             mock.patch.object(LAYOUT, "capture_layout", side_effect=[proposed, before]), \
             mock.patch.object(LAYOUT, "persist_layout", return_value=(target, b"old", 0o600, "/tmp/b.lua")), \
             mock.patch.object(LAYOUT, "reload_and_verify", side_effect=LAYOUT.LayoutError("bad lua")), \
             mock.patch.object(LAYOUT, "atomic_restore") as restore_file, \
             mock.patch.object(LAYOUT, "command_text") as cmd, \
             mock.patch.object(LAYOUT, "apply_layout") as apply, \
             mock.patch.object(LAYOUT, "clear_state") as clear:
            with self.assertRaisesRegex(LAYOUT.LayoutError, "save verification failed"):
                LAYOUT.keep("tok-rfail")
            restore_file.assert_called_once_with(target, b"old", 0o600)
            cmd.assert_called_once_with("reload")
            apply.assert_called_once_with(before)
            clear.assert_called_once_with(1)

        # Failed live rollback preserves transaction state.
        with mock.patch.object(LAYOUT, "with_transaction", side_effect=lambda fn: fn(1)), \
             mock.patch.object(LAYOUT, "read_json_at", return_value=state), \
             mock.patch.object(LAYOUT, "live_actions", return_value=True), \
             mock.patch.object(LAYOUT, "capture_layout", return_value=proposed), \
             mock.patch.object(LAYOUT, "persist_layout", return_value=(target, b"old", 0o600, "/tmp/b.lua")), \
             mock.patch.object(LAYOUT, "reload_and_verify", side_effect=LAYOUT.LayoutError("bad lua")), \
             mock.patch.object(LAYOUT, "atomic_restore") as restore_file, \
             mock.patch.object(LAYOUT, "command_text"), \
             mock.patch.object(LAYOUT, "apply_layout", side_effect=LAYOUT.LayoutError("ipc down")), \
             mock.patch.object(LAYOUT, "clear_state") as clear:
            with self.assertRaisesRegex(LAYOUT.LayoutError, "recovery state preserved"):
                LAYOUT.keep("tok-rfail")
            restore_file.assert_called_once_with(target, b"old", 0o600)
            clear.assert_not_called()


if __name__ == "__main__":
    unittest.main()
