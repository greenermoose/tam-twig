# P16 — Controls the dock still lacks

**Status:** not started, and in no Tamlinux version. Checked against tam-twig
0.4.65 on 2026-12-27.

## Goal

A user can set up the computer's hardware, stop a program that misbehaves and
change the Tamlinux version from the dock. Fred listed these as jobs for the
dock itself, not for applets ([P15](P15-applets.md)).

## What exists and what is missing

| Control | Today | Missing |
| --- | --- | --- |
| USB devices | System information lists their names. | A panel to see each device and eject a drive safely. |
| Cameras | The recording menu finds webcams. | A panel that lists cameras, shows which is in use and offers a preview. |
| Microphone | The audio panel chooses the input. | A level meter, to check that it hears you. |
| Screen blank and sleep | Blanks after five minutes. Other times need an edit to `idle.lua`. | Settings for blank, suspend, hibernate and closing the lid. |
| Programs | System information opens `btop`. | A list that can end a program, and force it if needed. |
| Tamlinux version | The version widget shows the version and notes. | Upgrade, and return to the previous version. |

## Versions

One control for each version, the most useful and least risky first. The order
may change when Fred starts the phase.

- **0.9.0** Screen blank and sleep times, saved to `idle.lua`. Offer hibernate
  only where `tam-hibernation-available` succeeds.
- **0.9.1** The microphone level, measured only while the panel is open.
- **0.9.2** Programs: sort by CPU or memory, search, end, then force. Ask
  before each. Refuse to end the compositor, the session or the dock.
- **0.9.3** USB devices.
- **0.9.4** Cameras. First find out whether PipeWire and the capture portal can
  say which program is using one. If not, leave that part out.
- **0.9.5** Upgrade and return. The panel only runs the existing Tamlinux
  upgrade engine in `tam-bud`. It needs a tested way back on real hardware
  before it ships.

## Acceptance

- Each panel works by keyboard and pointer on both edges, and closes and
  returns focus like the others.
- A control that can only read says so. It never shows a switch that does
  nothing.
- A failed upgrade leaves the running version in place and says so.
- No panel wakes the computer while it is closed.
- Fred's desktop trial of each.

## Dependencies and risks

- Follows PH05, which puts the common controls in one place.
- Ejecting a drive and upgrading need permission from the user each time.
- Ending a program loses unsaved work, so nothing is ended with one click.

## Open points

- Does Fred want the program list in the dock, or is `btop` enough?
