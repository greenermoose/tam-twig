# B8: The tag hover shows every display as focused

- **Status:** Fix available
- **Severity:** low
- **Affected versions:** 0.4.73 (from commit 13ecf55) to 0.4.76, with a `tam-pane` started before 0.9.20
- **Fixed in:** 0.4.77
- **Reported:** 2026-12-28, by Fred
- **Found by:**

## What happens

In Set Mode, hovering over a tag button lists every display with
"(focused)". The current tag also has the gold focus style on every display.

## What should happen

At most one display is marked "(focused)". When the compositor does not say
which display has focus, no display is marked.

## Steps to reproduce

1. Run an affected dock in a session whose compositor started
   from an earlier `tam-pane`, such as 0.9.14.
2. `tam-pane msg desktop` prints `output` rows with no focus field.
3. Hover over a tag button.

## Cause

The dock was updated while the older compositor kept running. The dock
read an `output` row without focus flags as having both keyboard and
pointer focus, so every display claimed them. The older `tags` reply had
the same default for a row without `focused=`.

## Fix and verification

A row without focus flags now makes no focus claim, in both replies.
`tests/bar-widgets.c` checks both and the hover text; it fails on the old
code. `tests/bar-widgets-headless.lua` passes with the installed `tam-pane`
0.9.20, which sends the flags. Not yet checked on the desktop.
