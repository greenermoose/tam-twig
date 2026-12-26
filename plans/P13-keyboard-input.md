# P13 — Keep the composer, input method and macros in sync

**Status** — Every slice here is done on `dev` (0.4.50). Fred's desktop
trials KT2, KT3 and KT5 passed; KT1 and KT6
are partial. Tamlinux P40 owns the order
across repositories.

## Goal

Leave Caps Lock to the one-handed composer. Save a macro once, deliver it
without the clipboard where the editor allows, and expand typed text.

## Design

- One keymap. The session and `tam-input` both use `compose:menu`. It
  needs libtam 0.31.2 and tam-pane 0.8.45 or later. A physical Menu key
  is not required. Before 0.4.48 a mismatched map made the engine exit, so
  install the session file and the engine together, and roll back together.
- `tam-macro` asks tam-pane to insert text (D329). Copy and paste stays
  as the labelled way for programs without a text input and for multiline
  text in a terminal. Never paste after an uncertain result.
- The 0.4.x series already covers session integration, so these slices
  use its next numbers and leave 0.5.x to 0.8.x to their phases.
- The C `tam-macro` uses libtam's parser and writer. Import is a command
  the user runs, never automatic, and export goes back.
- Compose, abbreviations and templates live in `tam-input`, which sees an
  editor only while it is active and not sensitive.

## Slices

One prompt does one slice. Take the first `todo` slice whose needs are done.
The [slice
order](https://github.com/greenermoose/tamlinux/blob/dev/plans/P40-keyboard-actions.md#slice-order)
covers the other repositories. If other work has taken a version, use the
next free one and keep the KB number.

### KB01 — Use Menu as Compose everywhere (0.4.44)

- **Status:** done 2026-12-24, 0.4.44
- **Who:** agent
- **Needs:** none
- **Claim:** src/desktop/session/tam-pane.lua, src/desktop/input/,
  arch/keyboard-input.md, tests/
- **Do:** Change both kb_options branches and the no-argument default in
  input.c to compose:menu. Keep shift:both_capslock_cancel and the group
  toggles. The self-test must press KEY_COMPOSE instead of Caps Lock.
- **Check:** make check in src/desktop/input; make test; tam-pane make
  test-input with TAM_TEST_INPUT set to the new engine.
- **Done when:** The session and the bare engine compile the same keymap.
  Caps then ' e, / s, / Shift s, Shift ' u and Shift ' Shift u give é ß
  ẞ ü Ü once each in the headless test, with one layout and with two.

### KB02 — Remove Hyprland from tam-macro (0.4.45)

- **Status:** done 2026-12-24, 0.4.45
- **Who:** agent
- **Needs:** none
- **Claim:** src/commands/tam-macro/, tests/test_tam_pane_controls.lua
- **Do:** Delete Hyprland generation, reload, cleanup, active-window and
  dispatch code (D328). Keep the lock, stale-edit refusal, validation,
  atomic writes, rollback and offline sync --pane-only, which
  session-owner.lua needs before a socket exists.
- **Check:** make check in src/commands/tam-macro; make test. Put a failing
  hyprctl first on PATH and confirm nothing calls it.
- **Done when:** The generated tam-pane Lua is byte-identical for the same
  input and path. Live commands without a session name the missing tam-pane
  socket. List works offline.

### KB06 — Deliver macros without the clipboard (0.4.46)

- **Status:** done 2026-12-24, 0.4.46
- **Who:** agent
- **Needs:** KB02, KB04, KB05
- **Claim:** src/commands/tam-macro/
- **Do:** Call insert-text first. Only no-editor and terminal-multiline may
  use today's guarded copy and paste, and it must say that it replaced the
  clipboard. Every other refusal stops with its reason. Never paste after an
  uncertain result. If tam-pane is too old to know the verb, use the old
  path.
- **Check:** make check in src/commands/tam-macro with a fake for each
  reply; make test.
- **Done when:** A macro in a text-input editor leaves the clipboard
  unchanged. Each refusal shows one clear message. No reply can cause two
  insertions.

### KB10 — Rewrite tam-macro in C and add import (0.4.47)

- **Status:** done 2026-12-24, 0.4.47
- **Who:** agent
- **Needs:** KB06, KB08, KB09
- **Claim:** src/commands/tam-macro/, src/desktop/session/session-owner.lua,
  src/desktop/session/tam-pane.lua, Makefile, tests/
- **Do:** Keep every command, message and exit status. Without an actions
  file, keep using macros.json. Add import with a preview, and export to go
  back. Import only when the running tam-pane answers the actions query;
  then stop generating macros.lua. Keep macros.json untouched as the way
  back. After import, an old replace call must refuse without losing
  anything.
- **Check:** Run the existing CLI tests against both programs before
  deleting the Lua one; then make test.
- **Done when:** Both versions agree on the whole CLI suite. Import, a
  second import and export give the original macros. No FFI, libxkbcommon or
  generated Lua remains after import. A failed import leaves the old macros
  working.

### KB20 — Follow layout changes and show pending keys (0.4.48)

- **Status:** done 2026-12-24, 0.4.48
- **Who:** agent
- **Needs:** KB01, KB16, KB17
- **Claim:** src/desktop/input/, src/desktop/menu/default.jsonc,
  arch/keyboard-input.md, tests/
- **Do:** tam-input exits when the keymap changes. Read the new one with
  KB16, clear pending input and carry on; for a foreign keymap release the
  grab and say so. Show pending Compose keys as preedit. Commit strings and
  load user sequences. Show the XCompose menu entry only when an external
  engine is selected.
- **Check:** make check in src/desktop/input; make test; tam-pane make
  test-input with TAM_TEST_INPUT set.
- **Done when:** Switching between two layouts mid-sequence keeps the engine
  running and leaves no accent. Preedit clears on focus change, lock and
  Escape. Password fields get no grab.

### KB22 — Expand typed abbreviations (0.4.49)

- **Status:** done 2026-12-24, 0.4.49
- **Who:** agent
- **Needs:** KB10, KB20, KB21
- **Claim:** src/desktop/input/, arch/keyboard-input.md, tests/
- **Do:** In tam-input only, compare a completed token with fresh
  surrounding text. Replace it in one delete-and-commit and keep one
  following space. Pass the key through whenever anything is uncertain.
  Forget state on deactivation, sensitivity, cursor movement and selection.
  Never send Backspace keys and never log text.
- **Check:** make check in src/desktop/input; make test; the tam-pane wire
  test with a fixture that supplies surrounding text.
- **Done when:** :sig and Space gives the signature once. Password fields,
  stale text, a selection and an editor without surrounding text leave
  typing exactly as it was.

### KB23 — Fill in template fields (0.4.50)

- **Status:** done 2026-12-24, 0.4.50
- **Who:** agent
- **Needs:** KB22
- **Claim:** src/desktop/input/, arch/keyboard-input.md, tests/
- **Do:** Hold the template as preedit. Tab and Shift+Tab move between
  fields; mirrors follow, choices cycle, Enter commits and Escape drops it.
  Commit once with the cursor where the protocol allows, and document where
  it cannot be placed.
- **Check:** make check in src/desktop/input; make test.
- **Done when:** Defaults, mirrors, choices, reverse movement, commit and
  cancel all work by keyboard. Losing focus inserts nothing.

## Dependencies, risks and open points

No new required package. `sync --pane-only` must work before the socket
exists for as long as macros.json is supported. Fred decides later whether
templates may read the clipboard or selection.
