# B9: An alerting applet has no red background

- **Status:** Fix available
- **Severity:** low
- **Affected versions:** tides from commit 6f45731 (0.4.95); agents since its icon has a colour
- **Fixed in:** 0.4.96
- **Reported:** 2026-12-29, by Fred
- **Found by:** `tests/selected-headless.lua`

## What happens

Tides or agents asks for attention, and its item in the dock looks normal.

## What should happen

The item has the red background of an alert, also while its panel is open.

## Steps to reproduce

Run `lua tests/selected-headless.lua build/tam-dock` on 7cbb279.

## Cause

Tides moved from a button to a canvas, so that it can draw its wave. A
button's background comes from its style. The canvas drew a background only
for a selected item.

## Fix and verification

The canvas draws the background for an alert too. The test fails on the old
code and passes on the new. Not yet seen on the desktop.
