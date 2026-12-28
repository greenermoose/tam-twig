# Program launchers: market research survey and best practices for Tamlinux

Date: 2026-12-28
Status: research and proposal only. Nothing here has been adopted, built, or
run-tested under tam-pane. It extends the 2026-12-26 report
(`program-finding-and-launching-research-2026-12-26.md`), which compared
open-source launcher projects; this survey adds Windows, macOS, the Linux
desktops, text-console launching, and ranking/accessibility evidence, then
distills best practices for Tamlinux's planned Go menu.

Tamlinux constraints assumed throughout, from Fred's decisions: Wayland only,
own compositor (tam-pane), Ta framework, tam-last terminal; Alpine preferred
rootstock with Arch, Gentoo, and Void as equals (so no systemd-only design);
old laptops, roughly 4–8 GB RAM, as the target; dock is orientation-first,
not launcher-first; plain words; Lua 5.5 written 5.4-compatible.

## Verdict first

Every successful system, after thirty years of experiment, converges on the
same shape — and it is not one surface, it is three jobs kept separate:

1. **A stable place the user arranged** — pinned/favourite programs that never
   move unless the user moves them (Windows Pinned, macOS Dock left side,
   KDE/Xfce/Cinnamon favourites).
2. **A complete catalog the user can browse** — everything installed, in a
   predictable order, grouped by category (Windows All apps, macOS Apps
   view/Finder Applications, KDE Kickoff categories, Cinnamon menu).
3. **Type-to-find** — press one key, type a few letters, press Enter
   (Windows Search, Spotlight, GNOME overview search, KRunner, fuzzel).

Systems get into trouble when they merge these jobs dishonestly: Windows
mixing advertisements into "Recommended," Spotlight mixing web suggestions
into local files, GNOME offering search with no category browse, macOS
deleting Launchpad folders users had arranged for years. Systems earn trust
when each surface is labeled for what it is, ordering is predictable, Enter
does what the screen says, and nothing in the launcher phones home.

For Tamlinux the distilled answer is: **one catalog, one executor, several
front ends.** Parse the standard `.desktop` files once into a catalog; feed
the dock, the Go menu, settings search, and a text-console picker from that
same catalog with the same ranking; launch through one executor that handles
detaching, logging, single-instance raising, and failure messages in plain
words. Go opens showing useful things (often-used plus all programs) with
the search box already focused, so typing is an accelerator, never a gate.
No web results, no recommendations feed, no resident heavyweight daemon, no
icon-only grid.

## The market at a glance

| System | Arranged place | Browse all | Type-to-find | Registration | Main complaint |
|---|---|---|---|---|---|
| Windows 11 | Start Pinned grid; taskbar pins | All apps (list/category/grid) | Start/Search box, Best match | Start Menu `.lnk` + uninstall registry; MSIX manifest + AppUserModelID | Ads/web results in local search; scattered opt-outs |
| macOS (Tahoe/Golden Gate) | Dock pinned side | Apps view (fixed categories); Finder Applications | Spotlight Cmd+Space, modes for apps/files/actions/clipboard | App bundle `Info.plist` + LaunchServices database | Opaque ranking; Launchpad removal discarded user folders |
| GNOME | Dash favourites | App grid (paged, folders, no categories) | Overview search + D-Bus search providers | `.desktop` files | Search-only pressure; grid paging breaks spatial memory |
| KDE Plasma | Kickoff Favourites; panel pins | Kickoff categories | KRunner runners (apps, files, windows, calc, shell…) | `.desktop` files, KSycoca cache | Configurability; cross-runner ordering surprises |
| Xfce / Cinnamon / MATE | Menu favourites | Category menu | Search field in menu (name + description) | `.desktop` files | Dated; substring search; little integration |
| COSMIC | — | Applications Library grid | Launcher palette with prefixes | `.desktop` files via pop-launcher | Two surfaces to learn; prefix syntax undiscoverable |
| Standalone Wayland (fuzzel, rofi, bemenu, tofi) | — | — | Fuzzy picker, exits after launch | `.desktop` and/or PATH, dmenu protocol | No discovery for beginners; needs wlr-layer-shell |
| Command palettes (Vicinae, Albert, Ulauncher; Alfred/Raycast on Mac) | — | — | Palette + actions/extensions/clipboard | `.desktop`/bundle + extension stores | Resident daemon weight; accounts/subscriptions; Albert licence |
| Text console (shell, fzf, bemenu curses, j4-dmenu-desktop) | Aliases/functions | PATH listing | Tab completion, history, fuzzy filter | PATH + `.desktop` metadata | Metadata-free names; silent launch failures |

