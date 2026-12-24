W95 REMOVE HYPRLAND FROM TAM-MACRO (KB02)

Date: 2026-12-24
AI harness: agy 1.6.4
AI model: gemini-neon-medium

GUIDANCE

  Fred: "/plan Do the next work slice for tam-twig" (approved
  implementation_plan.md).

DONE, 0.4.45

  - src/commands/tam-macro/tam-macro: removed Hyprland file path
    (`get_hypr_macros_file`), compositor detection (`using_tam_pane`),
    Hyprland Lua generation (`generated_lua` and `sorted_keys`), `checked_hypr`,
    Hyprland reload/configerrors and rollback `hl.unbind` cleanup,
    `hyprctl activewindow`, and `hl.dsp.send_key_state` dispatch. Kept
    `generated_pane_lua`, locking, stale-edit refusal, validation, atomic
    writes, rollback, offline `list`, and offline `sync --pane-only`.
    Propagated `tam-pane msg` stderr in `checked_pane` and updated the missing
    `XDG_RUNTIME_DIR` message in `inject_text` so live commands without a
    session name the missing `tam-pane` socket.
  - src/commands/tam-macro/README: updated to reflect `tam-pane`-only
    operation and verification.
  - src/commands/tam-macro/tests/test_tam_macro.lua: updated tests to target
    `tam-pane` bindings and IPC, placed a failing `hyprctl` shim first on
    `PATH`, verified byte-identical `generated_pane_lua` output, offline
    `list` and `sync --pane-only`, and missing-socket errors on live commands.
  - tests/test_tam_pane_controls.lua: added a failing `hyprctl` shim in
    `S.bin`, used offline `tam-macro sync --pane-only` before starting
    headless `tam-pane`, and verified no `hypr/macros.lua` is created.
  - Updated VERSION, plans/P13-keyboard-input.md, ROADMAP.md, work/WHATNOW,
    AI-BLAME.md, and tamlinux plans/P40-keyboard-actions.md (KB02 -> 0.4.45,
    and KB03 -> 0.8.55 per claude's inbox note).

VERIFIED

  - Byte-identical `generated_pane_lua` SHA-256 before and after edit
    (`ef2221f2f32c3c88c8ece0b98841aa8a1c69827343de469b28e17ed55fd190f4`).
  - `make -C src/commands/tam-macro check` passed (25/25, with failing
    `hyprctl` first on `PATH`).
  - `make test` passed (all stages green, 181.57s, including
    `test_tam_pane_controls`).

FAILED

  Nothing.

HANDOFF

  KB02 is done (0.4.45). With KB01 (0.4.44), KB02 (0.4.45), and KB03
  (tam-pane 0.8.55) all done, KT1 is ready for Fred's desktop trial. Next
  tam-twig keyboard slice KB06 waits on KB04 (tam-pane) and KB05 (tam-last).
