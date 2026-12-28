# P15 — Applets in their own programs (tam-lets)

**Status:** approved by Fred on 2026-12-27 (NB43). The connection (NB44) and
tides (NB65) were built the same day in tam-twig 0.4.66 and tam-lets 0.1.0.
Fred accepted tides on Tamlinux 0.9.1. Weather and the settings messages
(NB45a) are built in tam-twig 0.4.70 and tam-lets 0.2.0, and agents
(NB45b) in tam-twig 0.4.71 and tam-lets 0.2.1, and system information
(NB45c) in tam-twig 0.4.73 and tam-lets 0.2.2. The calendar is built in
tam-twig 0.4.74 and tam-lets 0.3.0, and the monitor in tam-twig 0.4.78
and tam-lets 0.3.1.

## Goal

Weather, tides, calendar, agents, system information and monitor each run as
their own program from a new repository, `tam-lets`. If one stops or hangs,
the dock drops its widget and keeps running. Together they cost no more power
at rest than the dock in Tamlinux 0.8.12.

Network, sound, Bluetooth, power, display, keyboard, clock and tray stay in
`tam-dock`.

## What belongs in the dock

Fred's rule, as the earlier plan recorded it on 2026-12-22: if the dock does
not work right when a part is removed, that part is core. If the dock is only
a handy place to see, start or control something, that thing is an applet.
The six applets above are already chosen; the rule is for later ones.

It follows that the dock must work without `tam-lets` installed. A missing
applet shows nothing in the bar, and its entry stays in the layout file.

## Shape

- **One program file, one process per applet.** `tam-lets tides` runs the
  tides applet. The six share one file on disk and in memory, and each can
  fail alone. Each names its process after itself, so a process list shows
  `tam-tides`, `tam-weather`, `tam-calendar`, `tam-agents`, `tam-sysinfo` and
  `tam-monitor`.
- **The dock starts them.** It starts an applet when the layout names it and
  stops it when the layout no longer does.
- **A panel can open without a bar item.** Meta+Ctrl+D opens monitor today
  even when the layout leaves it out. The dock then starts the applet for that
  panel and stops it when the panel closes.
- **Names stay as they are.** Widget IDs (`fred.tides`), settings, `tam-shell`
  calls, and cache, settings and state files do not change. Nobody edits a
  file, and going back to an older dock loses nothing.
- **The dock draws the bar; the applet draws its panel.** The applet sends
  its icon and label. The dock places them, handles a narrow bar
  and Overflow, and passes on clicks. No applet can delay the bar's drawing.
- **The calendar has no item of its own.** The clock stays in the dock, and a
  click on it opens the calendar applet's panel. The dock starts the calendar
  when that panel first opens, because it has nothing to do before then.

## How they talk

The dock makes a connected pair of sockets and gives one end to the applet as
it starts. There is no socket file and nothing for another program to connect
to. When either side ends, the other sees the connection close.

Messages are lines of tab-separated `key=value` fields, escaped as in
`tam-pane msg subscribe`.

From the dock:

    hello     version=1  id=fred.weather  settings={...}
    open      output=DP-1  edge=top  x=812  bar=34  gap=0  hover=1  back=0  serial=3
    close
    click     button=middle|right
    action    name=refresh
    settings  json={...}
    saved     ok=1

From the applet:

    ready     version=1  actions=refresh,next
    item      icon=...  text=...  style=normal|alert  shown=1
    panel     serial=3  state=open|closed|entered|left|pinned|back
    done
    save      json={...}

`tam-lets` keeps the full description, in its `arch/connection.md`. Tides did
not need everything first designed here. `open` names the edge, so there is
no message for a changed edge, and there is no hover text because the dock
never showed any for tides. `settings` and `save` came with weather, the first
applet that has settings. The calendar is the first to save any, and it
added `changed`, which tells the dock to read the events again.

`ready` answers `hello`. The dock stops an applet whose version it does not
know. `actions` lists the calls the applet accepts, such as `tam-shell
fred.agents next`, so the dock can answer `ok` or `unknown` without waiting.
`click` carries the other two buttons, which each applet uses in its own way:
on agents, the middle button shows the next agent and the right one starts it.
`done` means a `click` or `action` was received, not that its work is finished.

`open` without `x` centers the panel, for a panel opened from the keyboard.

The dock remains the only program that writes `settings.json`; `save` asks it
to. A line is at most 64 KiB, a label 128 bytes and hover text 2 KiB. Text
must be valid UTF-8. An applet that breaks these rules, or sends more than 200
messages in a second, is stopped.

## Panels

A program cannot attach a popup to another program's window, so the applet
opens its own panel against `edge`, at `x` on `output`.
The dock already reserves its space, so the panel lands beside the bar. After
a drag to the other edge the dock sends `close`, and the next `open` names the
new edge. `serial` numbers each opening, so a late answer about an older panel
is ignored.

A panel closes on Escape, when it loses the keyboard, or when the dock sends
`close`: another panel opens, the desktop is clicked, the screen locks or the
layout changes. For a panel opened by hovering, `entered` and `left` let the
dock keep its present rule of closing once the pointer has left both.

A press outside the panel closes it and does nothing else, as with the dock's
popups. That needed `tam-pane` 0.9.7 and 0.9.8, and a third keyboard choice in
`tam-atom` 0.6.23, which had only always and never.