Two patterns in that table matter most. First, **browse and search are both
first-class everywhere people are happy** (KDE Kickoff+KRunner, COSMIC
Launcher+Library, Windows Pinned/All/Search); removing one creates the
market for third-party replacements (Arc Menu on GNOME, Alfred/Raycast on
macOS, Start-menu replacements on Windows). Second, **the paid/replacement
launcher market exists because of ranking distrust, not missing features**:
people pay Alfred/Raycast mainly for deterministic ranking they control,
clipboard/snippets, and composable actions — launching itself is free
everywhere.

## Windows: the Start menu, taskbar, and Search

Current Windows 11 Start (layout varies by staged rollout) contains a search
box, a user-ordered **Pinned** grid (drag to reorder, drag together for
named folders), a **Recommended/Recent** section (recently added, most-used,
recent files — each with its own Settings toggle), **All apps**
(alphabetical list, or category/grid views in newer builds), and an
account/power row. Microsoft documents pinning, folders, layout memory, and
the recommendation toggles on its Start customization page:
https://support.microsoft.com/en-us/windows/resize-the-start-menu-7db66602-6a89-2fcb-6108-55087cba2c5d

History is the lesson. Windows 95's hierarchical Start, then XP/7's
two-column menu with pinned/recent programs, search box, and jump lists, is
still the high-water mark in most rankings. Windows 8 removed the Start
button for a full-screen tile screen; backlash forced the button back in
8.1 and a real menu back in Windows 10. Users forgive additions; they do
not forgive removal of a visible, habitual entry point, or a full-screen
takeover for a small task.

The **taskbar** is the quiet success: one icon answers three questions —
can I start it, is it already running (line underneath), which one am I in
(accent highlight) — and right-click **jump lists** add a fourth: what was
I doing in it (recent/frequent files, app tasks like New Window). That is
orientation, not just launching, and it maps directly onto Tamlinux's
orientation-first dock.

**Windows Search** searches apps, Settings pages, indexed files, OneDrive,
and Bing web results from one box, grouped by category with a preselected
"Best match" so Enter opens it immediately. Ranking uses exactness plus
frecency from search/usage history. The durable complaint since Windows 10
is web results and promotions inside a local launcher, with no plain
Settings toggle to disable web results in consumer editions (users resort
to Group Policy/registry), and recommendation/ads controls scattered
across at least three Settings pages. The launcher is coupled to a
background indexer, a store, and an ad pipeline — and Start/search
sluggishness on supported hardware is attributed in reporting to exactly
that online/personalization work on the critical path of "open my program."
Windows 11's hardware floor (approved CPU list roughly Intel 8th-gen /
Ryzen 2000+, 4 GB RAM, TPM 2.0, Secure Boot) excludes precisely the old
laptops Tamlinux targets.

**Keyboard flow** is genuinely good and decades-stable: Win opens Start,
just type, arrows, Enter, Esc; Win+S search; **Win+R Run** — the exact,
no-ranking-surprises power launcher since Windows 95; Win+X power menu;
Win+1…9 launches/switches taskbar pins. Two launchers coexist: friendly
fuzzy search and exact Run. Experts keep Run because search ranking is
unpredictable. Tamlinux should mirror that split deliberately.

**Registration** has two worlds that can disagree: classic apps drop a
`.lnk` shortcut in the Start Menu Programs folder (presence = listed) plus
an uninstall registry entry; packaged MSIX apps declare themselves in a
manifest and get an **AppUserModelID**, a stable identity separate from
the executable path, used for taskbar grouping, pinning, jump lists,
notifications, and activation. The durable idea is that stable identity;
the mess is two registries producing ghost entries. Linux `.desktop` files
plus package-manager ownership already avoid most of this — if the
`.desktop` entry is treated as the single declaration.

**Accessibility:** fully keyboard-operable, independent text-size setting,
contrast themes, Narrator reads control names. Weakness: icon-grid Pinned
with small labels is harder than a text list; Microsoft has had to restore
list view as an option. A list with full names is the accessible default,
not a fallback.

## macOS: Dock, Spotlight, and the Launchpad lesson

As of late 2026 macOS 27 Golden Gate is current (September 2026,
Apple-silicon only); the big launcher change was macOS 26 Tahoe (2025),
which **removed Launchpad** and folded app browsing, actions, and clipboard
history into Spotlight. Tahoe is the last release relevant to Fred's
2012–2014 Intel Macs; Golden Gate shows Apple's direction (Siri AI in
Spotlight).

