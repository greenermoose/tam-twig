# Finding and launching programs: best-in-class open source solutions

Date: 2026-12-26
Scope: curated best-in-class list, not a census. Checked against project
repositories/READMEs and current roundups on 2026-12-26. Nothing here was
run-tested under tam-pane, and no performance figure below was measured by
me. Licences are as stated by the projects; re-check before copying code.

Tamlinux constraints applied: Wayland (tam-pane), old hardware, Alpine
preferred with Arch/Gentoo/Void equal (so no systemd-only or glibc-only
core), C/Lua stack (Ta, tam-twig dock, tam-last terminal), and the
requirement in the request: launch from a text console *and* from a
graphical dock.

## Verdict first

No single project is best at both halves. The field splits into four jobs,
and the winners differ by job:

1. **Pick from a list** (the dmenu protocol: lines in on stdin, choice out
   on stdout). This is the great Unix interface here. Best graphical
   picker: **fuzzel**. Best picker that is literally the same program in a
   text console and on Wayland: **bemenu** (curses + Wayland + X11
   backends, and it is a library as well as a client).
2. **Know what programs exist** (the catalog: `.desktop` files, `$PATH`,
   actions, history). Best small feeder: **j4-dmenu-desktop**. Best
   provider-backend designs: **pop-launcher**, **Elephant** (Walker), and
   KDE's **KRunner framework**.
3. **Actually start the program correctly** (Exec field codes,
   `Terminal=true`, desktop actions, D-Bus activation, working directory,
   startup notification / activation token, process supervision). Best
   small executor: **dex**. Best systemd-world executor: **app2unit** /
   `uwsm app` — but systemd-only, so for Tamlinux it can only be an
   optional path on Arch, never the core.
4. **Be a command palette** (apps + files + calculator + clipboard +
   windows + web, with plugins). Best current open source: **Vicinae**
   (C++/Qt, GPL-3.0), then **Walker + Elephant** and **Anyrun**. All are
   far heavier than Tamlinux's lean core should be; mine them for ideas,
   do not adopt them as the Go menu.

Recommended Tamlinux shape (proposal, no decision recorded): one small
catalog/executor core owned by Tamlinux, two thin front ends sharing it —
a text front end usable in tam-last and on a kernel VT/kmscon, and the Go
panel in the tam-twig dock — plus dmenu-protocol compatibility so scripts
written for fuzzel/rofi/bemenu keep working. Details in
"Proposed Tamlinux architecture" below.

One caution that changes rankings: most graphical launchers need
**wlr-layer-shell** from the compositor. If tam-pane does not expose it,
fuzzel/tofi/bemenu/rofi-Wayland/Walker/Anyrun/Sherlock/nwg-drawer will not
run as overlays on Tamlinux at all, however good they are elsewhere. That
protocol (or a Tamlinux-native equivalent for tam-twig) is the load-bearing
gate, ahead of any launcher choice.

A second caution: "launch from a text console" has three meanings.
(a) From a terminal window (tam-last): easy, everything below works.
(b) From a kernel VT or kmscon before/without the graphical session:
text programs launch fine; graphical programs additionally need the
session environment (`WAYLAND_DISPLAY`, `XDG_RUNTIME_DIR`, D-Bus address)
and will appear on the compositor's VT, not the console you typed on.
(c) From the dock's Go menu: the catalog and ranking should be identical
to (a)/(b) or users learn two different systems. The design goal is one
catalog, one ranking, one executor; only the rendering differs.

## Best in class, by job

### 1. Graphical Wayland picker/launcher

