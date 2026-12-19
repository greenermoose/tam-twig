# B2: tam-desktop-test needs a workspace the focused output will show

- **Status:** Fixed (on `dev`, pending next release/install)
- **Severity:** low
- **Affected versions:** 0.4.17; the same request behaves the same on
  tam-pane 0.7.59 and 0.8.30
- **Fixed in:** `tam-twig` `dev` (pending next version)
- **Reported:** 2026-12-12, by claude-sonnet-5-5 during the 0.7.26 Test

## What happens

With three outputs, `tam-desktop-test --workspace 8` aborts with
`Staging workspace did not become active` when the focused output is
not the one that receives tag 8.

## What should happen

The test picks or checks a workspace that the focused output shows, or
says which number to use.

## Steps to reproduce

Focus the first output of a three-output desktop and pass the second
output's slot (8).

## Cause

`tag view N` selects a desktop set across outputs (7, 8, 9). The test
expects the focused output to show N itself.

## Fix and verification

Fixed in `tests/test-battery` (also added `O_CLOEXEC` to the live test
lock fd so background `tam-copy --primary` helpers do not hold the
lock after a run):

- `snapshot_initial_state()` queries `tam-pane msg desktop` and stores
  the desktop mode, set count, and output order (`_parse_pane_desktop`).
- `_resolve_staging_tag()` maps the requested staging tag in Set mode
  (`mode == "S"`, `outputs >= 2`) to the focused output's slot in the
  same desktop set (clamping to `count` when a requested tag exceeds
  the available sets, e.g. tag 9 on a two-output desktop). Mirror,
  independent, and single-output modes keep the requested tag unchanged.
- `select_staging_tag()` checks occupancy, dispatches `tag view`, and
  waits on the resolved tag; `launch()` checks the mapped window
  against that resolved tag. Phase 2 records a detail note when the
  requested tag was mapped.

Verified with `lua tests/run.lua tests/test_desktop_battery.lua` (8/8
pass) and live on `bosgame-tamlinux` via
`TAMLINUX_DESKTOP_TEST=/home/fred/Code/tamlinux/tam-twig/tests/test-battery tam-desktop-test`
(default tag 9, `run-CW3i14`, 7/7 pass in 0.64 s; Phase 2 recorded
`Set mode mapped tag 9 to focused output DP-1 tag 8`). Confirmed via
`fuser` that `/run/user/1000/tamlinux-desktop-test.lock` is released on
exit and all outputs returned to Set 1.