The **Dock** holds pinned apps left of a separator, up to three
suggested/recent unpinned apps, then files/folders/Stacks and Trash. A dot
means running; a badge means action needed. Right-click gives windows,
recent documents, app commands, Keep in Dock, Open at Login, assign to a
Space; dragging a file onto an app opens it there. Complaints: magnification
moves targets as you aim; auto-hide adds edge-hunting; pinned, running, and
recent share one visual language so newcomers cannot tell installed from
running from recent — the dot is too subtle to teach the model; no text
labels except on hover.

**Spotlight** (Cmd+Space) in Tahoe has four modes — Applications, Files,
Actions, Clipboard (Cmd+1…4) — hundreds of app/system actions via the App
Intents API, and **Quick Keys**, short typed strings that run an action.
Indexing is a local daemon (`mds`/`mdworker`); Apple says the index stays
on-device, but Suggestions (web/App Store/knowledge results in the same
panel) send queries and approximate location to Apple. Ranking is opaque
and not user-tunable: no "apps before documents, always," no pinning a
result to a query, no explanation. Indexer CPU storms on `node_modules`
and after `git checkout` are a developer staple complaint. One box mixing
local files, web, AI answers, and actions is convenient until the user
needs predictability.

**Launchpad's removal** teaches in both directions. A 2023 TidBITS poll of
800+ longtime Mac users found 70% never used Launchpad, 7% daily — a
browse grid is a minority tool. But removal produced sustained backlash
from people who had built folder layouts over years: Apple discarded their
arrangement with no migration, and the replacement Apps view has fixed
categories, no folders, no custom order, no hiding clutter. For the
minority who browse, **user-owned arrangement is the feature**. The quiet
survivor is Finder's Applications folder — just a folder, sortable,
searchable, drag-to-Dock — which never went away.

**Registration:** an app is a self-describing bundle (`Info.plist` declares
bundle ID, name, icon, document types, URL schemes, category);
LaunchServices maintains the database mapping IDs/types/handlers to apps;
Gatekeeper checks signature/notarization on first launch of quarantined
downloads. Copy the self-description; skip the hidden database that can
disagree with the filesystem and fail silently.

**Third-party launchers** — LaunchBar (1996, abbreviation search that
learns from your picks), Quicksilver (2003, object → action → object
grammar), Alfred (2010), Raycast (2020) — show what people pay for:
deterministic learnable ranking, clipboard history and snippets,
composable actions/workflows, integrations, speed. Tahoe's Spotlight
absorbed clipboard and some actions, narrowing but not closing the gap.
Raycast-class weight (Electron, account, subscription, AI credits) is the
anti-model for old laptops; Alfred's local-first, no-account, buy-once
model is the respectable end.

## Linux GUI: desktops and standalone launchers

**GNOME** — Super/Activities opens Overview: windows, workspaces, dash,
search field focused. Typing searches apps first, then D-Bus search
providers (Files, Settings, Calendar, Software…), reorderable/disableable
in Settings. Super+A opens a paged alphabetical app grid with user folders,
no categories. Strength: one gesture for windows and launching, excellent
type-to-find, settings findable by synonym. Complaints: grid pagination
hides apps and installs shift pages (spatial memory breaks); no category
browse for the user who forgot a name; provider noise/latency. Arc
Menu/Dash-to-Dock demand is a signal, not a failure to educate away.

**KDE Plasma** deliberately ships two tools. **Kickoff** (Meta) is the
browseable menu: Favourites, categories, Recent, Places, power/session,
search field focused (typing switches to KRunner results). **KRunner**
(Alt+Space) is the command palette: plugin *runners* for apps, files,
windows, settings, calculator, conversions, web shortcuts, shell commands,
emoji. One shared app model (KSycoca cache) underneath. Best browse+search
pairing and best extensibility on Linux; complaints are hover-fiddly
categories, cross-runner ordering surprises, sheer configurability.

**Xfce Whisker Menu** (favourites, category buttons, recent ten, search
focused, searching name *and description* so "browser" finds browsers) and
**Cinnamon's menu** (favourites sidebar, categories, app list, search —
the Start menu Windows migrants learn fastest) prove category menus
persist because they answer "what is installed?" and "what was that
program called?" — questions search cannot. **COSMIC** splits Launcher
palette (Super; apps/windows/files, prefixes like `=` calculator, `t:`
terminal, `?` help) from Applications Library grid (Super+A) — the
clearest modern statement of the two jobs, at the cost of two surfaces and
undiscoverable prefixes. **elementary Pantheon** is calm and learnable in
a minute, with grid-paging limits.

