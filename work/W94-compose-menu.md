W94 USE MENU AS COMPOSE EVERYWHERE (KB01)

Date: 2026-12-24
AI harness: agy 1.6.4
AI model: gemini-neon-medium

GUIDANCE

  Fred: "/plan Do the next work slice in tam-twig" (approved
  implementation_plan.md).

DONE, 0.4.44

  - src/desktop/session/tam-pane.lua: switched the native_browser branch
    of kb_options from compose:caps to compose:menu, keeping
    shift:both_capslock_cancel on the standard branch and both group
    toggles.
  - src/desktop/input/input.c: changed the no-argument default keymap
    option from compose:caps to compose:menu, switched the self-test from
    KEY_CAPSLOCK to KEY_COMPOSE, and checked é ß ẞ ü Ü across one-layout
    (us) and two-layout (us,de) specs.
  - arch/keyboard-input.md: updated the native engine description for
    compose:menu and Caps Lock chord composition.
  - tests/test_session_defaults.lua: verified kb_layout, kb_variant,
    kb_options and tam-input spawn arguments for both profiles with one
    and two layouts.
  - Updated VERSION, plans/P13-keyboard-input.md, ROADMAP.md,
    work/WHATNOW, AI-BLAME.md, and tamlinux plans/P40-keyboard-actions.md.

VERIFIED

  - make -C src/desktop/input check passed.
  - make test passed (all stages green, 205.55s).
  - TAM_TEST_INPUT=<build/tam-input> make -C ../tam-pane test-input
    passed (test_native_compose: 17 checks, 0 failed).

FAILED

  Nothing.

HANDOFF

  KB01 is done (0.4.44). KT1 still waits on KB02 and KB03. Next ready
  slice in tam-twig: KB02 (Remove Hyprland from tam-macro).
