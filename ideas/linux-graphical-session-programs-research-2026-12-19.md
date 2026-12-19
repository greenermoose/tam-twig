# Linux Graphical Session Programs — Market Research

**Date:** 2026-12-19
**Companion spreadsheet:** `linux-graphical-session-programs-2026-12-19.csv` (same directory)
**Scope in one line:** Programs that complement a Wayland compositor / window manager by providing the other services a graphical work session needs — session startup, panel, launcher, notifications, locking, output configuration, wallpaper/theming, clipboard/capture, portals, input methods/accessibility, tray/automount/polkit, audio, network/Bluetooth, seat/session infrastructure, remote sharing, shell-building frameworks, and XWayland — plus separately counted boundary comparators (login managers, full desktop environments, X11-era historical programs).

## Executive summary

- **204 rows total = 168 main + 36 boundary**, script-verified against the CSV (see Verification).
- The central finding: a compositor alone is not a session. A usable Tamlinux session is tam-pane **plus roughly a dozen small services, each owning exactly one well-known name or protocol**. Most failures users blame on "the desktop" are a missing owner: no notification daemon, no polkit agent, no portal backend, no tray host, no idle/lock chain.
- Five tam-pane protocols unlock most of the existing ecosystem unchanged: **wlr-layer-shell** (panel, notifications, wallpaper, logout, on-screen keyboards), **ext-session-lock** (lockers), **ext-idle-notify** (idle daemons), **wlr-output-management** (kanshi/shikane/wdisplays), and **wlr-screencopy / ext-image-copy-capture** (grim, wf-recorder, wayvnc, portal-wlr). Gamma control (wlr-gamma-control) is a sixth, smaller one.
- **uwsm** remains the session-manager candidate to beat (systemd user units, XDG autostart, per-app scopes that could map to home/business/Rotary sets); the honest minimal alternative is a startx-style script, and dex is only needed in that no-uwsm route. No adoption decision is recorded.
- Small C tools are the old-hardware shortlist in almost every category (fuzzel/tofi/wmenu, mako/fnott, swaylock+swayidle, kanshi+wlr-randr, wlsunset, brightnessctl, swaybg, grim/slurp). GTK4/Qt/QML/Python/Vala entries are mostly idea sources or optional installs, not defaults.
- Licence is a first filter, as in the tam-ring catalog: Albert's custom licence forbids redistribution of modifications (disqualifying for a resale image), and several only-vs-or-later discrepancies between upstream and packagers are flagged in-row rather than smoothed over.
- Nothing here was run-tested under tam-pane; performance/footprint claims are upstream or packaging claims, unbenchmarked. The long tail is sampled, not a census.

### Counts (reconciled with the CSV)

| Category | Rows | Main / boundary |
|---|---:|---|
| session-manager | 13 | main |
| panel-bar-dock | 13 | main |
| launcher | 15 | main |
| notifications | 7 | main |
| lock-idle-power | 11 | main |
| output-display | 13 | main |
| wallpaper-theming-settings | 12 | main |
| clipboard-screenshot-capture | 11 | main |
| portal | 7 | main |
| input-ime-accessibility | 12 | main |
| tray-applets-automount | 15 | main |
| audio-media | 8 | main |
| network-bluetooth | 6 | main |
| seat-session-infra | 8 | main |
| remote-sharing | 6 | main |
| widget-framework | 9 | main |
| xwayland | 2 | main |
| **Main subtotal** | **168** | |
| boundary-login-manager | 10 | boundary |
| boundary-desktop-environment | 11 | boundary |
| boundary-x11-historical | 15 | boundary |
| **Boundary subtotal** | **36** | |
| **Total** | **204** | |

124 of 204 rows carry a partial-verification flag in `verification_notes` (typically developer, language, licence suffix, or canonical repo not primary-verified in this pass). Three historical rows (xautolock, wmctrl, xbindkeys) record `source_repo_url` as "none public (canonical repo not verified in this pass)" rather than inventing a URL.

## Scope, method, and limits

**Defaults used** (Fred may correct): Wayland-first main scope as listed above; login/display managers, full desktop environments, and X11-only historical programs as a separately counted boundary; credential/keyring programs excluded except as boundary mention (already catalogued for tam-ring — not duplicated here); compositors/window managers excluded (already catalogued). Historical/dead programs are included where the idea is influential and marked as such in `status`. The Tamlinux component for this layer is unnamed so far, so lessons are framed for "Tamlinux's graphical session layer" generally.