**Standalone Wayland launchers** all assume `wlr-layer-shell` (overlay +
exclusive keyboard), so they do not run on GNOME/Mutter — which makes
tam-pane's protocol list the decision that determines which third-party
launchers Tamlinux users can even try. **fuzzel** (C, MIT) is the minimalist
benchmark: desktop-entry mode with icons, fuzzy match, frecency, desktop
actions, dmenu mode for scripts, nothing resident, exits after launch —
the model to copy for old laptops. **rofi** (native Wayland since 2.0 beta,
2025) is the scriptable power tool at config-complexity cost. **wofi**,
**bemenu**, **tofi** prove a picker primitive plus scripts covers power
users but leaves discovery to the user. **Vicinae** (Raycast clone, Qt +
React/TypeScript extensions, resident daemon) shows where expectations are
moving and what it costs on 4 GB. **Albert** is polished but its custom
licence is source-available, not open source — do not bundle or recommend
as a Tamlinux component (consistent with the Dec 26 report). **Ulauncher**
(Python/GTK, resident) is friendly and heavier. History's lesson: Electron
resident launchers (Cerebro) die on memory; Quicksilver-grammar clones
(GNOME Do, Kupfer) were powerful and unlearned; depending on a global
activity daemon (Zeitgeist) is fragile — GNOME/KDE replaced it with
in-shell usage tracking.

### The plumbing, where launchers actually succeed or fail

