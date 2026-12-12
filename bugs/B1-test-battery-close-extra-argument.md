# B1: tam-desktop-test stops when it closes its test terminals

- **Status:** Fixed on dev
- **Severity:** medium
- **Affected versions:** 0.4.16 and 0.4.17 (Tamlinux 0.7.26)
- **Fixed in:** W67
- **Reported:** 2026-12-12, by claude-sonnet-5-5 during the 0.7.26 Test

## What happens

Phase 5 aborts with `tam-pane msg dispatch close 0x6 1` returning 1.
The run stops as ABORTED.

## What should happen

Both test terminals close and all seven checks pass.

## Steps to reproduce

Run `tam-desktop-test --workspace N` on a tam-pane session, with an
empty workspace N that the focused output shows.

## Cause

`tests/test-battery`, `Runner:run_phase_5`, passes
`window.address:gsub("^pane:", "")` as the last argument. Lua's gsub
also returns the match count, so `1` is sent too and tam-pane rejects
it. The Python version before 12511cb did not have this.

## Fix and verification

Pass the stripped address as a single argument. A scratch copy with the
same argument fix passed 7/7 on the installed 0.7.26.