| Project | Repo | Lang / licence | Why it is best in class | Limits for Tamlinux |
|---|---|---|---|---|
| **fuzzel** | https://codeberg.org/dnkl/fuzzel | C, MIT | The reference minimal Wayland launcher: fuzzy app search over `.desktop` files, icons, remembers frequently launched apps, `OnlyShowIn`/`NotShowIn` filtering, `$PATH` executables, launch-prefix hook, startup notification, IME via text-input-v3, and a full dmenu mode (stdin lines, cache, password mode, exact-match, return-index, rofi icon protocol). Widely packaged, actively maintained, good docs. | Wayland/layer-shell only; no plugins (by design — scripts via dmenu mode); no text-console mode. Note: upstream forbids generative-AI contributions, so study it, don't send it AI-written patches. |
| **tofi** | https://github.com/philj56/tofi/ | C, MIT | Fastest/tiniest of the set; three faces from one binary: `tofi` (dmenu), `tofi-run` (`$PATH`), `tofi-drun` (desktop files). Packaged even in Alpine. The one to read for startup-latency technique. | No icons, fewer dmenu/rofi compatibilities, last release 0.9.1 is old (2023-era packaging still current in Alpine) — treat as a code study and latency benchmark, not a moving target. |
| **rofi** | https://github.com/davatorium/rofi | C, MIT/X11 | Best scriptable modes system: `drun`, `run`, `window`, `ssh`, `filebrowser`, `combi`, script modes and C plugins, fuzzy/regex/glob matching, huge theme/script ecosystem. Wayland support merged upstream in 2.0 (2025, from lbonn's long-lived fork); one build can carry X11 and Wayland backends. | Bigger and more configurable than Tamlinux wants; Wayland mode lacks some X11 features and needs layer-shell; window mode needs compositor cooperation. Best as the compatibility target: if Tamlinux's Go speaks rofi's dmenu/script protocol, thousands of scripts work. |
| **bemenu** | https://github.com/Cloudef/bemenu | C, GPL-3.0 client / LGPL library | **The only best-in-class answer to "same picker in text console and graphical dock."** One dynamic-menu library with curses, Wayland and X11 renderer backends, selected by `BEMENU_BACKEND`; `bemenu-run` lists `$PATH`. Small, dmenu-compatible, signed releases. This is the closest existing model for a Tamlinux picker library with a VT renderer and a tam-pane renderer. | No built-in `.desktop` catalog or icons — it is a picker, so pair it with j4-dmenu-desktop. Wayland backend needs wlr-layer-shell. |
| **wofi** | https://hg.sr.ht/~scoopta/wofi | C/GTK, GPL-3.0 | Rofi-like, GTK/CSS-styled; historically the Sway default. | GTK dependency weight, only occasionally updated, icon rendering complaints. Included as the also-ran that fuzzel displaced; not recommended as a model. |
| **dmenu** | https://tools.suckless.org/dmenu/ | C, MIT/X11 | The original: ~600 lines, lines in, choice out, `dmenu_path` for `$PATH` with a cache. Every tool above is its descendant; read it first to understand the protocol. | X11 only. Idea source, not a Tamlinux component. |
| **nwg-drawer** | https://github.com/nwg-piotr/nwg-drawer | Go/GTK3, MIT | Best full-screen graphical *grid/drawer* for wlroots compositors: app grid, search entry, pinned items, categories, file search in XDG user dirs. The model if Tamlinux ever wants a browse-by-eye Go panel in addition to type-to-find. | Go + GTK3 bindings (upstream itself warns random crashes will always happen); grid-first is wrong as the primary launcher on old hardware/small screens. |

### 2. Text-console fuzzy finding