Every Linux launcher is a view over **`.desktop` files** (Desktop Entry
spec 1.5: https://specifications.freedesktop.org/desktop-entry/1.5/recognized-keys.html).
Keys that matter: `Name` (localized), `GenericName` ("Web Browser"),
`Comment` (description — Whisker/Cinnamon search it), `Keywords`
(localized synonyms, not displayed — the synonym hook), `Categories`,
`Icon`, `Exec`, `TryExec` (hide if binary absent), `Terminal`, `Path`,
`MimeType`, `Actions` (New Window etc., surfaced on right-click and in
search), `NoDisplay` (MIME association only, not menus), `Hidden` (user
deleted it — suppress lower copies), `OnlyShowIn`/`NotShowIn` (against
`XDG_CURRENT_DESKTOP`), `DBusActivatable`, `StartupWMClass`,
`SingleMainWindow`. `Exec` field codes (`%f %F %u %U %i %c %k %%`) must be
expanded/stripped correctly; never shell-split naively, never `sh -c`
unescaped.

**Discovery/precedence:** `$XDG_DATA_HOME/applications` overrides
`$XDG_DATA_DIRS/applications` in order, plus Flatpak/snap export dirs when
present; same desktop-file ID, first wins entirely, no merging. Watch the
directories (inotify) and refresh live — a launcher needing restart after
install feels broken. **Icons:** theme → `Inherits` → `hicolor` →
`/usr/share/pixmaps`; cache rasterized icons at display size, never
re-render SVG per keystroke; generic placeholder, never blank rows —
missing themes are common on minimal Alpine. **MIME/defaults:**
`MimeType=` declares capability, `mimeapps.list` decides defaults; a
launcher that opens files must honour it and offer "open with," not invent
associations.

**Activation, three routes:** (1) plain spawn of `Exec`; (2) D-Bus
activation (`DBusActivatable=true` → `org.freedesktop.Application`
Activate/Open/ActivateAction; single-instance and actions for free);
(3) systemd user scopes (`app-<id>-<pid>.scope` under `app.slice`) via
GNOME/KDE/uwsm/app2unit for cgroup accounting and clean kill. **On
Alpine/OpenRC, Void/runit, Gentoo/OpenRC, route 3 does not exist.** The
portable core must be setsid spawn + detach + per-app log + activation
token; use a systemd scope only opportunistically when a user manager
answers. Never make scope creation a launch prerequisite.

**Single-instance/raise:** the app decides (GApplication, Qt, browser
remote); the launcher's job is to activate the existing window when the
app is running, which needs compositor knowledge — match `app_id`/
`StartupWMClass` to foreign-toplevel handles. tam-pane owning both dock
and window list makes this reliable in a way external launchers cannot
match. Explicit "New Window" action overrides. Startup notification /
xdg-activation gives busy feedback and focus-stealing prevention; without
it, slow apps on old laptops look like failed launches and users
double-click.

**Frecency as practised:** GNOME ShellAppUsage scores focused time
(7-second minimum, halving at cap, purging stale), gated by a privacy
setting; KDE uses KActivities/recents; fuzzel/rofi keep launch counts.
Consensus ranking: exact/prefix name > word-prefix > substring >
GenericName/Keywords/Comment > fuzzy subsequence; frecency breaks ties
*within* a match bucket, never promotes a poor match above a good one;
recently-installed gets a temporary boost; running windows rank with or
above launchable apps but visually distinct ("switch to" vs "launch").

**Keyboard flow is universal:** Super (or Super+Space) opens, typing
filters immediately with no mode switch, Enter = top hit, arrows/Tab
move, Esc clears then closes, type-ahead never loses characters during
the open animation. Categories vs search-first is a false choice: every
successful desktop ships both.


## Linux text console: the shell is the original launcher

The shell resolves a bare name in fixed order — function, builtin, each
`$PATH` directory, hash-cached — and on failure calls
`command_not_found_handle` if defined, else exits 127. That hook is where
distros plug in "did you mean / install package X?" — a model Tamlinux
should copy in plain words, not as a bare error. Around that core:
**tab completion** (prefix over commands/files/subcommands; teaches names
while typing, requires knowing first letters), **history + Ctrl-R** (fzf
replaces it with fuzzy search over history/files/directories; powerful for
experts, invisible to a beginner with no history), **aliases/functions**
(a private catalog layered over PATH — import them, show the expansion,
"gs → git status"), and **PATH scanning** (`compgen -c`, `dmenu_path`:
cheap and complete but metadata-free — thousands of entries, no
description, no GUI/daemon/dangerous distinction).

**dmenu's enduring idea** is separation of catalog, picker, and executor:
newline items on stdin, keyboard filtering, chosen line on stdout, caller
decides. Descendants split by rendering and matching: **bemenu** keeps
the stdin/stdout contract with Wayland, X11, and **curses (tty)** backends
— proof one picker core can serve GUI and console. **fzf/skim** are
general fuzzy filters with preview/multi-select/shell integration.
**fzy** is a small C selector valued for its scoring. **peco/percol**
default to substring/smart-case with fuzzy opt-in — many users prefer
predictable substring filtering with space-separated AND terms and
`-term` exclusion over always-fuzzy. Exit behaviour is protocol: Enter
prints selection, exit 0; Esc/Ctrl-C prints nothing, non-zero; Shift-Enter
in dmenu prints the typed text itself, doubling as a command line.
Preserve all three in both Tamlinux front ends.

**Metadata: `.desktop` vs PATH.** j4-dmenu-desktop scans `.desktop`
files, feeds names (optionally generic name and binary) to any dmenu-like
picker, executes the entry, wraps `Terminal=true` in a terminal; daemon
mode pre-parses and watches with inotify. dex is the executor half alone:
honours `TryExec`, `Path`, `Terminal`, actions, `OnlyShowIn`/`Hidden`,
strips/expands field codes. Trade-off: `.desktop` gives human name,
comment, icon, categories, keywords, MIME types — but only for GUI-ish
apps, and entries can lie or go stale. PATH gives everything runnable,
including console tools, with no explanation. Best practice: **merge,
de-duplicate by executable, prefer `.desktop` metadata, keep PATH-only
tools in a clearly labelled "command-line tools" group, and show the
binary name as secondary text** — "Files (nautilus)" teaches the command
name while launching by plain words.

**File managers and tmux launch by other nouns.** nnn/lf/ranger launch by
file (Enter → MIME default app, `!` → shell command); lesson: "open this
thing" and "run that program" are two faces of one catalog, and the
executor needs MIME/default resolution plus an "open with…" picker using
the same ranking. tmux is a session launcher (named sessions persist,
detach/reattach, one command starts a work set); the Tamlinux analogue is
sets/tags — launching should be able to place a program into a named set,
and re-launching a singleton should focus, not duplicate.

**Launching GUI apps from console** is where naïve code fails: `app &`
ties the app to the terminal (SIGHUP on close, output corrupts the TUI).
`nohup` only ignores SIGHUP; `disown` only edits the job table;
**`setsid -f`** starts a new session with no controlling terminal — the
correct detach. Executor recipe: setsid, stdin from `/dev/null`,
stdout/stderr to a per-app log (not `/dev/null` — beginners need "why
didn't it start?"), preserve `WAYLAND_DISPLAY`/`DISPLAY`/
`XDG_RUNTIME_DIR` from the session (a bare VT login has none, so GUI
launch must fail in plain words or hand off to the running compositor),
report spawn failure synchronously, never let the picker's exit code
masquerade as the app's. On systemd, scopes add cgroup ownership; on
OpenRC/runit there is no user manager, so the executor itself keeps a
small registry (pid, name, set, start time) the dock/Go can list and
kill. Design the executor API once; back it with scopes on Arch, plain
setsid+registry elsewhere, identical behaviour.

**Kernel VT constraints** set the floor: fbcon has bitmap fonts, limited
Unicode, no mouse, no scrollback; kmscon (userspace, DRM/KMS) adds full
Unicode, XKB layouts, mouse — but holds the GPU exclusively, so GUI
launch needs it to release. A console launcher must assume **keyboard
only, 16 colours, possibly no Unicode icons/emoji, ~80×25 minimum, no
hover/tooltip**: ASCII-safe markers, text labels, reverse-video selection
(not colour alone), identical keys to the GUI. Anything requiring a
mouse or icon recognition in console is a parity bug.

## Ranking, search, and accessibility evidence

**Frecency vs recency vs frequency.** Pure frequency freezes old habits;
pure recency lets one accidental launch dominate. Firefox Places weights
visits by type and age (~30-day half-life currently). zoxide is the small
legible version: +1 per visit, ×4 within an hour, ×2 within a day, ÷2
within a week, ÷4 older, global aging past a cap. For ~100 apps,
zoxide-scale simplicity beats Firefox complexity — but frecency must be
**capped and explainable** ("shown first because you use it often"),
decay over weeks not hours (a monthly tax program should not vanish),
and never apply on first run: beginners need a curated stable starting
order, not an empty "recent" list.

**Fuzzy matching.** fzf v2 is a modified Smith–Waterman dynamic program:
bonuses for word boundaries, camelCase, consecutive runs, first
character; gap penalties cancelling a boundary bonus beyond ~8 skipped
characters. fzy uses Needleman–Wunsch-style DP with affine gaps
(consecutive 1.0, after `/` 0.9, word boundary 0.8, capital 0.7). All
are subsequence matchers — superb for experts typing initials, **harmful
as the only mode for beginners**: short queries match almost everything,
results look arbitrary, typos "match" the wrong app, ordering cannot be
learned. Mitigations in practice: rank exact-prefix > word-prefix >
substring > subsequence; require substring until 3+ characters; highlight
matched letters so the reason is visible; offer plain substring mode;
search name + generic name + keywords + binary, so "write letter" finds
the word processor whatever it is called. LaunchBar's learned
abbreviations are the humane version: the abbreviation *you* used to pick
an item matches it more strongly next time — learning the user can see
and reset.

**Choice, stability, muscle memory.** Hick–Hyman decision time grows
with log₂(n+1) only for known, equally likely alternatives; scanning
unfamiliar items grows roughly linearly, and hierarchy depth is
break-even on decision time alone — visual search, scrolling, and
pointing dominate. A flat searchable list of 100 is fine if typing
narrows it; a browsable grid should show a small curated set first; deep
category trees are not justified. Adaptive reordering trades search cost
for memory cost: frequency/recency reordering of menus can be slower and
more error-prone than static menus, while a **split menu** — small
frequent section duplicated above a stable full list — keeps both
benefits. Never re-rank the browsable list under the user; confine
frecency to a labelled strip and to tie-breaking inside search results,
where the query already destroyed spatial position.

**Search-first vs browse.** Search requires recall of a name; browsing
requires only recognition. Browse suits novices, small collections, and
learning what exists; search suits experts, large collections, known
items. A revived-laptop beginner does not know "Firefox," "LibreOffice
Writer," or "Files" exist — a blank search box teaches nothing. The
launcher must open showing something useful with the search box focused:
typing is an accelerator, not a gate.

**Icons + text.** Nielsen Norman Group finds only home, print, and
search/magnifier near-universally recognised; other icons are ambiguous,
and text labels must be visible at all times, not hover tooltips.
Icon+text scans faster than text alone once learned; text carries
meaning until then — and is the only option on the console, for screen
readers, and at large text sizes. Corollary: full keyboard path, visible
focus, no colour-only meaning, generous row height, plain name first
with technical name second.

## Best practices distilled

1. **Three jobs, honestly labelled.** Pinned by you (stable, user-ordered),
   All programs (complete, predictable, category-browseable), Recent/Often
   used (local, labelled, one toggle, easy to clear). Never mix promotions,
   web results, or AI answers into any of them.
2. **One visible door that never moves.** A text-labelled **Go** button in
   a fixed dock place, plus one keyboard shortcut, plus a console command —
   same catalog behind all three. Add ways in; never remove the habitual
   one (Windows 8, Launchpad).
3. **Open useful, search focused.** Often-used strip plus stable
   alphabetical/category list on open; typing filters instantly; Enter is
   predictable — exact name match always first, frecency only breaks ties
   within a match tier.
4. **Tiered, explainable matching.** Exact > prefix > word-prefix >
   substring > keywords/generic name > subsequence fuzzy; matched letters
   highlighted; plain-word synonyms searched ("letter," "photo," "web");
   learned abbreviations stored in a readable local file the user can
   inspect, edit, reset.
5. **One catalog from standard files.** `.desktop` entries are the single
   declaration (stable ID separate from path — the AppUserModelID/bundle-ID
   lesson), merged with PATH-only tools (labelled), aliases (expansion
   shown), settings entries (registry synonyms), and Tamlinux actions.
   Honour Hidden/NoDisplay/OnlyShowIn/TryExec/Actions/field codes; watch
   directories and refresh live; answer "why isn't X listed?" in plain
   words instead of failing silently.
6. **One executor that does the hard parts once.** setsid detach, per-app
   log, plain-word failure ("could not start X: …"), Terminal=true via
   tam-last, D-Bus activation when declared, xdg-activation token,
   systemd scope opportunistically / registry+kill elsewhere, raise-if-
   running with explicit New Window override, place-into-set support,
   GUI-from-VT hand-off or honest refusal.
7. **Dock for orientation, Go for finding.** Dock shows pinned/running/
   active distinctly (text labels, running marker stronger than a dot),
   right-click for windows/recent files/quit/keep-here, drag-file-onto-app
   to open. No magnification, no auto-hide by default, no pinned-app
   sprawl, fixed positions for muscle memory on old trackpads.
8. **Browse arrangement belongs to the user.** Categories from `.desktop`
   files by default, but users can pin, hide, and make their own groups —
   and upgrades migrate that arrangement, never discard it.
9. **Actions, small and local.** `.desktop` Actions plus a few Tamlinux
   verbs (eject, kill hung program, lock, settings pages) in Go, noun→verb,
   scriptable in Lua, identical from console. No extension store, no
   in-process plugins that can hang typing.
10. **Cheap indexing, instant open.** Index program entries and
    user-chosen folders only, incrementally, with visible exclusions;
    catalog cached, icons raster-cached, no daemon crawling the disk, no
    network on the launch path. Picker appears instantly and filters
    within a frame per keystroke on a 2012 laptop — measured, not hoped.
11. **Console parity by design.** Same names, order, ranking, and keys in
    GUI Go, tam-last, and kernel VT; keyboard-only, ASCII-safe,
    reverse-video selection; test on fbcon, not only kmscon.
12. **Teach while launching.** Every row: plain name, one-line purpose,
    command name. Command-not-found suggests the catalog entry and how to
    install it, in plain words. First run shows a curated starting set,
    not an empty recent list.

Anti-patterns, collected: the feed in the launcher (ads, tips, web
results); removing/moving the habitual door; scattered negative
personalization controls; opaque ranking with cloud suggestions;
replacing user arrangement with computed categories; heavyweight resident
palette with account/subscription; search-only with no browse;
fuzzy-only re-ranking everything; icon-only grids and hover labels;
inventing parallel metadata/process rules (own registry, shell-string
Exec, systemd-only launching, source-available components).

## Proposed Tamlinux shape (proposal only)

**Surfaces.** Dock keeps orientation (sets/tags, focused-window tags,
status, privacy, session) plus the stable labelled **Go** button. Go
opens as a panel — not full-screen — with search focused, an "Often
used" strip, then "All programs" (alphabetical, category filter chips in
plain words: Internet, Office, Pictures, Sound, System, Command-line
tools…), running programs marked "switch to" distinctly from "launch."
Settings entries and Tamlinux actions appear in search results in their
own labelled groups, using the setting-registry synonyms, so "text size"
and "wifi" land where the settings design already promises. A separate
exact **Run a command** path (the Win+R lesson) sits one keystroke away
for experts, with history. The console picker (`tam-go` on VT/SSH/tam-last)
is the same list, same order, same keys, text only.

**Ranking, stated in plain words** (and printed in help): exact name,
then starts-with, then word starts-with, then contains, then plain-word
synonyms/generic name, then initials/fuzzy; within each tier, often-used
first, then alphabetical. Learned abbreviations boost within their tier.
Frecency is zoxide-simple, week-scale decay, capped, on-device only,
with a settings toggle and "Forget recent programs and files" button.
Pinned and All-programs order never change except by the user's hand.

**Catalog.** Lua-readable cache built from `.desktop` files across XDG
dirs (identical on Alpine/Arch/Gentoo/Void), Flatpak/snap dirs when
present, PATH-only executables labelled as command-line tools, shell
aliases with expansions, settings-registry entries, Tamlinux verbs.
Keyed by desktop-file ID + mtime, watched with inotify, refreshed live
after installs. Tamlinux's own programs ship exemplary `.desktop` files
— GenericName, Comment, and Keywords in plain words are the synonym
system for free. A `tam-go --why <name>` (and a Go details line) explains
any missing/hidden/broken entry.

**Executor.** One code path for GUI, console, dock, and scripts: parse
Exec field codes properly; D-Bus activation when declared; setsid +
per-app log + synchronous spawn-failure report; Terminal=true in
tam-last; activation token; systemd scope if a user manager answers,
registry+kill otherwise; raise existing window via tam-pane's
window→app mapping (switching set/monitor and showing where it went),
New Window action for a second instance; optional place-into-set.
Launcher process exits after launch (fuzzel model); only the catalog
cache may be pre-warmed in tam-twig, and only if measurement on old
hardware says cold start needs it.

**Protocols.** Implement `wlr-layer-shell` and
foreign-toplevel-management in tam-pane so fuzzel/rofi/bemenu work
unmodified — user choice, and a free test suite for protocol correctness.
This remains the load-bearing gate from the Dec 26 report.

**Performance budgets to measure on floor hardware** (2012–2014 laptop,
4 GB): Go panel visible <100 ms from keypress with warm cache, <300 ms
cold; filter <16 ms per keystroke over ~500 entries in Lua (else move
matching to a tiny C helper, keep policy in Lua); catalog rebuild after
install <1 s incremental; resident cost of anything always-on near zero
and event-driven, no polling. Numbers are targets to verify, not claims.

**Accessibility defaults:** text labels always, list primary (grid
optional), large-text setting respected, visible focus, no colour-only
meaning, every control named for AT-SPI/screen readers, full keyboard
path including number keys for pinned dock programs, targets that do
not move, usable at 1024×768 grayscale.

## Implementation slices, if Fred wants them

1. **Catalog + console picker + executor.** `.desktop` parser honouring
   the boring keys, PATH merge, tiered ranking, frecency file, curses/VT
   picker, setsid executor with logs and plain-word failures. Testable
   headless and on fbcon before any GUI exists; validates the ranking
   and metadata decisions cheaply.
2. **Go panel in tam-twig** reusing slice 1: search, often-used strip,
   all-programs browse, running/switch distinction, actions, settings
   entries. Needs the layer-shell/foreign-toplevel decision.
3. **Dock integration:** pinned/running/active states, right-click
   windows/recent/quit, drag-file-onto-app, number-key launching.
4. **Polish:** learned abbreviations UI, `--why` explanations,
   command-not-found suggestions, first-run curated set, icon cache
   tuning on Alpine-minimal installs.

## Open decisions for Fred

1. Does tam-pane expose `wlr-layer-shell` (and foreign-toplevel-
   management)? This decides whether fuzzel/bemenu/rofi are blessed
   alternatives or only studied. (Carried from Dec 26, still open.)
2. Go shortcut: Super alone, Super+Space, or both — and does Super alone
   conflict with set/tag switching?
3. Should Go search files and recent documents at all in slice 1–2, or
   programs/settings/actions only, with files left to the file manager?
   (Every system that mixed files in got ranking complaints; every
   system that left them out got asked for them.)
4. Often-used strip on by default, or favourites-only until the user
   opts in? (Privacy posture vs beginner helpfulness.)
5. Category names in plain words — use freedesktop main categories
   as-is, or Tamlinux plain-word labels mapped onto them?

## Sources

Primary/official where possible; review and poll evidence labelled as
such in the text. Windows: Microsoft Support Start customization and
taskbar/search pages, Microsoft Learn AppUserModelID and install/uninstall
requirements, Microsoft Q&A on disabling web search. macOS: Apple
Support Dock/Spotlight/privacy pages, Apple developer bundle and
Gatekeeper notes, TidBITS Launchpad poll (2023, sample), MacRumors/
Wikipedia for Tahoe/Golden Gate dates. Linux: freedesktop.org Desktop
Entry 1.5, MIME-apps, and icon-theme specs; GNOME help on search;
KDE/Xfce/Cinnamon/COSMIC/elementary documentation; fuzzel/rofi/wofi/
bemenu/tofi/Vicinae/Ulauncher project pages; ArchWiki uwsm; app2unit and
systemd-run manuals. Console/ranking: Bash manual, dmenu/bemenu/dex/nnn/
zoxide man pages, j4-dmenu-desktop and fzf/fzy algorithm sources, Firefox
Places ranking docs, NN/g icon-usability research, adaptive-menu and
Hick's-law literature. Full URLs for load-bearing claims are inline in
the research slices summarized above; the Dec 26 report carries the
open-source project comparison and licences in detail.
