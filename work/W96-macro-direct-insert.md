W96 DELIVER MACROS WITHOUT THE CLIPBOARD (KB06)

Date: 2026-12-24
AI harness: agy 1.6.4
AI model: gemini-neon-medium

GUIDANCE

  Fred: "/plan Do the next work slice of tam-twig" (approved
  implementation_plan.md).

DONE, 0.4.46

  - src/commands/tam-macro/tam-macro: added `insert_text_via_pane`,
    `fallback_paste`, and `M._deps.notice`. `M.inject_text` now calls
    `tam-pane msg insert-text <0xID> <length>` with the UTF-8 macro on
    stdin first (D329). On `inserted`, it returns without touching the
    clipboard. Only `no-editor`, `terminal-multiline`, and an older
    `tam-pane` returning `unknown command` (exit 1, empty stdout) fall back
    to guarded copy-and-paste, printing a notice on stderr that the
    clipboard was replaced. Every other refusal (`sensitive`,
    `focus-changed`, `composing`, `locked`) and every uncertain result
    (timeout, unexpected/empty stdout, or other non-zero exit) stops with
    one clear message and never pastes.
  - src/commands/tam-macro/README: updated runner documentation for direct
    `insert-text` delivery, labelled clipboard fallback, and refusal rules.
  - src/commands/tam-macro/tests/test_tam_macro.lua: added unit tests with
    fakes for `inserted`, `no-editor`, `terminal-multiline`, older
    `tam-pane` (`unknown command`), `sensitive`, `focus-changed`,
    `composing`, `locked`, timeouts, unexpected/empty stdout, protocol
    errors, and fallback focus-change/dispatch-failure guards.
  - Updated VERSION (`0.4.46`), plans/P13-keyboard-input.md, ROADMAP.md,
    work/WHATNOW, AI-BLAME.md, and tamlinux plans/P40-keyboard-actions.md
    (KB06 -> 0.4.46).

VERIFIED

  - `make -C src/commands/tam-macro check` passed (30/30).
  - Full `make test` in `tam-twig` passed.

FAILED

  Nothing.

HANDOFF

  KB06 is done (0.4.46). KT2 is now ready for Fred's desktop trial (with
  tam-pane 0.9.0, tam-last 0.3.24, and tam-twig 0.4.46). Next tam-twig
  keyboard slice KB10 waits on KB09 in tam-pane (KB08 is already done in
  libtam 0.35.0; KB09 is ready in tam-pane).