Tides proved this: its panel is the same as the old popup to the pixel, in the
same place, and passes the same input test on both edges. So does weather's.
If a later panel does not feel the same as a popup, stop and ask Fred.

A panel opened by a key or `tam-shell` was a card of a fixed size inside the
dock. An applet's looks like its clicked panel and fits its content. Fred kept
that for weather on 2026-12-28.

## When an applet fails

- **It stops.** The connection closes. The dock removes the widget and starts
  the applet again once. After a second failure the widget stays away until
  the layout changes, `tam-shell reload` runs or Fred logs in again. A failure
  more than ten minutes after a start counts as the first. The journal says
  which and why.
- **It hangs.** The dock never waits for an applet: its end of the connection
  does not block. If messages back up, or a click finds an earlier one without an
  answer for more than a second, the dock stops the applet and treats it as a failure.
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
  panel, by connecting to the display only when a panel first opens.

Tides, measured the same way on 2026-12-27, three docks of each at once:

    dock                   CPU ms/s        switches/s
    0.8.12 (0.4.61)        2.64 to 2.75    7.67 to 7.73
    0.4.66 with tides      2.70 to 2.82    7.73 to 7.98
      tides alone          0.000           0.000

That is inside the spread between runs of one dock (2.61 to 2.93 above). Tides
uses 0.2 to 0.3 MB of its own before its panel opens, and 0.8 MB after.

With weather too, on 2026-12-28 with the stock layout, three docks of each:

    dock                          CPU ms/s        switches/s
    0.8.12 (0.4.61)               2.38 to 2.67    7.76 to 7.87
    0.4.70 with tides, weather    2.54 to 2.65    7.71 to 7.87
      weather alone               0.000           0.000

Two limits of this measurement: real provider requests were off, and it does
not show the cost in watts.

The dock's own cost is mostly the helpers it runs, not its widgets. Reducing
that is separate work, and would help more than anything here.

## Code that moves

About 10,500 lines in the six widget files, and `forecast-io`, move to
`tam-lets` with their tests. So do the helpers only they use: the
`fred.agents` usage scripts, `fred-monitor-layout` and `manage-event.lua`.
Each move removes the old code from the dock in the same change.

Four files are used on both sides: `dock-json`, `dock-util`, `dock-data` and
`power-profiles` (about 1,650 lines). Power and system information both show
and set the power profile. Neither side keeps a copy: the parts both need go
to `libtam` first.

The clock and the calendar share one list of events. The clock shows a
countdown to the next one, so it keeps fetching events and writing the cache
(`fetch-events.lua`). The calendar reads that cache and edits `local.ics`. The
applet also sends `changed` after it edits, so the clock reads again at once.

Tides follows the place that weather detected, which it reads today from the
weather widget in the same process. Weather already keeps the detected place in
its private cache, with the request it answers. Tides now reads it there, and
only when it answers weather's present location.

## Steps

Each step leaves a dock that works and can be installed.

1. **NB44: the connection.** First, a test that lists every widget ID, setting,
   `tam-shell` call, shortcut, menu route and file the six applets use today,
   and fails if one changes. Then the dock side and a small test applet in
   `tests/`, with tests that it can crash, hang, flood, send nonsense or be
   missing while the bar keeps working. The third keyboard choice in
   `tam-atom`, and the matching behavior in `tam-pane`. Done in 0.4.66.
2. **NB65: tides.** Create `tam-lets`. Move the tides panel, prove it on both
   edges and after a move to the other edge, then move the rest. Measure CPU,
   switches and memory three times. Done in 0.4.66.
3. **NB45: weather, agents, then system information.** `power-profiles` goes
   to `libtam` here. Weather is done in 0.4.70 (NB45a) and agents in 0.4.71
   (NB45b), and system information in 0.4.73 (NB45c).
4. **NB66: calendar, then monitor.** These two are tied most closely to the
   dock. Check that an event added in the calendar reaches the clock as soon
   as it does today. The calendar is done in 0.4.74 and the monitor in
   0.4.78. Measure all six together, and correct the Guide pages
   that say widgets are compiled into `tam-dock`.
5. **NB46:** Fred uses them daily.

## Later applets, no version yet

By the rule above, and Fred's own list, these could follow the first six:

- screen recording, the reminder and Night Light, which are buttons in the
  indicators widget (Do Not Disturb and Stay Awake stay in the dock)
- the disk speed test, clipboard panel, keyboard board and theme pickers

A process for one button may cost more memory than it is worth. Tides uses 0.2
to 0.3 MB before its panel opens, so memory is not a reason against it. The commands behind these, such as
`tam-reminder` and `tam-journal`, stay where they are until then.

## Ideas not taken

The earlier plan linked the applets into `tam-dock` as a library. Then a crash
in one would still stop the bar, which is the main thing this plan prevents.
Loading them as plugins has the same fault. Sending whole panels to the dock
to draw would need a large protocol for charts and calendars.

## Decided by Fred on 2026-12-27 (NB43)

1. **The public repository `tam-lets`:** approved, and created.
2. **One program file or six?** One file, with a clear name for each applet. It
   builds once and shares memory, and each applet still runs and fails alone.
3. **Do weather and tides move into the calendar panel?** Fred noted that idea
   on 2026-12-20. Weather and tides stay separate for now. Their bar items,
   settings and shortcuts stay the same, and one can fail without the others.
   They share a program, so joining the panels later stays easy.