**Tamlinux context applied throughout:** Arch-based desktop for old computers; Fred's own Wayland compositor tam-pane (running); Ta/tam-atom framework; tam-last terminal; Lua 5.5 written 5.4-compatible; three monitors with home/business/Rotary window sets and a want for visible applied tags; keep D-Bus/dbus-broker and PipeWire/WirePlumber; at-spi2-core as accessibility plumbing; uwsm a candidate single launcher, no decision; portal proposal (2026-12-18, no decision) `tamlinux-portals.conf` with `default=gtk`, `ScreenCast`/`Screenshot=wlr`; Fcitx5 and IBus must-support IME (tam-pane needs text-input-v3 + input-method-v2); xdg-utils is Arch Extra, so Tamlinux must depend on it explicitly and test the generic xdg-open path; no Hyprland installed on any Fred machine — Hyprland-ecosystem rows (hyprlock, hypridle, hyprpaper, hyprpolkitagent, xdg-desktop-portal-hyprland, HyprPanel, Sherlock/walker where Hyprland-oriented) are external idea sources only.

**Method:** five parallel research clusters by category, verified against primary sources (repo README/LICENSE, project site, Arch/other packaging) as far as feasible, then integrated, deduplicated (Eww appeared in two clusters; kept once, under widget-framework), and script-verified. Developer/language/repo/licence were not invented; gaps are flagged in-row.

**Limits:** sampled long tail, not a census; nothing run-tested; footprint/performance claims unbenchmarked; status/activity often inferred from packaging rather than upstream releases; several principal developers are handles only where a full name was not verified; licence only-vs-or-later suffixes frequently disagree between upstream and distros and are flagged, not resolved.

## Category findings

### Session managers and launchers of the session (13)