| Project | Repo | Lang / licence | Why it is best in class | Limits |
|---|---|---|---|---|
| **fzf** | https://github.com/junegunn/fzf | Go, MIT | The reference terminal fuzzy finder: any list in, interactive narrowing, preview pane, multi-select, query syntax, shell key bindings (Ctrl-T/Ctrl-R/Alt-C) and completion for bash/zsh/fish, Vim plugin. If Tamlinux blesses one external terminal picker for scripts, this is it. | Go binary, terminal-only, knows nothing about `.desktop` files — it needs a feeder (j4-dmenu-desktop or Tamlinux's catalog) and an executor (dex or Tamlinux's). |
| **fzy** | https://github.com/jhawthorn/fzy | C, MIT | Best small matcher to *read and learn from*: tiny C codebase, scoring that favours word boundaries and shorter candidates, renders below the cursor instead of taking the screen. Closest in spirit/size to a Ta/libtam component. | Deliberately minimal: no preview, no shell bindings, slow release cadence. |
| **skim** (`sk`) | https://github.com/skim-rs/skim | Rust, MIT | fzf-compatible CLI *and* a usable Rust library crate — the model for "picker as a library with a CLI face," which is what Tamlinux needs in C. | Rust; library API is Rust-shaped, not a C ABI to copy directly. |
| **television** (`tv`) | https://github.com/alexpasmantier/television | Rust, MIT | Best "channels" design: one picker, many named data sources (files, text, git, history, env, custom TOML channels) with previews and frecency ranking. The model for Go-menu scopes (Apps / Commands / Files / Windows / Help) without inventing a plugin system. | Rust, young (0.15.x), developer-tool flavour. |
| **peco** | https://github.com/peco/peco | Go, MIT | Simple interactive filtering, the percol descendant; a reminder that the core interaction needs very little. | Superseded by fzf for most uses. |

### 3. Catalog: knowing what can be launched

| Project | Repo | Lang / licence | Why it is best in class | Limits |
|---|---|---|---|---|
| **j4-dmenu-desktop** | https://github.com/enkore/j4-dmenu-desktop | C++17, GPL-3.0 | Best `.desktop` feeder: scans `$XDG_DATA_HOME`/`$XDG_DATA_DIRS`, Desktop Entry Specification conformance, daemon mode (`--wait-on`) that pre-parses and watches with inotify, works with any dmenu-like picker on X11 or Wayland (`j4-dmenu-desktop --dmenu=tofi`), formatters (name, name + binary), shell-command fallback. Packaged in Arch extra, Gentoo, Void, Debian. This + bemenu/fzf/fuzzel is a complete launcher today. | C++; no icons; some spec corners missing (e.g. `TryExec` handling noted upstream). For Tamlinux: reimplement the idea in C in libtam, or bless it as an optional external. |
| **pop-launcher** | https://github.com/pop-os/launcher | Rust, MPL-2.0 | Best *backend/frontend split* to study: a modular IPC service; front ends (COSMIC launcher, Onagre, pop-shell) send queries as line-based JSON over stdin/stdout; plugins are separate processes spawned on demand, matched by regex, in any language; default plugins cover desktop entries, files, recent, terminal, scripts, calc, web. Onagre (https://github.com/onagre-launcher/onagre) is the general-purpose front end. | Rust, Pop!/COSMIC gravity, plugin dirs and RON config are its own conventions. Copy the protocol shape, not the stack. |
| **Elephant** (+ **Walker**) | https://github.com/abenz1267/elephant and https://github.com/abenz1267/walker | Go providers + Rust/GTK4 front end, GPL-3.0 | Most complete current provider backend: desktop applications (with launch history, uwsm/app2unit detection), files, clipboard, runner, windows, custom menus, Bluetooth, etc., over a Unix socket with Protocol Buffers; Walker is a fast, highly customisable GTK4 front end, runnable as a service for instant open. | **Development is on hold** (stated in Elephant's README) — do not build on it; study it. Go-plugin providers and protobuf are heavy for Tamlinux. |
| **KRunner framework** | https://invent.kde.org/frameworks/krunner (mirror: https://github.com/KDE/krunner) | C++/Qt, LGPL | The mature, principled design: `RunnerManager` fans a query out to runner plugins, each returns `QueryMatch`es (title, icon, relevance, actions); runners can be Qt plugins *or any program speaking the `org.kde.krunner1` D-Bus interface* (`Match`, `Run`, `Actions`, `Config`, `Teardown`). That D-Bus runner interface is the best existing answer to "providers in any language, including Lua." | Qt/KDE Frameworks weight. Adopt the interface idea (possibly literally, for compatibility), not the libraries. |
| **GNOME Shell search providers** | https://gitlab.gnome.org/GNOME/gnome-shell | C/JS, GPL-2.0+ | The other mature provider model: apps expose `org.gnome.Shell.SearchProvider2` over D-Bus, registered by an ini file; the shell merges and ranks results and lets the user order/disable providers. Also the reference for app-grid + type-to-search UX and for frequent/recent ranking. | Tied to GNOME Shell/Mutter; no layer-shell, so its UI cannot be reused on tam-pane. Interface and ranking ideas only. |
| **Kupfer** | https://github.com/kupferlauncher/kupfer | Python/GTK3, GPL-3.0 | Best *object-and-action* model (Quicksilver lineage): pick a Leaf (app/file/text), then an Action, then optionally a second object; Sources produce leaves, plugins are single Python modules. The clearest design for "launch" growing into "act on things" without a command palette's sprawl. | Old, GTK3/X11-era assumptions (keybinder, Wnck), Python. Idea source. |

