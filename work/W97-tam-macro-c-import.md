W97 REWRITE TAM-MACRO IN C AND ADD IMPORT (KB10)

Date: 2026-12-24
AI harness: agy
AI model: gemini-neon-medium

GUIDANCE

  Fred: "/plan Do the next work slice of tam-twig" (approved
  implementation_plan.md).

DONE, 0.4.47

  - src/commands/tam-macro/main.c & Makefile: rewrote `tam-macro` in C17
    against `libtam-actions.a`, `libtam-keymap.a`, and `libtam.a`, with
    no Lua, FFI, or `libxkbcommon` dependency (`ldd` shows `libc.so.6`
    only). Removed `src/commands/tam-macro/tam-macro` after running the
    full black-box CLI suite against both implementations.
  - Preserved every existing command (`run`, `replace`, `sync`, `list`,
    `add`, `remove`, `--version`, `-h`/`--help`), error message, exit
    status, lock/rollback semantics, KB06 direct `insert-text` delivery,
    and byte-identical `tam-pane/macros.lua` output when no user
    `actions` file exists.
  - Added `import [--preview | --dry-run]` and `export [--output <path>]`:
    `import --preview` validates and prints the merged `actions` file
    offline; live `import` checks that `tam-pane msg actions` responds
    with `actions\t...`, merges `macros.json` as `editor` text actions
    (`macro.<norm>`), removes `tam-pane/macros.lua`, reloads `tam-pane`
    (rolling back both files on failure), and keeps `macros.json`
    untouched. A second `import` updates `macro.*` entries in place while
    preserving comments and unrelated actions, and `export` round-trips
    back to the original macros.
  - After import (whenever the user `actions` file exists), `tam-macro`
    stops generating `tam-pane/macros.lua`, legacy `replace` refuses
    without modifying either file, `src/desktop/session/session-owner.lua`
    skips `tam-macro sync --pane-only`, and
    `src/desktop/session/tam-pane.lua` skips including `macros.lua`.
  - Updated root `Makefile` (`_all`, `_install-session-run`,
    `check-session`, `_clean`), `tests/lua/commands.lua` (compiled C
    command discovery under `build/`), `src/commands/tam-macro/README`,
    `src/commands/tam-macro/tests/test_tam_macro.lua`,
    `tests/test_session_launcher.lua`, `tests/test_session_defaults.lua`,
    `VERSION` (`0.4.47`), `plans/P13-keyboard-input.md`, `ROADMAP.md`,
    `work/WHATNOW`, and `tamlinux/plans/P40-keyboard-actions.md`
    (KB10 -> 0.4.47).

VERIFIED

  - Black-box CLI parity suite passed against both Lua `tam-macro`
    (28/28) and C `build/tam-macro` (33/33) before deleting the Lua
    script.
  - `ldd src/commands/tam-macro/build/tam-macro` confirmed no
    `libxkbcommon` or `liblua` linkage.
  - Full `make test` in `tam-twig` passed (native checks, unit tests,
    dock headless/rehearsal tests, session command checks, and session
    Lua suites including headless `tam-pane`).

FAILED

  Nothing.

HANDOFF

  KB10 is done (0.4.47). This unblocks KB11 in `tam-keys` (which will
  make KT3 ready). The next `tam-twig` keyboard slice, KB20, waits on
  KB17 in `libtam`.