uwsm is the candidate to beat: it turns the compositor into a systemd user service, handles XDG autostart and environment import, and puts apps in scopes — a natural mapping to home/business/Rotary sets, and a clean answer to "what restarts what." The DE session managers (gnome-session, xfce4-session, lxsession, lxqt-session, mate-session-manager, cinnamon-session, cosmic-session, plasma-workspace's startplasma/ksmserver, budgie-session) mostly exist to start their own shell and restore their own state; their transferable ideas are phased startup, inhibitor/lock integration, and session save/restore — the last being the xsm lesson (below) that restore needs app cooperation, not just a list of PIDs. xinit/startx frames the minimal script alternative uwsm must justify itself against; dex (run .desktop autostart entries) is only needed in that script route. turnstile (Chimera) is the non-systemd session/seat contrast.

### Panel / bar / dock (13)

Waybar is the reference Wayland bar (custom modules are its escape hatch — and the obvious feed point for tam-pane tag state). Ironbar is the only bar with an embedded Lua API, closest to Fred's Lua direction, but its Lua version/flavour against the 5.5/5.4-compatible rule is unverified. ashell, sfwbar, nwg-panel, yambar, waypanel, nwg-dock, HyprPanel (external ideas only), xfce4-panel and lxqt-panel span the Rust/Go/Python/GTK range; Polybar and tint2 are the X11 benchmarks. Recurring gap: **no panel solves Fred's visible-tags problem by itself** — every bar needs tam-pane to expose workspaces/tags (ext-workspace protocol or a custom-module feed) across three monitors. The bar is a renderer; the truth must live in tam-pane.

### Launcher / app menu / run dialog (15)

Small C launchers are the old-hardware shortlist: fuzzel (strongest default candidate), tofi, wmenu, kickoff, bemenu, wofi. rofi gained an official Wayland backend in 2.0.0 (2025, lbonn's fork merged), making it a legitimate Wayland candidate rather than X11-only — its mode/plugin architecture is the idea to mine. anyrun (now anyrun-org, with a 2025 daemon/provider split), walker, Ulauncher, nwg-drawer, Sherlock, and Vicinae show the plugin/provider and daemon directions; dmenu is the historical floor. **Albert's custom licence v1.1 forbids redistribution of modifications** — disqualifying for bundling in a Tamlinux resale image, despite secondary sites wrongly calling it GPL-3.0. Repo moves caught: anyrun Kirottu→anyrun-org, Polybar jaagr→polybar org, wmenu SourceHut→Codeberg, yambar upstream is dnkl (bapt is a fork).

### Notifications (7)

mako and fnott are the small-C fits; dunst is the configurable veteran (now Wayland-capable); swaync adds a notification centre/control panel; tiramisu, wayherb, and salut are minimal/idea-source entries (wayherb's licence/language unverified, recorded as unknown). The load-bearing point is ownership: exactly one process may own `org.freedesktop.Notifications`, and Tamlinux should make that owner visible and replaceable rather than implicit. Layer-shell is the rendering prerequisite.

### Lock / idle / logout / power (11)

swaylock+swayidle are the small-C reference pair; gtklock shows the GTK/module direction; hyprlock/hypridle are external idea sources only. wlogout is effectively superseded by its wleave fork. power-profiles-daemon, UPower, tuned, and TLP expose the ownership rule in its sharpest form: power-profiles-daemon vs tuned-ppd vs tlp-pd all claim the same D-Bus power-profile API — Tamlinux must pick exactly one owner. TLP is singled out for Sustainable Practice resale laptops (charge thresholds, battery care). Locking itself must be compositor-owned (ext-session-lock); the locker is only the prompt — the xscreensaver lesson.

### Output / display management (13)

kanshi (profile-based output configuration, now on freedesktop GitLab) and shikane are the declarative-profile answers to Fred's three-monitor desk vs laptop-alone cases; wdisplays (original upstream deleted; artizirk's copy adopted by Arch/Fedora) and nwg-displays are the GUI editors; wlr-randr is the scriptable floor; autorandr is the X11 profile benchmark. gammastep/wlsunset (night colour), brightnessctl, Clight, wluma (ambient-light), colord (colour management), and ddcutil (external-monitor DDC/CI) complete the layer. All of it rests on tam-pane exposing wlr-output-management and wlr-gamma-control; without those, every tool here is blind.

### Wallpaper / desktop / theming / settings (12)

swaybg is the minimal per-output wallpaper surface; wpaperd, awww (formerly swww, renamed and moved to Codeberg Oct 2025), hyprpaper (external only), mpvpaper, and Azote span transitions/animated/video/GUI directions — mostly optional weight on old hardware. xsettingsd, nwg-look, qt5ct/qt6ct (qt6ct moved GitHub→opencode.net; qt5ct's row uses the project site, repo unverified), LXAppearance, and gsettings/dconf are the theming/settings plumbing: the lesson is that GTK, Qt, and XWayland apps each read settings from a different place, so Tamlinux needs one visible source of truth that fans out, not three dialogs that disagree. Per-output and per-tag-set wallpaper must be tam-pane background surfaces (the feh/nitrogen lesson).

### Clipboard / screenshot / capture / recording (11)

wl-clipboard is the scriptable clipboard floor; cliphist and clipman add history (with the privacy question of what history is kept, where, and how it is cleared — visible state again); CopyQ is the full manager. grim+slurp are the small-C screenshot pair, satty/swappy/flameshot the annotation layer, wf-recorder the screencast recorder, Kooha the portal+PipeWire route. Capture splits into two routes tam-pane must both answer: direct wlr-screencopy (grim/wf-recorder) and portal+PipeWire (Kooha and browsers/OBS). Clipboard ownership and data-control protocols are also the security seam: who may read the clipboard when unfocused should be a stated Tamlinux policy, not an accident.

### Portals (7)

xdg-desktop-portal plus six backends, each its own row. xdg-desktop-portal-wlr implements *only* Screenshot/ScreenCast, deliberately leaving the rest to gtk — which supports the proposed (undecided) `default=gtk, ScreenCast/Screenshot=wlr` split. xdg-desktop-portal-gtk has no ScreenCast/Screenshot; kde/gnome backends are fuller but tied to KWin/Mutter, so they are coverage references, not usable backends; lxqt is minimal (mainly file chooser); hyprland is external-ideas only, with a flagged licence discrepancy (BSD-3-Clause vs Arch MIT vs Debian mix). Capture quality ultimately depends on protocols tam-pane exposes, whatever backend is chosen.

### Input method / keyboard / accessibility (12)

Fcitx5 and IBus are must-support; Fcitx5 lists input-method-v1+v2, while the wayland-protocols matrix historically lists IBus as input-method-v1 only — flagged in-row as possibly stale and worth verifying against the text-input-v3 + input-method-v2 plan. squeekboard and wvkbd (on-screen keyboards) need layer-shell + virtual-keyboard-v1, with input-method-v2 for auto show/hide; maliit-keyboard is the Qt/OSK reference. keyd and kanata (system-level remapping, layers/tap-hold), input-remapper, warpd (keyboard-driven pointer; unmaintained status rests on secondary reports, flagged), and wl-kbptr cover the keyboard-first input ideas Fred's audience may value. at-spi2-core (kept as plumbing) and Orca are the accessibility pair: the session must start the accessibility bus or screen-reader users get silence.

### Tray / applets / automount / polkit / XDG plumbing (15)

Tray direction matters: snixembed proxies StatusNotifier→XEmbed, xembed-sni-proxy does XEmbed→StatusNotifier — the latter is the one needed if Tamlinux's bar is SNI-only and XWayland apps use legacy trays. nm-applet, blueman, udiskie, and pasystray are the applet layer; udisks2 and gvfs the automount/VFS plumbing beneath them. polkit-gnome is archived upstream (0.105, still packaged) — soteria (GTK4/Rust, needs `XDG_SESSION_ID` exported, AUR-only on Arch) and lxqt-policykit (Qt6/liblxqt) are the maintained agent candidates; hyprpolkitagent is external only. Without a polkit agent, privileged prompts fail silently — a required, visible session piece. xdg-user-dirs, xdg-utils (confirmed Arch Extra 1.2.1, MIT, shell — explicit dependency plus generic xdg-open test under tam-pane), and desktop-file-utils are the unglamorous plumbing that makes "open this file" work at all.

### Audio / media session (8)

PipeWire + WirePlumber are kept decisions; pavucontrol works unchanged via pipewire-pulse, so no PulseAudio daemon is needed (PulseAudio row is the predecessor/compatibility reference). playerctl/MPRIS is the media-control contract a bar or keybinding should speak. EasyEffects, Helvum, and qpwgraph are optional processing/patchbay weight. WirePlumber's Lua policy plugins are the closest existing Lua-seam model in this whole catalog — but its config moved `.lua`→`.conf` in 0.5, so do not assume Lua config survives upstream fashion; Tamlinux's Lua seam should be its own, versioned.

### Network / Bluetooth session services (6)

NetworkManager is the session-facing default, with an explicit backend decision (iwd vs wpa_supplicant) Tamlinux should make once and document; ConnMan is the slim/embedded contrast; systemd-networkd is boundary only (no Wi-Fi association or desktop API). BlueZ covers Bluetooth, and its mpris-proxy answers the MPRIS-proxy question. The session-facing point: connectivity state must be visible in the bar and recoverable without a terminal, especially on refurbished laptops with elderly Wi-Fi chips.

### Seat / session infrastructure (8)

seatd/libseat is the abstraction to link (logind on Arch, seatd elsewhere); elogind and systemd-logind are the seat/session trackers; D-Bus reference implementation vs dbus-broker (kept) is the bus choice, with at-spi2-core riding D-Bus; rtkit (realtime scheduling for audio), xdg-dbus-proxy (sandboxed bus filtering), and polkit (the authority whose agent lives in the tray cluster) complete the layer. dbus-broker's licence expression conflicts between sources (GPL-3.0-or-later vs Apache-2.0) and is flagged in-row.

### Remote / sharing session bridges (6)

wayvnc works only if tam-pane exposes wlroots screencopy + virtual input — the known load-bearing unknown from the Podman/demo thread. waypipe is compositor-agnostic and the best remote-single-app story. Sunshine's KMS capture could bypass a missing capture protocol but is gaming-weight. krfb and gnome-remote-desktop are KWin/Mutter-coupled references only. Weston is boundary: reference/oracle/nesting/demo fallback, not foundation.

### Shell / widget frameworks (9)

Quickshell (pre-1.0, QML), AGS/Astal, Eww, Fabric, and Ignis are how people build bespoke shells today; gtk-layer-shell (GTK3, maintenance-mode; gtk4-layer-shell is the successor), layer-shell-qt, and the wlr-layer-shell protocol itself are the enabling libraries/protocol. All frameworks are non-Lua (QML/TypeScript/Python/Yuck) with Qt/GTK/GJS/Python weight for old hardware. The load-bearing item is tam-pane implementing **wlr-layer-shell**, which unlocks all of them plus a native Lua shell. Astal's shape — C/Vala services with thin scripting on top — is the best architectural lesson for a Tamlinux Lua shell layer.

### XWayland (2)

XWayland itself, and xwayland-satellite (Rust, MPL-2.0, needs only xdg_wm_base + viewporter from tam-pane), which avoids implementing an X window manager inside tam-pane. The decision is how much legacy X11 app support Tamlinux promises, and at what isolation cost.

### Boundary: login / display managers (10)

greetd + tuigreet is the strongest fit (tiny Rust daemon, TTY greeter, no pre-login compositor, GPL-3.0, Arch-packaged); ly (Zig, WTFPL, no systemd) is the main single-binary alternative; emptty and lemurs are minimalism benchmarks. ReGreet and cosmic-greeter show the greeter-inside-a-compositor pattern but need GTK4/libcosmic plus a host compositor — privilege/seat questions if tam-pane hosted them. SDDM, GDM, and LightDM are boundary comparators only (Qt/GNOME/X11 weight).

### Boundary: full desktop environments (11)

None adoptable; all comparators. COSMIC is the most instructive modern one (Rust/Smithay, applets vs in-process extensions, greetd greeter); KDE Plasma is the closest three-monitor/per-output parallel; Xfce/LXQt/Enlightenment set the old-hardware resource floor; Budgie's 10.10→labwc move and Budgie 11 Qt6 re-platforming are a cautionary shell-survival case. Several DEs (Xfce, LXQt, Budgie) now reach Wayland via an external compositor (labwc) — the transition cost Tamlinux avoids by owning tam-pane. GNOME Shell, MATE, Cinnamon, Pantheon, and Deepin complete the set.

### Boundary: X11 historical / influential (15)

Pattern references, not reusable code. devilspie/devilspie2 (Lua window-match → action; aligns with Fred's Lua direction and the visible-tags want), wmctrl/xdotool (scriptable-control demand vs Wayland security — Tamlinux should answer with a deliberate, scoped control socket, not ambient authority), sxhkd/xbindkeys (hotkey config UX tam-pane must own), xsm (session restore needs protocol/app cooperation), xscreensaver (lock threat model; compositor must own locking), picom/compton (why bolt-on compositing disappeared), feh/nitrogen (per-output wallpaper surfaces), conky (visible-state density), unclutter/xautolock (idle pointer/lock timers belong in tam-pane).

## Lessons and proposals for Tamlinux's graphical session layer

Proposals only; no Tamlinux decision is recorded by this catalog.

1. **Own vs delegate vs bless, stated per service.** tam-pane should own: locking, idle, output configuration truth, tag/workspace truth, wallpaper surfaces, hotkeys, and the capture/input protocols. Delegate to one named owner each: notifications, polkit agent, portal backends, tray host, power profile, clipboard history, IME. Bless (depend explicitly, test the generic path): xdg-utils, desktop-file-utils, xdg-user-dirs, udisks2, gvfs-or-not, NetworkManager, BlueZ, PipeWire/WirePlumber, dbus-broker, at-spi2-core.
2. **One owner per bus name, visible.** Notifications, power profiles, tray, polkit agent, portal: exactly one owner, shown in a session-status view (what is running, what is missing, how to replace it). Silent absence — especially polkit and accessibility — is the failure mode to design against.
3. **Protocols before programs.** Implementing layer-shell, ext-session-lock, ext-idle-notify, wlr-output-management, screencopy/image-copy-capture, gamma control, text-input-v3 + input-method-v2, and virtual-keyboard/input-method plumbing makes most of this catalog work unchanged and keeps Tamlinux's own shell optional rather than load-bearing.
4. **Visible session state, Fred's three-monitor test.** Tag sets (home/business/Rotary), applied tags per window, output profiles, notification owner, network/Bluetooth/audio state, and lock/idle state should be readable at a glance on all three monitors — the bar renders, tam-pane is the source of truth (ext-workspace or a documented custom feed).
5. **Old-hardware budgets as defaults.** Small-C default in each category (fuzzel-class launcher, mako/fnott, swaylock/swayidle, kanshi, swaybg, grim/slurp); GTK4/Qt/QML/Python entries as optional installs with stated cost. Animated/video wallpaper and effects processors are opt-in, never session-critical.
6. **Lua seam, Tamlinux-owned.** Ironbar (embedded Lua, version unverified) and WirePlumber (Lua policy, config since moved to `.conf`) show both the appetite and the upstream-drift risk. A small, versioned Lua 5.5/5.4-compatible API over C services (Astal's shape) for bar/launcher/session scripting — devilspie2-style window-match rules included — beats embedding someone else's shell framework.
7. **Degraded modes designed, not discovered.** For each service: what the user sees when it is absent, crashed, or replaced; how the session restarts it (uwsm/systemd user units vs script supervision); and a one-command session health check a tester can paste into a report.
8. **Licence and packaging as first filters.** Albert-style redistribution bans, AUR-only agents (soteria), archived-but-packaged agents (polkit-gnome), and only-vs-or-later licence drift all change what Tamlinux can ship in a resale image; check before blessing, as flagged in-row.
9. **Security seams stated plainly.** Clipboard read policy, screenshot/capture consent (portal vs direct screencopy), scriptable control socket scope (the wmctrl/xdotool demand), greeter privilege if a graphical greeter is ever hosted, and remote access (wayvnc/waypipe) exposure — each a written Tamlinux position, not a default inherited from a tool.

## Open questions for Fred

1. Does this session layer get a Tamlinux name (as tam-ring/tam-glot did), and should lessons be reframed for it?
2. uwsm as the single session launcher, a startx-style script, or both (script as rescue)? Is per-app scope mapping to home/business/Rotary sets wanted?
3. Login boundary: greetd+tuigreet, ly, plain TTY login + autostart, or defer? Any graphical greeter ever?
4. Which protocols does tam-pane already expose (layer-shell, session-lock, idle-notify, output-management, screencopy/capture, gamma, text-input/input-method, virtual keyboard)? That list decides which rows work unchanged vs need tam-pane work.
5. Default picks vs bless-list: is Tamlinux shipping one bar/launcher/notification daemon, or a tested menu? Ironbar's Lua vs a native Lua shell?
6. Portal split (`default=gtk`, ScreenCast/Screenshot=wlr) — adopt, change, or defer until capture protocols land?
7. Power-profile owner (power-profiles-daemon vs tuned vs TLP) and battery-care defaults for resale laptops?
8. Clipboard history: shipped, opt-in, or refused on privacy grounds? Capture consent model: portal prompt, direct screencopy, or both?
9. XWayland promise: xwayland-satellite, in-compositor XWM, or no X11 apps? Tray: SNI-only plus xembed-sni-proxy?
10. Network backend (iwd vs wpa_supplicant) and how much network/Bluetooth UI Tamlinux owns vs nm-applet/blueman?
11. Anything must-not-miss or ruled out that this sampled long tail missed?

## Verification notes

- CSV parsed with Python's `csv` module after writing: **204 data rows**, exact column set `name,category,principal_developer,programming_languages,source_repo_url,interesting_ideas,platform,status,licence,tamlinux_relevance,verification_notes`, no empty required fields, no duplicate names, category counts as tabulated above (168 main + 36 boundary).
- 124 rows carry partial-verification flags; the remainder were primary- or packaging-verified for the fields claimed. Flagged items include licence only-vs-or-later discrepancies (wofi, ashell, lxqt-session/panel, cinnamon-session, awww, snixembed, pasystray, lxqt-policykit, xdg-desktop-portal-hyprland, dbus-broker, EasyEffects, playerctl, gvfs, xdg-user-dirs), unverified licences (budgie-session, wayherb), repo moves (anyrun, Polybar, wmenu, yambar, grim, satty, awww/swww, wdisplays, qt6ct, kanshi, Orca canonical repo), and handles-only developers.
- Nothing was run-tested under tam-pane or on Arch; no performance, footprint, or battery claim in this report is benchmarked. Status/version hints are as of 2026-12-19 search/packaging evidence.
- No scope corrections were received during compilation; defaults above stand until Fred corrects them.
