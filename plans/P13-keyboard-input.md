# P13 — Keep the composer, input method and macros in sync

**Status** — Planned, 2026-12-21. Unscheduled. Tamlinux P40 owns
the integration order. The two parts of step 0 can be tested separately.

## Goal

Leave Caps Lock available for one-handed chords. Make the saved macro
and its live binding agree, then deliver text directly where possible.

## Step 0 — Baseline and acceptance

**A. One session keymap.** In `src/desktop/session/tam-pane.lua` change
both branches to `compose:menu`. Preserve `shift:both_capslock_cancel` and
the existing group toggles. Pass the same options to the compositor and
`tam-input`. Match the no-argument default in `src/desktop/input/input.c`
and update [the engine notes](../arch/keyboard-input.md). Keep intentional
alternate-keymap tests. Require the Latin rules from libtam 0.31.2 or
later and the mark shortcut from tam-pane 0.8.45 or later. Rebuild the
engine and start a fresh matched session. A mismatched map makes it exit.

- Run `make check` in `src/desktop/input` and tam-pane's chord, wire IME
  and headless input tests with the real engine. Include startup and first
  focus on both browser branches and a second layout with a group toggle.
- In a browser and editor check that Caps followed by `' e`, `/ s`,
  `/ Shift s`, `Shift ' u` and `Shift ' Shift u` yields é, ß, ẞ, ü and Ü
  once each. Try ordinary Caps letters, solo Right Alt, held AltGr and a
  keyboard without Menu. Restore both defaults and the prior matching
  engine together on rollback.

**B. One macro backend.** Remove Hyprland generation, environment switches,
reload, cleanup, active-window queries and dispatch from `tam-macro`.
Keep the file lock, stale snapshot rejection, validation, atomic writes
of JSON and tam-pane Lua, live reload and restoration of both files and
bindings on failure. Update the CLI tests, session tests and README.

- Preserve `sync --pane-only` as offline generation for
  `session-owner.lua` during startup. It must work without a socket and
  skip reload. Plain live sync, saves and delivery must report an absent
  tam-pane session clearly. Listing remains available offline.
- Compare generated Lua byte for byte on the same inputs and paths.
  Exercise add, edit, rename, remove, replace and sync, including stale
  and concurrent writes and failed reload. Trap `hyprctl` on PATH and
  verify no invocation and no generated Hyprland file. Run `make check`
  in `src/commands/tam-macro` and `tests/test_tam_pane_controls.lua`.
- Verify release and focus behavior with tam-pane P09. Keep `tam-copy`
  and guarded `Ctrl+V` or terminal `Ctrl+Shift+V` for now. Test exact
  text in an editor, browser and editor inside tam-last. Reject concurrent
  runs and focus changes before startup or during copy. Never retry.
  Restore the previous command and startup caller together if needed.

Leave Escape, clipboard replacement and the existing JSON format alone
in step 0. No registry or abbreviation work is required to pass it.

## Later work and risks

1. Preview import through the shared validator. Preserve descriptions,
   literal multiline text, limits, aliases and physical codes. Assign
   stable IDs once, detect collisions and make a second import a no-op.
   Compare without firing twice. Move the CLI and tam-keys together to
   one writer. Guard legacy `replace` against dropping newer fields.
   Retain the original read-only through a release and rehearse rollback.
2. Stage a whole generation under the writer lock. Require agreement
   from active readers before enabling it. Test a crashed reader, partial
   write, stale editor and restart. Never leave the two engines using
   different tables. Follow P39 for trusted keymap reconstruction and
   cancel pending input on map changes.
3. Commit bounded UTF-8 and preedit through the active input method.
   Check focus and generation with tam-pane. Distinguish unsupported,
   cancelled and committed. Never infer paste permission from an error.
   Label XCompose editing by engine support until a tested import exists.
4. Match whole tokens only on fresh surrounding text. For `:sig` plus
   Space, replace the exact token in one delete-and-commit transaction,
   keeping the space once. Check byte offsets, selection, edits and cursor
   movement. Pass through if uncertain. Never synthesize Backspaces.
   Clear state on sensitivity or deactivation. Test templates with Tab,
   reverse traversal, mirrors, choice, exit and cancellation before commit.

## Dependencies and open points

Use libtam's key names in the shared validator. Remove the CLI's
`ffi.load` of libxkbcommon after matching legacy punctuation, aliases,
case and invalid keys with the library absent. No new required package.
Agree on editor capability reporting, maximum commit size, the variable
list and the lifetime of the offline flag before changing those interfaces.