### 4. Executor: starting the chosen program correctly

| Project | Repo | Lang / licence | Why it matters | Limits |
|---|---|---|---|---|
| **dex** | https://github.com/jceb/dex | Python, GPL-3.0+ | Smallest correct `.desktop` executor: runs an entry or action (`dex --action new-private-window firefox.desktop`), handles `Terminal=true` via a chosen terminal (`dex --term tam-last …`), autostart folders, property queries, entry creation. Single file, easy to read end-to-end — the spec for Tamlinux's executor, in miniature. | Python startup cost; upstream itself points to systemd user units as the better autostart answer *where systemd exists*. |
| **app2unit** | https://github.com/Vladimir-csp/app2unit | POSIX shell, GPL-3.0 | Best systemd-world executor: launches desktop entries/actions or commands as systemd user scopes/services, fast (~30 ms shell + ~30 ms systemd-run, upstream figures), fuzzel launch-prefix integration, `xdg-terminal-exec` for terminal entries, opener mode. | systemd-only: Arch yes; Alpine/Void/Gentoo-without-systemd no. Optional accelerator, never the only path. |
| **uwsm** (`uwsm app`) | https://github.com/Vladimir-csp/uwsm | Python, MIT | Session manager whose `app` subcommand is the other reference systemd executor, with a daemon to avoid Python startup per launch. | Same systemd limit; whole-session commitment. |
| **GLib GIO** (`gio launch`, `gtk-launch`, `GAppInfo`) | https://gitlab.gnome.org/GNOME/glib | C, LGPL-2.1+ | The battle-tested C implementation of desktop-entry parsing, field-code expansion, D-Bus activation and startup notification. If Tamlinux ever links one external library for this job, this is the candidate to evaluate against writing it in libtam. | GLib is a large dependency for a lean core; behaviour includes GNOME-flavoured choices. Evaluate, don't assume. |

### 5. Full command palettes (mine for ideas; too heavy for the core)

| Project | Repo | Lang / licence | Standing |
|---|---|---|---|
| **Vicinae** | https://github.com/vicinaehq/vicinae | C++23/Qt + Node for extensions, GPL-3.0 | Best current Raycast-style palette on Linux: app/file search, clipboard history, snippets, calculator, window switching, script commands, Raycast-compatible React/TypeScript extensions, dmenu-style menus. Very active since mid-2025. Heavy: Qt, Node workers, extension store gravity. Note some roundup sites wrongly call it "not open source"; the repo is GPL-3.0. |
| **Walker** | https://github.com/abenz1267/walker | Rust/GTK4, GPL-3.0 | See Elephant above. Best provider-driven Wayland palette; backend on hold is the risk. Some roundups also misstate its licence; the repo is GPL-3.0. |
| **Anyrun** | https://github.com/anyrun-org/anyrun | Rust/GTK4, GPL-3.0 | KRunner-like, plugin-required (applications, shell, rink calculator, symbols, kidex files, stdin, websearch…), four-function plugin API, GTK4 CSS styling. Since 25.12 it also depends on an `anyrun-provider` service. Clean plugin design to study; GTK4 + Rust to run. |
| **Ulauncher** | https://github.com/Ulauncher/Ulauncher | Python/GTK, GPL-3.0+ | Friendliest Spotlight-style launcher, large community extension catalogue, fuzzy search with learned ranking. v6 is a long-running rewrite; v5 is the supported line. Python daemon — wrong weight for Tamlinux core, good ranking/extension UX reference. |
| **Sherlock** | https://github.com/Skxxtz/sherlock | Rust/GTK4, GPL-3.0 | Widget/fallback-rich Wayland launcher (aliases, categories, async widgets). Explicitly developed on Arch/Hyprland; activity has slowed. Niche. |
| **Albert** | https://github.com/albertlauncher/albert | C++/Qt, **custom Albert licence v1.1 — not open source** | Excellent plugin launcher, but its licence forbids redistributing modified versions and restricts binary redistribution. **Excluded** from an open-source shortlist; listed only so it is not mistaken for one. Do not copy code from it into Tamlinux. |

