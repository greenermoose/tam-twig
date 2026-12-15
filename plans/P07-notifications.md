# P07 Notifications and on-screen display

**Status:** Not started. tam-twig 0.4.15 routes the calls it can and
reports the rest (W64). Phase PH07, placed in Tamlinux 0.9.x by Fred
on 2026-12-15; tam-twig version numbers are set when it starts. PH02, which it was to follow, is done.

## Goal

tam-dock becomes the session's notification server and shows the
on-screen display (OSD), so toasts, Do Not Disturb, and volume and
brightness feedback work again under tam-pane without another daemon.

## Why

The retired Quickshell shell owned `org.freedesktop.Notifications` and
drew the OSD. When tam-dock replaced it (tam-stem 39e4d49, 2026-12-02),
nothing took those over. Today:

- Nothing owns `org.freedesktop.Notifications`, so every notification
  is lost: `tam-notification-send`, `notify-send` from any app,
  `tam-crash-watch`, `tam-notification-battery`, `tam-notification-time`.
- `tam-osd` (volume, mute, brightness, audio output, reboot, shutdown,
  logout, browser downloads) sends `tam-shell -q osd show`, which no
  one serves.
- `tam-toggle-notification-silencing` (`notifications toggleDnd`),
  `tam-notification-wait` (`notifications ping`) and the dismiss key
  (`notifications dismissOne`) fail.

Since 0.4.15 tam-shell names these gaps on stderr instead of losing
them silently.

## Approach

One server inside tam-dock, built from parts it already has: libtam's
D-Bus layer (`tam_dbus_export`, as the tray's StatusNotifierHost uses)
and tam-atom layer-shell surfaces, as the bar and panels use. No new
packages and no extra process, in line with D288 and the energy rule.

Server:

- Own `org.freedesktop.Notifications` on the session bus while the dock
  runs. Implement `Notify`, `CloseNotification`, `GetCapabilities` and
  `GetServerInformation`, and emit `NotificationClosed` and
  `ActionInvoked`.
- Capabilities: `body`, `actions`, `persistence`, `icon-static`. Bodies
  are plain text; no `body-markup` and no hyperlinks.
- Honor `replaces_id`, `expire_timeout`, `urgency`, `image-path`, and
  the Tamlinux hints `tamlinux-glyph` and `tamlinux-exec-argv`.
  `tam-notification-send` already sends them.
- A click runs `tamlinux-exec-argv` as a literal argv through `tam-app`:
  no shell, bounded length, and only from a notification the user
  clicked. Other actions are reported back through `ActionInvoked`.
- Bound everything: summary and body length, the number of live
  notifications, and history size. Drop over the limit, never block.

Toasts:

- A layer-shell overlay surface stacked at one corner of one output.
  Toasts never take keyboard focus.
- Default timeouts: low 3 s, normal 5 s, critical until dismissed. An
  explicit `expire_timeout` wins.
- Click runs the action and closes the toast. A close control dismisses
  it. `tam-shell notifications dismissOne` closes the newest toast.

Do Not Disturb:

- `tam-shell notifications toggleDnd` replies `on` or `off`, as
  `tam-toggle-notification-silencing` expects.
- While on, only critical notifications show; the rest go to history.
- The state survives a dock restart (a flag under
  `~/.local/state/tamlinux`).

History:

- Keep the last notifications in memory, bounded, for a bar entry and
  panel. P05's Quick Controls milestone already expects a reachable
  "notification history" entry; this plan provides it.

OSD:

- The same overlay surface type, centred near the bar edge of the
  focused output, one at a time, each replacing the last.
- Shows the glyph, message and a level bar from `value` and `max`, for
  `duration` ms or a short default.
- `tam-osd` already builds the JSON payload. The dock needs a bounded
  JSON transport for it, like `menu open`; the plain shell control
  arguments are limited to 256 bytes without tabs or newlines.
- `osd close` hides it at once (the browser download worker uses it).

## Versions

1. **Server and toasts.** Own the name, `Notify`/`CloseNotification`,
   capabilities and server information, toast surface, timeouts,
   `replaces_id`, click-to-run argv, `dismissOne`, `ping`. Headless tests
   in the style of `tests/control-routing.lua` with a session bus.
2. **Do Not Disturb and history.** `toggleDnd`, critical-only while on,
   persisted flag, bounded history, bar entry and panel, reachable from
   Overflow.
3. **OSD.** Payload transport, `osd show` / `osd close`, level bar,
   replacement and timeout. Switch `tam-osd` callers' tests from
   "best effort without a provider" to checking the request reaches the
   dock.
4. **Acceptance.** Fred's desktop trial on bosgame: notifications from
   apps and `tam-notification-send`, DND on and off, the volume and
   brightness keys, a crash-watch toast, both bar edges, a dock restart
   with toasts showing.

## Acceptance

- `busctl --user call org.freedesktop.Notifications ... GetServerInformation`
  answers from tam-dock; `tam-notification-wait` returns.
- `notify-send` and `tam-notification-send` show a toast; `-r` replaces
  it; `--exec` runs its argv once on click and nothing on dismiss.
- An oversized, markup-laden or malformed notification shows plain,
  truncated text or is refused; the dock keeps running.
- DND: `tam-toggle-notification-silencing` flips state and announces
  it; a normal notification while on reaches history only; a critical
  one shows.
- OSD: volume and brightness keys show one replacing OSD with the
  right level; it disappears on time and on `osd close`.
- Idle cost: no timers or wakeups while nothing is showing; compare
  idle CPU with and without the server.
- tam-shell no longer reports notifications or osd as missing.

## Dependencies

None new. Uses libtam D-Bus and tam-atom, which tam-dock already links.
Keep `arch/dependencies.md` unchanged unless that proves wrong.

## Risks

- **Another server already owns the name** (a leftover daemon or a
  second dock). Request the name without replacing an existing owner,
  log once, and keep the dock running; tam-shell then reports the gap.
- **Toasts sent before the dock is up are lost.** `tam-notification-wait`
  covers Tamlinux's own senders. Bus activation of the dock service is
  an open point.
- **A click action as an attack path.** Only `tamlinux-exec-argv` runs,
  as a literal argv through `tam-app`, never through a shell, and only
  on the user's click.
- **Focus.** Toasts and the OSD must never take keyboard focus from the
  window the user is typing in.

## Open points for Fred

- Where does PH07 go? It restores function lost in the Quickshell
  retirement, so the recommendation is to do it right after PH02,
  ahead of grouped app switching (PH03).
- Which output shows toasts: the focused output, a fixed one, or every
  output? Which corner?
- Should a D-Bus activation file start the dock service when an app
  notifies before the session is ready?
- Should history survive a dock restart or logout?

## Not in this plan

Other services the retired shell provided are separate work, and
tam-shell names each one: the picture-grid image picker (a text list
stands in since 0.4.15), the media player switch (`media sourceSwitch`),
reminders, emojis, the desktop background (`background set/refresh`,
nothing draws a wallpaper under tam-pane), and following the Tamlinux
theme and text size (ROADMAP 0.8.2).
