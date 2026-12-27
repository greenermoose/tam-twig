# P15 — Applets in their own programs (tam-lets)

**Status:** designed 2026-12-27 against tam-twig 0.4.65. Nothing is built.
Waits for Fred to approve this design and the new public repository (NB43).

## Goal

Weather, tides, calendar, agents, system information and monitor each run as
their own program from a new repository, `tam-lets`. If one stops or hangs,
the dock drops its widget and keeps running. Together they cost no more power
at rest than the dock in Tamlinux 0.8.12.

Network, sound, Bluetooth, power, display, keyboard, clock and tray stay in
`tam-dock`.

## Shape

- **One program file, one process per applet.** `tam-lets tides` runs the
  tides applet. The six share one file on disk and in memory, and each can
  fail alone.
- **The dock starts them.** It starts an applet when the layout names it and
  stops it when the layout no longer does. Layout and settings names stay as
  they are (`fred.tides`), so nobody edits a file.
- **The dock draws the bar; the applet draws its panel.** The applet sends
  its icon, label and hover text. The dock places them, handles a narrow bar
  and Overflow, and passes on clicks. No applet can delay the bar's drawing.
- **The calendar has no item of its own.** The clock stays in the dock, and a
  click on it opens the calendar applet's panel.

## How they talk

The dock makes a connected pair of sockets and gives one end to the applet as
it starts. There is no socket file and nothing for another program to connect
to. When either side ends, the other sees the connection close.

Messages are lines of tab-separated `key=value` fields, escaped as in
`tam-pane msg subscribe`.

From the dock:

    hello     version=1  id=fred.tides  edge=top
    settings  json=...
    edge      edge=bottom
    open      output=DP-1  x=812  hover=1
    close
    action    name=refresh

From the applet:

    item      icon=...  text=...  tip=...  style=normal|alert  shown=1
    panel     state=open|closed|entered|left
    save      json=...

The dock remains the only program that writes `settings.json`; `save` asks it
to. A line is at most 64 KiB, a label 128 bytes and hover text 2 KiB. Text
must be valid UTF-8. An applet that breaks these rules is stopped.

## Panels

A program cannot attach a popup to another program's window, so the applet
opens its own panel against the edge that `edge` names, at `x` on `output`.
The dock already reserves its space, so the panel lands beside the bar. After
a drag to the other edge the dock sends `close`, then `edge`.

A panel closes on Escape, when it loses the keyboard, or when the dock sends
`close`: another panel opens, the desktop is clicked, the screen locks or the
layout changes. For a panel opened by hovering, `entered` and `left` let the
dock keep its present rule of closing once the pointer has left both.

`tam-pane` already supports a panel that takes the keyboard when used and
gives it up on a click elsewhere. `tam-atom` offers only always or never, so
it needs that third choice. **Prove this first**, with the tides panel on both
edges, before moving any more code. If it does not feel the same as today's
popups, stop and ask Fred.

## When an applet fails

- **It stops.** The connection closes. The dock removes the widget and starts
  the applet again once. After a second failure the widget stays away until
  the dock reloads or Fred logs in again. The journal says which and why.
- **It hangs.** The dock never waits for an applet: its end of the connection
  does not block. If messages back up, or a second click arrives before the
  first was answered, the dock stops the applet and treats it as a failure.
  No timer checks on applets, so checking costs nothing at rest.
- **The dock stops.** Each applet sees the connection close and exits.

## Power

Measured on `bosgame` on 2026-12-27 for 45 seconds with panels closed, all at
the same time, using Fred's layout, private state and no provider requests
(`tests/idle-cost.lua`):

    dock                   CPU ms/s   switches/s   helpers, CPU ms/s
    0.8.12 (0.4.61)            2.61         7.49                11.3
      without the applets      2.71         7.64                12.4
    0.4.65                     2.93         7.56                13.3
      without the applets      2.66         7.60                12.7

Today's applets cost nothing that can be measured at rest: the differences
between rows are noise. So the budget is strict. An applet may wake only when
it has something due, such as the next forecast, and never on a short repeating
timer.

- **Pass:** the dock and all applets together stay within the 0.8.12 row,
  allowing for the spread of three runs of each.
- **Memory:** separate programs will use more. Fred's running dock uses about
  10 MB of its own. Aim for under 3 MB for an applet that has not opened its
  panel, by connecting to the display only when a panel first opens. That
  number is a target, not a measurement; NB44 measures it.

Two limits of this measurement: real provider requests were off, and it does
not show the cost in watts.

The dock's own cost is mostly the helpers it runs, not its widgets. Reducing
that is separate work, and would help more than anything here.

## Code that moves

About 10,500 lines in the six widget files, and `forecast-io`, move to
`tam-lets` with their tests. Three files are used on both sides: `dock-json`,
`dock-util` and `dock-data` (about 1,450 lines). Neither side keeps a copy:
the parts both need go to `libtam` first.

Tides follows the place that weather detected, which it reads today from the
weather widget in the same process. Weather will save the detected place in
its existing private cache, and tides will read it there.

## Steps

1. **NB44, first half: the connection.** The dock side, a small test applet,
   and tests that it can crash, hang, flood and send nonsense while the bar
   keeps working. The third keyboard choice in `tam-atom`.
2. **NB44, second half: tides.** Move it, prove the panel on both edges and
   after a drag, and measure CPU, switches and memory three times.
3. **NB45:** weather, calendar, agents, system information, then monitor.
   Measure all six together. Remove the old code from the dock as each moves.
4. **NB46:** Fred uses them daily.

## Decisions for Fred (NB43)

1. **The public repository `tam-lets`,** started from `tam-idol`. Recommended:
   yes. Agents do not create it before he says so.
2. **One program with six names, or six programs?** Recommended: one. It
   builds once and shares memory, and each applet still runs and fails alone.