## What the best ones agree on (the transferable lessons)

1. **Type-to-find beats browse-by-eye** for programs; grids/drawers are a
   secondary, discoverability view (GNOME, nwg-drawer), not the primary
   path.
2. **The dmenu protocol is the ecosystem.** Lines in, choice out, plus
   rofi's icon/metadata extensions, is how scripts compose. Any Tamlinux
   Go menu that cannot be driven this way cuts itself off from that
   ecosystem.
3. **Separate catalog, picker, executor.** j4-dmenu-desktop + bemenu/fzf/
   fuzzel + dex proves the split works with no daemon. pop-launcher,
   Elephant, KRunner and GNOME providers prove the same split at palette
   scale, with providers as separate processes speaking JSON lines or
   D-Bus — never in-process plugins in the dock.
4. **Ranking is frecency + match quality.** fuzzel remembers frequent
   apps; Ulauncher learns from choices; television and GNOME rank by
   frecency; fzy shows match scoring (word boundaries, shorter wins) is a
   small, well-understood algorithm. One shared history file makes the
   console and dock agree.
5. **Launching is a spec, not `exec` of a string.** Desktop Entry field
   codes (`%f %F %u %U %c %i`), quoting, `TryExec`, `OnlyShowIn`/
   `NotShowIn`, `Hidden`/`NoDisplay`, actions, `Terminal=true`,
   `Path=`, D-Bus activation, activation tokens/startup notification, and
   detaching from the launcher's process group/session so closing the
   dock or terminal does not kill the app. dex and app2unit are the
   readable references; GLib is the exhaustive one.
