# Session input methods

Develop work and design proposal, 2026-12-19.

The graphical session starts one input method. It must work in an
application that never links Ta, including Chromium. The dock and
menus already get editing behavior from their widgets. Running
`tam-input` separately keeps pending text independent of dock restarts.

## Native engine

The clean Arch profile starts the native engine by default. It uses
libtam-keymap for symbols and for Compose and dead-key sequences.
The session and `tam-input` both use `compose:menu` (no physical Menu
key is required), leaving Caps Lock for the one-handed chord composer,
which forwards Compose for accented marks. Press Caps Lock, then
apostrophe, then e to type é. No language dictionary or candidate
window is needed for this engine.

The client listens to input-method-v2 and grabs the keyboard for an
active editor, commits completed text and returns unconsumed keys over
virtual-keyboard-v1. It discards pending state on deactivation and
releases its grab for sensitive input.

It reads each keymap the compositor sends with libtam-keymap. A new
keymap or a switch between layouts drops the pending sequence. A keymap
libtam did not write releases the grab until the next editor activates.

Pending keys show as preedit: a middle dot for Compose, then what was
typed. The Caps composer forwards a whole sequence at once, so the
preedit is seen with dead keys and a physical Menu key.

User Compose sequences come from the actions files and may produce
strings. Changed files are read when an editor activates. A refused file
keeps the last good rules. A result over 4000 bytes, the most one Wayland
string holds, is not committed.

## Alternatives and shared code

The experimental profile reads `/etc/tamlinux/input-method` at startup.
The choices are `native`, `ibus`, `fcitx5` and `off`. The two external
engines need their own packages. Verify actual composition, forwarding
and candidate interaction before promising either as a replacement.
A future Ta panel would present choices supplied by the selected engine.

The engine does not link Ta. Keep the Wayland client, session selection and
any candidate UI in tam-twig.

Run `make check` in `src/desktop/input` for the engine tests. Set
`TAM_TEST_INPUT` to the built engine for tam-pane's `make test-input`,
which checks it against a headless compositor.
