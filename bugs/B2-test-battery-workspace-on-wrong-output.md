# B2: tam-desktop-test needs a workspace the focused output will show

- **Status:** Confirmed
- **Severity:** low
- **Affected versions:** 0.4.17; the same request behaves the same on
  tam-pane 0.7.59 and 0.8.30
- **Fixed in:**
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

Not fixed. Pass the focused output's slot.