6. **No resident daemon is needed for speed** at app-launcher scale:
   pre-parsed catalog cache + inotify invalidation (j4-dmenu-desktop
   daemon mode, fuzzel's cache) or simply fast parsing (tofi) beats a
   always-running service on old hardware. Daemons (Walker/Elephant,
   Ulauncher, Vicinae) buy palette breadth, not launch speed.
7. **Scopes/channels, not modes you must memorise.** television channels,
   Walker provider prefixes, Anyrun plugins and KRunner runners all let
   one input box search apps, commands, files, windows and help, with the
   source labelled in the result. Rofi's named modes are the older,
   more explicit version of the same idea.

## Proposed Tamlinux architecture (proposal only)

One core, two renderers, one executor, dmenu-compatible:

- **`tam-go` core (libtam, C; Lua 5.5-written-5.4-compatible for user
  extensions):** builds the catalog from `.desktop` files
  (`$XDG_DATA_HOME`, `$XDG_DATA_DIRS`, Tamlinux's own entries), `$PATH`
  executables, and Tamlinux commands/actions (tag/set switching, settings
  panels, help topics). Keeps a frecency history file shared by both
  front ends. Exposes: list (machine-readable, stable IDs), query/rank,
  and launch-by-ID. Cache the parsed catalog; invalidate by directory
  mtime/inotify where available, with a plain rescan fallback.
- **Text front end:** a curses/VT renderer in the bemenu mould, usable in
  tam-last and on a kernel VT/kmscon with no graphical session. Also
  usable as a filter: `tam-go --list | fzf | tam-go --launch-id` and
  `tam-go --dmenu` (lines in, choice out) for scripts.
- **Dock front end:** the Go panel in tam-twig rendering the same ranked
  list with Ta, opened by click or keybinding, type-to-find first, with
  source labels (App / Command / File / Window / Help) and the focused
  set's context. If tam-pane grows wlr-layer-shell, external pickers
  (fuzzel first) also work unchanged; the dock must not depend on them.
- **Executor:** dex-shaped and portable — field codes, actions,
  `Terminal=true` via tam-last, working directory, D-Bus activation when
  present, activation token from tam-pane, clean detachment. On systemd
  rootstocks only, optionally delegate to `app2unit`/`uwsm app` for
  scope-per-app supervision; Alpine/Void/Gentoo take the direct path with
  identical user-visible behaviour.
- **Providers, later and out-of-process:** if Go grows beyond programs
  (files, windows, calculator, clipboard), copy pop-launcher's line-JSON
  or KRunner's D-Bus runner shape, with Lua providers. Not in slice 1.
- **Compatibility:** accept rofi/fuzzel dmenu conventions (including the
  icon protocol) so existing menu scripts run against Tamlinux's picker.

Slice 1 that proves it: catalog + frecency + text front end + executor,
tested on the 2012 MacBook Pro class hardware, with the dock Go panel as
slice 2 reusing the same core. Measure: cold start to first keystroke
accepted, catalog build time with a realistic `.desktop` count, memory
resident after exit (should be zero — no daemon).

## Reading list, in order

1. dmenu (protocol) — https://tools.suckless.org/dmenu/
2. fzy (matcher) — https://github.com/jhawthorn/fzy
3. bemenu (one picker, curses + Wayland backends, library) —
   https://github.com/Cloudef/bemenu
4. j4-dmenu-desktop (catalog feeder) —
   https://github.com/enkore/j4-dmenu-desktop
5. dex (executor) — https://github.com/jceb/dex
6. fuzzel (finished minimal Wayland launcher) —
   https://codeberg.org/dnkl/fuzzel
7. tofi (startup latency) — https://github.com/philj56/tofi/
8. rofi (modes + script protocol) — https://github.com/davatorium/rofi
9. fzf (terminal picker UX) — https://github.com/junegunn/fzf
10. pop-launcher (provider IPC) — https://github.com/pop-os/launcher
11. KRunner framework (D-Bus runners) —
    https://invent.kde.org/frameworks/krunner
12. Vicinae / Walker+Elephant / Anyrun (palette ceiling, and its cost) —
    https://github.com/vicinaehq/vicinae ,
    https://github.com/abenz1267/walker ,
    https://github.com/anyrun-org/anyrun

Clone the study set (not run by me):

```sh
mkdir -p ~/src/launcher-study && cd ~/src/launcher-study
git clone --depth 1 https://github.com/jhawthorn/fzy
git clone --depth 1 https://github.com/Cloudef/bemenu
git clone --depth 1 https://github.com/enkore/j4-dmenu-desktop
git clone --depth 1 https://github.com/jceb/dex
git clone --depth 1 https://codeberg.org/dnkl/fuzzel
git clone --depth 1 https://github.com/philj56/tofi
git clone --depth 1 https://github.com/davatorium/rofi
git clone --depth 1 https://github.com/junegunn/fzf
git clone --depth 1 https://github.com/pop-os/launcher
```

## Open questions for Fred

1. Does tam-pane expose wlr-layer-shell today, or is the Go panel purely
   tam-twig-internal? This decides whether fuzzel/bemenu can be blessed
   as external alternatives or only studied.
2. Should Go search only programs in slice 1, or also Tamlinux commands/
   settings/help from the start? (My recommendation: programs +
   Tamlinux commands; files/windows later via providers.)
3. Is a shared frecency history between console and dock wanted, given it
   is a record of what was launched? (It can be local-only, plain text,
   and deletable; fuzzel/Ulauncher/GNOME all keep one.)
