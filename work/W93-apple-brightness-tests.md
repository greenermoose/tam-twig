W93 FIX THE STALE APPLE BRIGHTNESS TESTS

Date: 2026-12-24
AI harness: Claude Code 2.1.358
AI model: claude-sonnet-5-6

GUIDANCE

  Fred: "Start the plan", after a plan for a Tamlinux 0.8.11 slice (row 39b).

CAUSE

  tam-stem 0.3.16 (f956ce4) made tam-brightness-display-apple run pkexec
  through the tam-pkexec beside it. Two tests here still expected a direct
  pkexec call, so make test stopped before later stages.

DONE, 0.4.43

  - The source check expects the tam-pkexec route and still refuses sudo.
  - The denial and retry case stands in a tam-pkexec that calls the stub
    pkexec. The real helper's text-console prompt is not covered here.
  - No product code changed.

VERIFIED

  test_display_power_helpers.lua passes. make test passes to the end on
  bosgame, outside the sandbox.

HANDOFF

  No Tamlinux version includes 0.4.43 yet.
