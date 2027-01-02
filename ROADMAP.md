# tam-twig roadmap

tam-dock is the native Wayland bar, menu, and dock for Tamlinux.

- **Current version:** 0.4.121 on dev. The version panel headings read `System Software` and `Applications` (W166). `quicklaunch.grid` opens `tam-grid --gui` from Quick Launch (NB91). `quicklaunch.knox` opens `tam-knox --gui` from Quick Launch (NB90). `Meta+G` opens the offline Guide for the focused Tamlinux program, or Guide home (`index.html`) directly (NB40). Learn → User Guide and links in the version panel open the native Guide (tam 0.128.0). All six `tam-lets` applets have integration, failure-isolation, and paired idle/refresh measurements against 0.8.12 ([W159](work/W159-nb66c-applets-integration)). A program in `~/.local/bin` comes before the packaged one in the dock, the services and the session ([W143](work/W143-local-commands-first)). A program picked in Go shows its window's frame at once ([W142](work/W142-launch-notice)). The dock is the Glance design: weather, tides and agents in words, and a gear in the place of Overflow. The version opens the components and their release notes ([W140](work/W140-glance-dock)). It needs `tam-lets` 0.4.1. The Go menu shows the About message from its own entry in the rail ([W138](work/W138-go-menu-about)). The Go menu has a System section in its rail ([W135](work/W135-go-menu-system-section)) and grows down as far as the display allows ([W136](work/W136-go-menu-grows)). The dock workshop shows Essentials and Windows beside the dock itself. Theme background menu rows, the `backgrounds` provider, `tam-menu-images`, and the retired `imagepicker`/`background` targets in `tam-shell` are removed (P44). `tam-shot` and `tam-pick` replace `grim` and `slurp` for screenshots and region picking. Grow can build the dock with `tam-workshop-showcase` in it. The monitor panel runs as an applet from `tam-lets` 0.3.1; install the two together. Back to System works by pointer from an applet's panel. The tag hover marks a display focused only when the compositor says so ([B8](bugs/B8-tag-hover-shows-every-display-focused.md)). The session tests no longer overwrite the live desktop's compositor socket ([B7](bugs/B7-test-overwrites-session-socket.md)). The calendar runs as an applet from `tam-lets` 0.3.0, started when the clock's panel first opens. System information runs as an applet from `tam-lets`, and the power profile code both panels use is in `libtam`. In the workshop showcase, Meta does what it does on the desktop (tam-pane 0.9.20). The Agents widget runs as an applet in a process of its own, from `tam-lets`, with its usage scripts. Weather runs as an applet in a process of its own, as tides does, and the dock sends applets their settings and saves them. `tam-workshop-showcase` runs designs of the dock on one display ([P17](plans/P17-workshop.md)). Tides runs as an applet in a process of its own, from `tam-lets`. Meta+left drag moves the dock between the top and bottom edges. Set Mode shows each display’s reachable tags. The weather and tide widgets make a loose cache private again when they next save it. `fred.tides` shows NOAA predictions for the nearest tide station within 25 km, and names its source. Meta+L shows the name of the new layout on screen. Crash Capture shows only where systemd runs. Install > AUR also needs `yay` ([B6](bugs/B6-package-items-on-new-arch.md)). Install > Package, AUR and Font, and Remove > Package, show only with `pacman` ([B5](bugs/B5-package-items-without-pacman.md)). Sudoless Docker shows only where Docker is installed. Passwordless Sudo and Fido2 are hidden where they cannot work. Remove > Security > SSHD shows on every supported system when SSH is on (needs `tam-stem` 0.3.20). The time zone pickers work without systemd (`tam-timezone`, [B4](bugs/B4-timezone-needs-systemd.md)). The session owner keeps a child's environment until exec, so `tam-desktop` no longer stops at random with "Bad address". `tam-dock` compiles file by file. `tam-input` fills in template fields as preedit and inserts the result on Enter (KB23). `tam-input` replaces a typed abbreviation when Space follows it (KB22). `tam-input` follows keymap and layout changes instead of exiting, shows pending Compose keys as preedit and loads user Compose sequences from the actions files (KB20). `tam-macro` is rewritten in C17 against `libtam-actions`, `libtam-keymap`, and `libtam` with no Lua, FFI, or `libxkbcommon` dependency (KB10), preserving every legacy `macros.json` command, message, exit status, and byte-identical `tam-pane/macros.lua` generation until import, adding `import [--preview]` (gated on `tam-pane msg actions`, removing `macros.lua`, rolling back on reload failure, keeping `macros.json` untouched) and `export`, refusing legacy `replace` after import, and skipping `macros.lua` in `session-owner.lua` and `tam-pane.lua` once the user `actions` file exists. `tam-macro` calls `tam-pane msg insert-text` first (KB06), leaving the clipboard unchanged in text-input editors, falling back to guarded copy-and-paste with a clipboard-replaced notice only on `no-editor`, `terminal-multiline`, or an older `tam-pane` returning `unknown command`, and refusing without pasting on every other refusal or uncertain result. `tam-macro` talks only to `tam-pane` (KB02), with all Hyprland generation, reload, cleanup, active-window, and dispatch code removed while keeping byte-identical `tam-pane/macros.lua` output, offline `list` and `sync --pane-only`, and clear missing-socket errors on live commands. Both session branches and the bare `tam-input` default use `compose:menu` (KB01), keeping Caps Lock for the chord composer while preserving `shift:both_capslock_cancel` and group toggles. Menu and pinned application buttons start without GTK, and terminal programs open in the Tamlinux terminal. Apps started from the menu get the login's software drawing settings. The GTK-free session starts IBus without the GTK emoji extension. The monitor widget has a test mode, so dock tests no longer query real monitors. The session's portal settings send file selection and every other default to Tamlinux's own portal, and startup works without the GTK portal. Native input and file selection are available for the clean Arch profile. Provides the graphical session (D303): the session launcher and owner, `tam-pane.lua`, `tam-dock` with its start script, menus, `fred.*` helpers, the capture portal, the session's user units, the commands that need a running `tam-pane` session, and the native clipboard commands (`tam-copy`, `tam-paste`, `wl-copy`, `wl-paste`).
- **Next** — The monitor follows into `tam-lets` ([applet slices](#applet-slices--p15)). Also open: Fred's desktop trial of PH07 (notifications and on-screen display). PH03 grouped app switching follows both. Fred asked for PH07 on 2026-12-21, ahead of its 0.9.x slot; no Tamlinux version includes it yet. (D303 moved the graphical session and capture portal here from `tam-stem`.)
- **Versioning** — Bump the patch version with each code change in a development series. Each minor series starts at patch 0. Planned patch numbers show the intended order and may move as work lands. The phase plans describe the scope and acceptance checks for each series. Tamlinux releases have their own version sequence.

## Phase summary

| Phase | Versions | Goal | Plan | Status |
| --- | --- | --- | --- | --- |
| PH01 | 0.1.x–0.2.0 | Native layout and menu parity | [P01](plans/P01-native-dock.md) | Complete |
| PH02 | 0.2.1–0.4.x | Widget and panel parity and session integration | [P02](plans/P02-desktop-parity.md) | Done (accepted in Tamlinux 0.7.27, 2026-12-13) |
| PH03 | 0.5.x | Optional grouped app switching | [P03](plans/P03-grouped-app-switching.md) | Planned |
| PH04 | 0.6.x | Go search, actions, and window switching | [P04](plans/P04-go-search.md) | Planned |
| PH05 | 0.7.x | Quick controls for network, audio, and display | [P05](plans/P05-quick-controls.md) | Planned |
| PH06 | 0.8.x | Optional edge reveal and desktop polish | [P06](plans/P06-reveal-and-polish.md) | Planned |
| PH07 | 0.4.33–0.4.35 | Native notification server and on-screen display | [P07](plans/P07-notifications.md) | In Develop; Fred's trial open |
| PH09 | 0.4.68– | Graphical workshops: try designs of the dock before choosing one | [P17](plans/P17-workshop.md) | In progress; next slice in [the project plan](https://github.com/greenermoose/tamlinux/blob/dev/plans/P42-workshop.md) |
| PH08 | 0.9.x | Sleep times, microphone level, programs, USB, cameras and upgrades | [P16](plans/P16-system-controls.md) | Planned |

The applets move to `tam-lets` in the 0.4.x series, before PH03. See
[Applet slices](#applet-slices--p15).

## Later, no version yet

- Screen recording, the reminder, Night Light, the disk speed test, clipboard panel, keyboard board and theme pickers may follow the first six applets to `tam-lets`. Tides uses 0.2 to 0.3 MB before its panel opens, so memory is no reason against it ([P15](plans/P15-applets.md#later-applets-no-version-yet)).
- Install > Package and Font, and Remove > Package, work with `apk`, `xbps` and Portage as well as `pacman`. This needs a design first: package names differ between the systems. AUR stays on Arch. Until then the items are hidden without `pacman`; Fred chose this on 2026-12-25.

## Decided

- On 2026-11-28, Fred chose parity first. Grouped app switching follows the replacement trial. [Dock research synthesis](ideas/synthesis.md)
- On 2026-11-28, Fred chose an optional app strip in the existing bar and separate milestones for Go, quick controls, and reveal.

## Phases and milestones

### Phase PH01: Native dock and menu — [P01](plans/P01-native-dock.md)

#### 0.1.x — Native bar foundation

| Version | Milestone | Status |
| --- | --- | --- |
| **0.1.0** | Top and bottom layer surfaces, clock, desktop-entry pins, and prototype Go. Fred passed the desktop trial on both edges after the fractional-scale pointer fix in tam-pane 0.4.7. [Trial record](work/W7-bottom-edge-input) | Done (2026-11-29) |
| **0.1.1** | Reload the three layout groups, edge, visibility, output selection, and work-area reservation. Keep the last valid layout after an invalid edit. Center the clock or configured anchor when the groups fit. [Development record](work/W8-live-layout) | Done (2026-11-29) |
| **0.1.2** | Go uses a grabbing layer popup on the initiating output. Seat-driven checks cover inward placement, pointer and keyboard input, outside dismissal, and focus return. [Development record](work/W10-anchored-go) | Done (2026-11-29) |
| **0.1.3** | When the groups no longer fit, keep the center anchor and a named overflow control. List displaced controls in layout order with a named Go entry. Restore the full row as width returns. | Done (2026-11-29) |
| **0.1.4** | Go, Start, Quick Launch, and Apps share the native menu. An isolated preview exercises the existing tam-pane gestures. [Development record](work/W12-menu-routes) | Done (2026-11-29) |
| **0.1.5** | Catalogs reload live. Native routes resolve aliases, evaluate guards and checked state, and populate Font and Text Size. [Development record](work/W13-menu-catalog) | Done (2026-11-29) |
| **0.1.6** | Native select and input preserve the existing result files and cancellation. Fred passed the nested preview on 2026-11-29. [Development record](work/W14-menu-prompts) | Done (2026-11-29) |

Exercise both edges, asymmetric groups, narrow and mixed-scale outputs, and output removal and return. Change the edge or hide the bar with a popup open and verify it closes before its anchor disappears. Verify the configured work area and that widget clicks still invoke their own actions.

### Phase PH02: Desktop parity — [P02](plans/P02-desktop-parity.md)

Fred checked the dock widgets on three computers and accepted the dock with
Tamlinux 0.7.27 on 2026-12-13. That closes the "desktop trial pending" rows
below, which keep the state they had when each version landed. Mirror mode and
live theme switching failed in the same trial and move to Tamlinux 0.9.

#### 0.2.x — Menu parity and first native widgets

| Version | Milestone | Status |
| --- | --- | --- |
| **0.2.0** | Close PH01 with native menu parity. Verified narrow layouts, Go, Start, Quick Launch, Apps, existing shortcuts, catalog and extension behavior against Tamlinux 0.7.8, prompt results and cancellation, and focus return. Automated checks passed on both edges, and Fred verified right-click and outside dismissal in the nested desktop. [Trial record](work/W15-menu-parity-trial) | Done (2026-11-29) |
| **0.2.1** | Add per-output native workspaces and hover-revealed indicators with existing settings and helper actions. [Work record](work/W16-native-widgets) | Done (2026-11-29) |
| **0.2.2** | Port `fred.tamversion` with milestone labels, identity hover, version notes, and keyboard access in Overflow. [Work record](work/W17-version-widget) | Headless checks passed, desktop trial pending |
| **0.2.3** | Port the clock label, countdown, format cycling, timezone picker, and read-only calendar with keyboard access in Overflow. [Trial record](work/W18-native-clock) | Done (2026-11-29) |
| **0.2.4** | Build against libtam 0.20.7. | Done (2026-11-30) |
| **0.2.5** | Port weather, with current conditions, hourly and daily forecasts, location controls, and keyboard access in Overflow. [Work record](work/W19-native-weather) | Desktop trial pending |
| **0.2.6** | Port tides with the 24-hour curve, pointer and keyboard scrubbing, range bar, four tides, location and units, with keyboard access in Overflow. Preserve its widget ID, settings, and location file. Needs tam-atom 0.4.11. [Work record](work/W20-native-tides) | Done (2026-11-30). Fred passed the nested preview. [Trial record](work/W21-bar-fixes) |
| **0.2.7** | Use the stock weather bar icons and center the bar controls vertically, from Fred's tides trial. [Work record](work/W21-bar-fixes) | Done (2026-11-30) |
| **0.2.8** | Complete the calendar panel with local event editing, journal actions, meeting links, agenda copy, and life-progress controls. Needs tam-atom 0.4.12. [Work record](work/W22-calendar-panel) | Done (2026-11-30). Fred passed the nested preview. |

#### 0.3.x — Remaining widgets and panels

Preserve the Tamlinux 0.7.8 widget IDs, settings, and helper contracts. Panels open inward from either bar edge.

| Version | Milestone | Status |
| --- | --- | --- |
| **0.3.0** | Restore the weather curve, split the calendar source, and port the keyboard layout switcher and native tam-keys launcher. [Work record](work/W23-weather-calendar-keyboard) | Development, desktop trial pending |
| **0.3.1** | Port the agents widget and its actions, fix audited bugs, and factor shared dock utilities. [Work record](work/W24-native-agents) | Development, desktop trial pending |
| **0.3.2** | Port system info with a C-native probe (no Python) and its existing actions. [Work record](work/W25-native-sysinfo) | Development, desktop trial pending |
| **0.3.3** | Port the network widget, panel, and actions. Verify the disconnected state. [Work record](work/W26-native-network) | Development, desktop trial pending |
| **0.3.4** | Port the Bluetooth widget, panel, and actions. Verify unavailable and disconnected devices. [Work record](work/W27-native-bluetooth) | Development, desktop trial pending |
| **0.3.5** | Port the audio widget, panel, and actions for volume, mute, and device selection. [Work record](work/W28-native-audio) | Development, desktop trial pending |
| **0.3.6** | Overflow as a Google-style icon grid with full-width Go. Progressive bar icons deferred until a seat-safe path exists; landed in 0.3.11. [Work record](work/W29-overflow-grid) | Development, desktop trial pending |
| **0.3.7** | Port the display widget, panel, and actions, including brightness where supported. [Work record](work/W30-native-display) | Done (2026-12-01). Fred passed the desktop trial. |
| **0.3.8** | Port the tray, keeping stable pins and icon slots, the drawer, and context menus. [Work record](work/W31-native-tray) | Development, desktop trial pending |
| **0.3.9** | Port the power widget, panel, and actions. [Work record](work/W32-native-power) | Development, desktop trial pending |
| **0.3.10** | Run the native widget and panel parity trial. Check stock and overridden layouts, workspaces across outputs, live helpers, disconnected devices, tray actions, and existing bar, menu, and panel calls. | Development rehearsed (W33), desktop trial pending |
| **0.3.11** | Seat-safe progressive bar icons: two intermediate rows keep the anchor plus the last five or two trailing controls with a flush-right Overflow; the Overflow grid lists only displaced controls. Pure keep-rule unit plus a headless width-ladder proof. | Development, desktop trial pending |

#### 0.4.x — Session integration and cutover

| Version | Milestone | Status |
| --- | --- | --- |
| **0.4.0** | Pin tam-atom, tam-dock, and native tam-keys in the Tamlinux source assembly. Start the selected surface owner through the existing UWSM user session. [Work record](work/W35-session-integration) | Development, desktop trial pending |
| **0.4.1** | Port `tamlinux.disk-speedtest` natively, extend `tam-dock` control socket/CLI (`menu` + `shell`), route `tam-menu` and `tam-shell` bar/menu/panel calls to the selected owner, and suppress Quickshell bar, `menu`, and `panels` under native ownership. [Work record](work/W36-owner-routing) | Development, desktop trial pending |
| **0.4.2** | Rehearse the pinned source install. Check login, logout, readiness, restart, graphical app launch scope, one owner per command, and a single reservation where requested. [Work record](work/W37-source-install-rehearsal) | Development rehearsed, desktop trial pending |
| **0.4.3** | Rehearse rollback to Quickshell on tam-pane with the same settings and repeat the desktop checks. Record Fred's parity trial before replacement and before starting the app strip. [Work record](work/W38-rollback-rehearsal) | Development rehearsed, desktop trial pending |
| **0.4.4** | Native D-Bus tray, BlueZ, NetworkManager and power-profile backends through libtam | Development |

### Phase PH03: Grouped app switching (0.5.x) — [P03](plans/P03-grouped-app-switching.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.5.0** | Bind the foreign-toplevel management protocol, apply complete state batches, invalidate closed handles, and expose exact-window activation. Add the opt-in running-apps entry and hide it when the protocol is absent. | Planned |
| **0.5.1** | Keep pins in place, merge verified desktop-entry matches, and show unpinned groups in the app strip. Give unresolved windows titled rows and generic icons. Add labeled overflow. | Planned |
| **0.5.2** | Launch from a stopped pin, activate a single match, or open a titled keyboard chooser for multiple matches. Keep pin launching available without the protocol and distinguish running and focused states beyond color. | Planned |
| **0.5.3** | Test pin order, zero/one/multiple matches, unresolved IDs, overflow, focus return, and activation across tags and outputs. Verify closed choices are removed without launching a replacement and activation is refused while locked. | Planned |

### Phase PH04: Go search and actions (0.6.x) — [P04](plans/P04-go-search.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.6.0** | Focus the query on open, rank exact routes and aliases ahead of partial matches, and keep ties stable. Show available saved favorites in configured order on an empty query. | Planned |
| **0.6.1** | Label routes, commands, and app launches. Use Enter for the primary action and offer a keyboard action list for favorite changes and named desktop-entry actions. Restore the query and selection on return. | Planned |
| **0.6.2** | Add a Windows route that searches titles and app names even with the strip off. Activate only the selected window, remove closed rows, and retain the query. Hide the route when the management protocol is unavailable. | Planned |
| **0.6.3** | Check exact alias ranking, unavailable favorites, keyboard actions and dismissal, and existing browse and prompt behavior. Verify a closed selection never invokes another row. | Planned |

### Phase PH05: Quick Controls (0.7.x) — [P05](plans/P05-quick-controls.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.7.0** | Open the same inward-facing panel from a named Go route and an optional bar entry. Keep the entry reachable in Overflow. | Planned |
| **0.7.1** | Add Wi-Fi status and toggle, output volume and mute, and supported brightness controls through the native panel services. Link to each full panel and disable unavailable controls. | Planned |
| **0.7.2** | Keep direct widget actions, tray overflow, and notification history independently reachable under width pressure. | Planned |
| **0.7.3** | Check all three entry points on both edges with pointer and keyboard, narrow and mixed-scale outputs, and focus return. Verify state agrees between quick and full panels, including with a disconnected device. | Planned |

### Phase PH06: Edge reveal and polish (0.8.x) — [P06](plans/P06-reveal-and-polish.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.8.0** | Verify bounded input regions and fullscreen ordering in tam-atom and tam-pane. Keep the persistent bar as default and add opt-in per-output reveal at the configured edge by pointer dwell or a bindable keyboard command. | Planned |
| **0.8.1** | Keep the bar visible during pointer use, open popups, or keyboard navigation. Give explicit hide priority, yield the pointer to fullscreen content, and keep the reveal-mode exclusive zone at zero. | Planned |
| **0.8.2** | Apply the Tamlinux theme to the bar, popups, and app chooser. Check labels, icons, contrast, visible focus, and running and focused cues at supported scales. | Planned |
| **0.8.3** | Check reveal across outputs, locks, fullscreen, and output removal. Verify pointer input outside the active edge and stable work areas. Exercise Go, app switching, tray, and Quick Controls by keyboard, and compare idle CPU and memory with persistent mode. | Planned |

### Phase PH07: Notifications and OSD (0.4.33–0.4.35) — [P07](plans/P07-notifications.md)

| Step | Milestone | Status |
| --- | --- | --- |
| **0.4.33** | tam-dock owns `org.freedesktop.Notifications`: Notify, CloseNotification, capabilities, server information, toasts with timeouts, `replaces_id`, click-to-run argv through `tam-app`, `dismissOne` and `ping`. | Done |
| **0.4.34** | OSD: bounded JSON transport, `osd show` and `osd close`, level bar, replacement and timeout. | Done |
| **0.4.35** | Do Not Disturb (`toggleDnd`, `dndState`, persisted) and a bounded notification history with a bar entry and panel. | Done |
| **Trial** | Fred's desktop trial: app and Tamlinux notifications, DND, volume and brightness keys, crash-watch, both bar edges, dock restart; idle cost with nothing showing. | Open |

### Phase PH08: Controls the dock still lacks (0.9.x) — [P16](plans/P16-system-controls.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.9.0** | Settings for screen blank, suspend, hibernate and closing the lid. | Planned |
| **0.9.1** | A microphone level in the audio panel. | Planned |
| **0.9.2** | A program list that can sort, search, end and force, asking first. | Planned |
| **0.9.3** | A USB panel that shows devices and ejects drives safely. | Planned |
| **0.9.4** | A camera panel with a preview, after finding out what can be known about use. | Planned |
| **0.9.5** | Upgrade and return to the previous Tamlinux version, run by `tam-bud`. | Planned |

## Applet slices · [P15](plans/P15-applets.md)

Weather, tides, calendar, agents, system information and monitor move to
programs of their own in a new repository, `tam-lets`. Planned for Tamlinux
0.9.1. Each `tam-twig` step takes the next free 0.4.x version.

| Slice | tam-lets | Milestone | Status |
| --- | --- | --- | --- |
| **NB42** | — | Design and power budget | Done (2026-12-27) |
| **NB43** | — | Fred approves the design and the new repository | Done (2026-12-27) |
| **NB44** | — | The connection, a test applet, and a test that no name or path changes (0.4.66). [Work record](work/W116-tides-applet) | Done (2026-12-27) |
| **NB65** | 0.1.0 | Tides, and the first measurements (0.4.66). [Work record](work/W116-tides-applet) | Done. Fred accepted it on Tamlinux 0.9.1 |
| **NB45a** | 0.2.0 | Weather, and settings an applet reads and saves through the dock (0.4.70). [Work record](work/W120-weather-applet) | Built; Fred has not tried it |
| **NB45b** | 0.2.1 | Agents, with its usage scripts (0.4.71). [Work record](work/W121-agents-applet) | Built; Fred has not tried it |
| **NB72** | 0.4.72 | Meta keys and Meta+drag in the workshop showcase, with tam-pane 0.9.20. [Work record](work/W122-workshop-meta) | Built; Fred has not tried it |
| **WS11** | 0.4.86 | Three dock designs in the workshop: Essentials, Glance and Windows. [Work record](work/W134-three-dock-designs) | Built; Fred has not tried it |
| **WS12** | 0.4.92 | Glance becomes the dock itself. [Work record](work/W140-glance-dock) | Built; Fred has not tried it |
| **NB45c** | 0.2.2 | System information, and the power profile code to `libtam` (0.4.73). [Work record](work/W123-sysinfo-applet) | Built; Fred has not tried it |
| **NB66a** | 0.3.0 | The calendar applet (0.4.74). [Work record](work/W124-calendar-applet) | Built; Fred has not tried it |
| **NB66b** | 0.3.1 | The Monitors applet (0.4.78, verified and on-demand exit in 0.4.103). [Work record](work/W149-monitor-on-demand-exit) | Done (2026-12-29); Fred has not tried it |
| **NB66c** | 0.4.113 | All six applets together, including failure and idle measurements. [Work record](work/W159-nb66c-applets-integration) | Done (2026-12-31) |
| **NB46** | — | Fred uses the applets daily | Planned |

## Keyboard slices · [P13](plans/P13-keyboard-input.md)

Match Compose everywhere, retire the Hyprland macro code, then insert text
directly, follow layout changes and expand typed text. Say "Do the next work
slice for tam-twig" to continue.

| Version | Milestone | Status |
| --- | --- | --- |
| **0.4.44** | Use Menu as Compose everywhere (KB01) | Done (2026-12-24) |
| **0.4.45** | Remove Hyprland from tam-macro (KB02) | Done (2026-12-24) |
| **0.4.46** | Deliver macros without the clipboard (KB06) | Done (2026-12-24) |
| **0.4.47** | Rewrite tam-macro in C and add import (KB10) | Done (2026-12-24) |
| **0.4.48** | Follow layout changes and show pending keys (KB20). [Work record](work/W98-input-layouts-preedit) | Done (2026-12-24) |
| **0.4.49** | Expand typed abbreviations (KB22). [Work record](work/W99-typed-abbreviations) | Done (2026-12-24) |
| **0.4.50** | Fill in template fields (KB23). [Work record](work/W100-template-fields) | Done (2026-12-24) |
| **0.4.51** | Compile tam-dock file by file. [Work record](work/W101-dock-objects) | Done (2026-12-25) |
| **0.4.53** | `tam-dock shell idle` and `shell reload`; the suite waits for the dock instead of pausing | Done (2026-12-25) |
| **0.4.52** | Keep a child's environment until exec. [Work record](work/W102-session-exec-strings) | Done (2026-12-25) |

## How a milestone is done

Run the checks in its linked phase plan and record Fred's desktop trial
against the exact dock version. Update the phase plan and roadmap with the
result. Update `VERSION` with the code change that advances it.
