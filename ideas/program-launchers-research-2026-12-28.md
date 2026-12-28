# Program launchers and start menus: research for Tamlinux Go

Date: 2026-12-28. Scope: design research only; no code was changed.
Go today: search box above 12 equal, text-only rows (Start, Quick
Launch, Apps, Learn, Trigger, Style, Setup, Install, Remove, Update,
About, System). Each submenu replaces the list and adds "Go back".
Suspend, Logout, Reboot and Shutdown appear in both Quick Launch and
System. Details and code references are in section 2.

## 1. How to read this report

Every claim that matters carries one of these labels:

- **DOC** — the vendor's or project's own documentation or source.
  This proves what the software does, not that it is good.
- **STUDY** — a controlled usability study or a measured test with
  named participants or tasks.
- **FIELD** — real-world reports: support forums, issue trackers,
  reviews and release notes after a redesign. Useful for "what broke
  for people", weaker on how common it was.
- **INFERENCE** — my reasoning from the above. Opinion is labelled
  as opinion.

Search date 2026-12-28. Search paths: vendor manuals (Microsoft,
Apple, Raycast, Alfred, GNOME Help, KDE docs, System76, Google
Chromebook Help, Linux Mint/Cinnamon), project sources and READMEs
(rofi, fuzzel, Walker, Vicinae), GNOME's GitLab issue tracker,
Nielsen Norman Group material via contemporary reporting, and the
CHI/HCI literature on menu stability. Existing Tamlinux notes in
ideas (windows.md, macos.md, raycast.md, gnome-shell.md,
kde-plasma.md, chromeos.md, synthesis.md) were read first and are
built on, not repeated blindly.

Step counts use one convention throughout: **open** counts once,
each typed word or keypress group counts once, each click or arrow
step to a different row counts once, Enter/confirm counts once.
Counts assume the user knows the app name unless "browse" is said.
They are arithmetic from the documented interaction, not timed
tests, so treat differences of one step as noise and differences
of three or more as real.

## 2. Go today, as built

From [default.jsonc](../src/desktop/menu/default.jsonc),
[menu-model.c](../src/menu-model.c) and
[main.c](../src/main.c) in tam-twig:

- **Before typing:** the 12 top-level routes in fixed data order.
  No favorites, no recents, no running apps. Order never changes
  on its own. (DOC — observed in source)
- **Search:** case-folded substring match over label, id leaf,
  aliases and description words; every query term must match.
  No fuzzy matching, no ranking: matching rows keep data order.
  With a query, descendants of the current route also match, so
  search widens inside the current submenu only. Apps are sorted
  alphabetically and also match generic name and keywords. (DOC)
- **Categories:** one replaced list at a time. Depth can reach
  three levels (Setup → Defaults → Browser → Firefox), each level
  costing a "Go back" row to leave except Escape/outside dismiss.
- **Icons:** every row has an `icon` name in the data, but the
  renderer adds text buttons only (`add_menu_button` adds a label;
  a checked row gets a " ✓" suffix). Icons are stored, not shown.
- **Power:** Suspend/Logout/Reboot/Shutdown under both Quick
  Launch and System. They are not identical: Quick Launch Suspend
  runs `tam-system-suspend suspend-then-hibernate`; System Suspend
  runs plain `tam-system-suspend` and hides when suspend is
  toggled off. Neither path shows a confirmation in Go itself;
  any confirm must come from the `tam-system-*` action.
- **Cost:** the catalog and provider rows are capped (2048 rows,
  256 KiB files in menu-model.c) and apps come from the existing
  GAppInfo list. There is no separate resident indexer. That keeps
  Go light, at the price of rebuilding rows per keystroke.

Two step counts for the baseline (open = Meta+Space or dock click):

- Known app: open, type "fire" (or open → Apps → browse), Enter ≈ 2–3.
- Shutdown: open, click/type System, click Shutdown ≈ 3, or
  open → Quick Launch → Shutdown ≈ 3. Two homes, same length.

## 3. The field at a glance

Short cells only; detail and evidence follow in section 4.

| Launcher | Before typing | Ranking moves? | Layout | Power |
|---|---|---|---|---|
| Windows 7 Start | Pinned + recent programs | Recent list reorders | Two panes + All Programs tree | Button + arrow menu |
| Windows 10 Start | Pinned tiles + app list | Search reorders; recents in jump lists | Tiles + list, one surface (later split) | Power button, flyout |
| macOS Spotlight | Suggestions/apps (Tahoe: Apps view) | Yes — learned, opaque | One list; Apps = category grid/list | Apple menu, not Spotlight |
| Launchpad (pre-Tahoe) | All apps, your pages/folders | No — yours stays put | Full-screen icon grid | None (Apple menu) |
| Raycast | Favorites, suggestions, recents | Yes — frecency + alias latch | One list + Action Panel | System Commands extension |
| Alfred | Default results by usage | Yes — 4-week rolling + latch | One list (+ buffers, workflows) | Keywords run system commands |
| GNOME Activities | Windows + dash favorites | Search yes; grid removed "Frequent" | Overview + app grid | Top-right system menu (outside) |
| KDE Kickoff | Favorites grid | Search pre-selects top result | Tabs: Favorites/Apps/Places/Recent | Leave button → dialog |
| KRunner | Nothing (blank box) | Yes — match score | One list | None built in |
| COSMIC Launcher | Recent apps/windows prompt | Yes — ranked matches | One list; App Library = grid | Panel menu (outside) |
| ChromeOS Launcher | Recent apps + search box | Mild — recents first | Folder → all-apps grid, categories | Status area (outside) |
| Cinnamon Menu | Favorites column + categories | Mostly stable; search filters | Sidebar + category list (two panes) | Bottom-left buttons |
| rofi | Full list (drun/run/script) | Optional history/fzf sort | One list or grid, themed | None built in (scripts) |
| fuzzel | Full list, frequent first | Optional cache sort; can disable | One compact list | None built in |
| Walker | Apps (Elephant providers) | Configurable ordering | One list; prefixes switch provider | Provider scripts only |
| Vicinae | Root items, favorites | Raycast-like learned ranking | One list + views (Raycast model) | Built-in controls via modules |

## 4. Launcher by launcher

Each entry covers the same ten questions: (1) before typing,
(2) search and movement, (3) categories, (4) favorites/recents,
(5) icons/text/density, (6) keyboard/mouse steps, (7) power,
(8) newcomer discovery, (9) speed/memory on old machines,
(10) complaints. Step counts give two tasks: **K** = launch a
known app by name, **B** = find an app by browsing, **S** = shut
down (or suspend). Only the interesting numbers are spelled out.

### 4.1 Windows 7 Start menu

1. **Before typing (DOC):** left pane shows pinned programs above
   a line, most-recently-used programs below it; right pane shows
   user places (Documents, Computer, Control Panel). Search box
   sits at the bottom of the left pane, empty.
2. **Search (DOC):** typing filters programs, Control Panel items
   and files as you type; Enter launches the top hit. The recent
   list below the line reorders as you use programs, so positions
   there move. Pinned items do not move.
3. **Categories (DOC):** no categories on the first screen. "All
   Programs" replaces the left pane with the folder tree.
4. **Favorites/recents (DOC):** pinning is explicit (right-click →
   Pin to Start Menu) and permanent until unpinned; recents are
   automatic and capped. Hovering a program shows a Jump List of
   its recent files/tasks.
5. **Icons/text (DOC):** 32px icons with labels in both panes;
   roughly a dozen programs visible without scrolling. Icon plus
   word, never icon alone.
6. **Steps:** K ≈ open + type 3–4 letters + Enter = 3. B ≈ open +
   scan left pane (1 click if pinned/recent, else All Programs +
   walk tree ≈ 3–4). S = open + click Shut Down = 2.
7. **Power (DOC):** one Shut Down button; the small arrow beside
   it holds Switch User, Log Off, Lock, Restart, Sleep, Hibernate.
   The destructive everyday action is the big default; the rarer
   ones hide one step away. Behaviour is configurable, including
   asking before shutdown.
8. **Discovery (INFERENCE from DOC):** strong. Everything a new
   user needs is labelled text on screen; nothing requires typing.
   The right pane names system places in words.
9. **Old machines (DOC/INFERENCE):** Start is part of the shell;
   searching uses the Windows Search indexer, a separate service
   whose indexing cost is paid continuously, not at menu-open time.
   The menu itself renders instantly from cached shortcuts.
10. **Complaints (FIELD):** few for the menu itself — it is the
    baseline later versions are measured against. Recurring gripe:
   the MRU list shifting under muscle memory, and search missing
   things that are not indexed.

Sources: PCWorld Start-menu guides; Windows 7 training material
describing pinned/MRU split and search box
([pcworld.com](https://www.pcworld.com/article/434850/personalize-the-windows-7-start-menu.html),
[pcmatic.com](https://www.pcmatic.com/blog/2012/02/24/windows-secrets-newsletter-fine-tuning-the-windows-start-menu/)).

### 4.2 Windows 10 Start menu (and the road through 8 and 11)

1. **Before typing (DOC):** one surface: pinned/live tiles on the
   right, alphabetical app list on the left, user places at the
   bottom-left, power button at the bottom-left. Search box in
   the taskbar (Cortana-era builds put it inside Start).
2. **Search (DOC/FIELD):** results span apps, files, settings and
   the web. Ranking is opaque and changes with indexing state;
   a well-documented failure mode is the first three letters of
   an app matching while four letters do not, because the search
   indexes the whole profile instead of the Start menu folders.
   Results move between keystrokes as more sources report.
3. **Categories (DOC):** tile groups are user-made; the app list
   is alphabetical with letter jump headers. No system categories.
4. **Favorites/recents (DOC):** pinned tiles/apps are explicit and
   stable; recents live in per-app Jump Lists, not in Start.
5. **Icons/text (DOC):** tiles are large icon-plus-label blocks
   (small/medium/wide/live). Density is low: a tile column holds
   far fewer apps than a Win7 list. Live tiles add motion and
   text that changes on its own.
6. **Steps:** K ≈ open (or Win key + type) + Enter = 2–3 when
   search behaves. B ≈ open + scan/letter-jump ≈ 2–4. S = open +
   Power + Shut Down = 3.
7. **Power (DOC):** Power button opens a small flyout (Sleep,
   Shut Down, Restart). Three choices, same size, no confirm by
   default. The extra step from Win7's arrow is deliberate
   friction, but the three destructive peers sit side by side.
8. **Discovery (FIELD):** tiles show what exists without typing,
   but wide live tiles waste the space that would show more
   apps. Newcomers must learn tile groups and the separate
   search box; web results mixed with apps confuse the task
   "open my program".
9. **Old machines (FIELD):** the most-cited cost. Windows Search
   indexing plus a web-aware SearchUI caused repeated reports of
   CPU spikes and menus that open but never answer; Microsoft
   shipped server-side fixes for broken Start search more than
   once. On modest hardware the failure felt like "Start is
   broken", not "search is slow".
10. **Complaints (FIELD, strong):** the canonical redesign-backlash
    case. Windows 8's full-screen Start screen was judged a
    usability failure in NNGroup testing and reporting —
    hidden features, low density, users slower than on Win7
    (STUDY via Nielsen Norman Group, 2012, reported widely).
    Win10 restored a menu but kept tiles and mixed web results;
    Win11 then split Pinned from All Apps and pushed a
    "Recommended" feed, drawing years of complaints until
    Microsoft reconsolidated Pinned + Recommended + All Apps
    into one scrollable surface with category/grid/list views
    (2025). Lesson: users will spend years asking for the old
    density and one-surface list back.

Sources: Microsoft Answers thread on Win7-vs-Win10 search
([microsoft.com](https://learn.microsoft.com/en-us/answers/questions/16fc4b37-04e7-43f8-b813-8dfd24567846/how-could-i-get-w10-search-like-w7-used-to?forum=windows-all&referrer=answers));
BleepingComputer on server-side Start search fixes
([bleepingcomputer.com](https://www.bleepingcomputer.com/news/microsoft/microsoft-rolls-out-fix-for-broken-windows-start-menu-search/));
NNGroup Windows 8 findings via Computerworld/TechCrunch
([computerworld.com](https://www.computerworld.com/article/1488168/interface-design-guru-windows-8-is-weak-on-tablets-terrible-for-pcs.html));
Windows 11 Start redesign coverage
([xda-developers.com](https://www.xda-developers.com/microsoft-is-finally-updating-the-start-menu-for-the-better/),
[howtogeek.com](https://www.howtogeek.com/windows-is-testing-major-improvements-to-the-start-menu/)).

### 4.3 Windows: what the three generations agree on

Stable pinned places plus labelled text plus a search box that
filters the same list is the Win7 shape. Every departure from it
(Win8 full-screen tiles, Win10 web-mixed search, Win11 split
lists) produced FIELD complaints measured in years, and each
later version walked back toward Win7. That is the strongest
field evidence in this report that density and stability beat
visual novelty for a launcher.

### 4.4 macOS Spotlight

1. **Before typing (DOC):** a centred search field; before typing
   it shows Siri Suggestions / recently used items on iOS-style
   surfaces and top hits on the Mac. Tahoe (macOS 26) folds an
   "Apps" view into Spotlight: category chips (Utilities,
   Productivity, …) above an alphabetical app list, with Grid or
   List toggle. (DOC via Apple guides and Tahoe coverage)
2. **Search (DOC/FIELD):** ranks across apps, files, mail,
   settings, web and local knowledge. Ranking is learned and
   opaque; results visibly reshuffle as the query lengthens and
   as sources report. Users can disable result categories in
   Settings, which is an admission that mixed-source ranking
   hurts the simple "open X" task.
3. **Categories (DOC):** Spotlight itself is one list with
   section heads. The Tahoe Apps view adds fixed system
   categories and removes user folders entirely (see 4.5).
4. **Favorites/recents (DOC):** no user-pinned favorites in the
   results list; "favorites" live in the Dock instead. Recents
   are predicted, not listed as history.
5. **Icons/text (DOC):** one column, 32px-ish icons with title
   and a subtitle naming the kind (Application, PDF document…).
   Dense enough to scan; the subtitle does real work.
6. **Steps:** K ≈ Cmd+Space + type name + Enter = 3 when the top
   hit is right; +1–2 arrows when it is not. B (browse all apps)
   in Tahoe: open Apps view + scroll categories ≈ 3–4. S: not in
   Spotlight; Apple menu → Shut Down → confirm = 3.
7. **Power (DOC):** deliberately outside Spotlight. Shutdown
   from the Apple menu still asks to confirm when documents are
   unsaved. Keeping irreversible actions out of the fast launcher
   is the accident prevention.
8. **Discovery (FIELD):** weak for newcomers who do not know
   names. Spotlight assumes you can type what you want. Tahoe's
   Apps view is Apple's fix: a browsable list exists, but it is
   a window you must open, not something you see before typing
   in classic Spotlight.
9. **Old machines (DOC/FIELD):** Spotlight depends on the mds
   indexer. When indexing is busy or the index is thin, search
   feels broken — a common support theme, and the reason
   "rebuild the index" is standard advice. The UI itself is cheap;
   the index is the cost, paid in the background.
10. **Complaints (FIELD):** long-running: top hit is an ad, a web
    page or a file when you wanted the app; settings toggles for
    result categories changing after updates; and in 2026 beta
    reporting, Siri AI answers burying local results behind
    extra taps — the same pattern as Win10's web-mixed search,
    twelve years later. Mark the newest Siri reports as beta
    FIELD, not settled fact.

Sources: Tahoe Launchpad replacement coverage
([macworld.com](https://www.macworld.com/article/2830963/macos-tahoe-apps-replaces-launchpad.html),
[macrumors.com](https://www.macrumors.com/2025/06/09/macos-tahoe-launchpad-app-library/));
Spotlight category controls via Apple Support summaries;
Siri-buries-Spotlight beta reporting
([thevirtualgazette.com](https://thevirtualgazette.com/apples-new-siri-buries-spotlight-search-behind-multiple-taps-reviewer-finds/)).

### 4.5 macOS Launchpad (2011–2025) and its Tahoe replacement

1. **Before typing (DOC):** everything. A full-screen grid of
   all apps on pages the user organised into folders. No typing
   needed or wanted.
2. **Search (DOC):** a search field at the top filters the grid;
   unmatched apps fade rather than reflow. Positions do not move
   while searching — the grid stays where memory put it.
3. **Categories (DOC):** yours. Folders and pages, named by the
   user, ordered by dragging. The only launcher here with fully
   user-owned organisation.
4. **Favorites/recents (DOC):** favourites are placement: keep
   it on page one. No automatic recents strip.
5. **Icons/text (DOC):** large icons, label under each, roughly
   35 per page. Very low density, very high recognisability.
   Page dots show how much there is.
6. **Steps:** K ≈ open + start typing + Enter ≈ 3 (search field
   focuses automatically). B ≈ open + (page-dot or swipe) +
   click ≈ 3. S: outside (Apple menu) = 3.
7. **Power (DOC):** none. Launchpad only launches.
8. **Discovery (FIELD):** excellent for seeing the whole machine;
   poor for scale. With 200 apps, pages become a filing system
   the user must maintain.
9. **Old machines (INFERENCE):** a static grid from installed-app
   metadata; cheap to render, no index needed beyond the app
   list. The expensive part was never Launchpad itself.
10. **Complaints (FIELD, decisive):** Tahoe removed Launchpad
    and replaced it with the Spotlight Apps view: fixed Apple
    categories, no folders, no custom pages, window size not
    remembered. The backlash is documented at length — "the
    replacement works better as a search tool than as a
    launcher", muscle-memory layouts destroyed, third-party
    replacements sold within weeks. Whether or not Apple is
    right that search beats grids, removing user-owned spatial
    organisation is the single most resented launcher change
    in this survey. Go should not repeat it.

Sources: MacObserver and Macworld on the removal and reaction
([macobserver.com](https://www.macobserver.com/news/launchpad-is-gone-in-macos-26-and-users-hate-the-replacement/),
[macworld.com](https://www.macworld.com/article/2830963/macos-tahoe-apps-replaces-launchpad.html));
category/folder comparison tables
([cleanmymac.com](https://cleanmymac.com/blog/macos-tahoe-launchpad)).

### 4.6 Raycast (macOS/Windows; the model Vicinae copies)

1. **Before typing (DOC):** Favorites first, then Suggestions,
   then most recently used commands (manual, via secondary
   guides summarising it). The empty state is curated, not blank.
2. **Search (DOC):** published ranking priority, highest first:
   exact alias match, alias prefix match, title fuzzy score,
   subtitle/keyword matches, frecency (frequency + recency).
   Picking a lower result for a query teaches it to rank higher
   for that query. Ranking can be reset per item. Results move,
   but the movement is per-query learning, not global reshuffle.
3. **Categories (DOC):** none in Root Search — one list. Commands
   belong to extensions; the Action Panel (Cmd/Ctrl+K) lists
   secondary actions for the selected row by name.
4. **Favorites/recents (DOC):** explicit Favorites (⌘F) pinned at
   top before typing; aliases give short typed triggers; hotkeys
   launch without opening Root Search at all.
5. **Icons/text (DOC):** compact rows, icon + title + subtitle
   hint + trailing shortcut hints. Dense, keyboard-legible.
6. **Steps:** K ≈ hotkey + type alias/name + Enter = 2–3, or 1
   with a hotkey. B: favorites visible at ±0 typing; otherwise
   search is the browse path ≈ 3. S: via System Commands =
   hotkey + type + Enter ≈ 3.
7. **Power (DOC):** system commands are ordinary commands; no
   special confirmation beyond the OS's own. Accident prevention
   is separation by typing the full word, not a dialog.
8. **Discovery (FIELD/OPINION):** the empty-state favorites help
   once set up; setup itself (aliases, favorites, extensions)
   is the learning curve most tutorials dwell on. Newcomers get
   suggestions, which is better than a blank box.
9. **Old machines (INFERENCE):** resident app with an index of
   apps, files and extension data; fast because it is warm, but
   it is a permanent resident process with sync/AI options. The
   cost is RAM and idle CPU, not open-time latency.
10. **Complaints (FIELD):** ranking surprises ("why is X above
    Y now") are the standard cost of frecency; feature breadth
    (AI, cloud sync, store) draws privacy and price complaints.
    The core search interaction itself is rarely the complaint.

Sources: [Raycast Manual — Search Bar](https://manual.raycast.com/search-bar),
[Action Panel](https://manual.raycast.com/action-panel),
[Aliases and hotkeys](https://manual.raycast.com/command-aliases-and-hotkeys);
existing Tamlinux note [raycast.md](raycast.md).

### 4.7 Alfred (macOS)

1. **Before typing (DOC):** default results ordered by learned
   usage — the list is never blank in practice.
2. **Search (DOC):** a 4-week rolling usage fingerprint orders
   default results; plus **keyword latching**: the exact phrase
   you typed is latched to the result you picked, so "c" can
   mean Calculator even if Calendar is used 10× more overall.
   Latching can be disabled; knowledge can be cleared. This is
   the best-documented ranking design in the survey: learned,
   but anchored to what you typed, with an off switch.
3. **Categories (DOC):** one list; organisation happens through
   keywords, hotkeys, file filters and workflows instead of
   folders. The File Buffer collects multiple files with ⌥+↵
   before acting — a genuinely distinct interaction.
4. **Favorites/recents (DOC):** no pinned favorites row;
   frecency does the job. Recent files surface via "Last Used"
   metadata when Alfred has no knowledge yet.
5. **Icons/text (DOC):** compact icon+title+subtitle rows,
   themes change density. Subtitle carries the action ("Open
   …", file path), which teaches the vocabulary.
6. **Steps:** K ≈ hotkey + type + Enter = 3, often 2 once latched.
   B: default results ≈ 2–3. S: type a system keyword
   (`shutdown`, `logout`) + Enter ≈ 3.
7. **Power (DOC):** built-in keywords run system actions; they
   are typed words, not menu rows, so a stray click cannot fire
   them. OS dialogs still guard unsaved work.
8. **Discovery (INFERENCE):** subtitle hints and the usage graph
   in Preferences teach latching; newcomers benefit from default
   results immediately but may not know ranking is learnable
   until they read the docs.
9. **Old machines (DOC):** deliberately light; relies on the
   macOS metadata index for files rather than indexing alone.
   The known failure is inherited: a stale macOS index gives
   stale "recent" ordering until rebuilt.
10. **Complaints (FIELD):** older and rarer than Spotlight's,
    mostly "Alfred ranked the wrong thing until I picked the
    right one twice" — which is latching working as designed
    but feeling wrong the first time.

Sources: [Alfred — Understanding Result Ordering](https://www.alfredapp.com/help/kb/understanding-result-ordering/),
[File Search](https://www.alfredapp.com/help/features/file-search/).

### 4.8 GNOME (Activities overview + app grid)

1. **Before typing (DOC):** the overview shows open windows,
   the dash (favorites + running apps, separated since GNOME 40)
   and a search field already focused. Typing anywhere starts
   search. The app grid is a second view (nine-dot button).
2. **Search (DOC):** instant, across apps, files, settings and
   search providers (weather, calculator, web…). Results are
   grouped by provider; the top app result is pre-selected so
   Enter launches it.
3. **Categories (DOC):** the app grid is one alphabetical grid
   (user can drag to custom positions/folders in recent
   versions). No system categories. Folders are optional and
   user-made.
4. **Favorites/recents (DOC):** dash favorites are explicit and
   stable. The old "Frequent" app grid — automatic, usage-based
   — was **removed** (see 10).
5. **Icons/text (DOC):** very large icons, labels under icons in
   the grid; search rows are icon + name + provider tag. Lowest
   density of any launcher here in grid view.
6. **Steps:** K ≈ Super + type + Enter = 3. B ≈ Super, Super
   again/click grid button, navigate grid ≈ 3–5. S: outside the
   overview — system menu (top-right) → Suspend/Shut Down = 3 in
   the shell menu, not in Activities.
7. **Power (DOC):** power lives in the persistent top-bar system
   menu, deliberately separate from search. Suspend is one click
   there with no confirm; shutdown asks when apps are running.
8. **Discovery (FIELD):** split verdict. The dash and window
   overview are discoverable; the app grid button (nine dots) is
   a known newcomer stumbling block — help pages still spell
   out "click the grid button" years later.
9. **Old machines (INFERENCE):** GNOME Shell is a resident
   JS/Clutter compositor shell; search providers run in-process.
   It is the heaviest shell in this survey on modest hardware,
   and overview-open latency shows it first.
10. **Complaints (STUDY-adjacent FIELD, decisive):** GNOME
    removed the Frequent grid with reasons stated in the issue
    tracker: useless on fresh installs, 24 slots mostly filled
    by one-off apps, and — verbatim — "the position of items in
    the grid are always changing". A desktop vendor deleting its
    own recency grid over moving positions is the strongest
    direct evidence available that auto-reordering browse lists
    fail, even when the same idea works inside typed search.

Sources: [GNOME Help — Start applications](https://help.gnome.org/gnome-help/shell-apps-open.html);
[GNOME Shell issue 1425 — Remove the "Frequent" tab](https://gitlab.gnome.org/GNOME/gnome-shell/-/issues/1425).

### 4.9 KDE Plasma: Kickoff and KRunner

Kickoff (the panel menu) and KRunner (Alt+Space / Meta+Space
style overlay) are two surfaces over one model; Plasma 6.5 added
fuzzy matching to KRunner app search (DOC via release coverage).

1. **Before typing — Kickoff (DOC):** a Favorites grid (browser,
   file manager, settings, user favorites) is the first thing
   shown (Plasma 5.21 rewrite; still the Plasma 6 shape). Tabs
   or sidebar entries: Favorites, Applications (categorized),
   Computer/Places, Recently Used, Leave.
   **KRunner (DOC):** a blank box; nothing shows until you type.
2. **Search (DOC):** Kickoff filters in place and pre-selects the
   top result so Enter works immediately (documented KDE
   usability-week change). KRunner ranks apps, files, windows,
   settings and runner plugins (calculator, web, …) by match
   quality; recent Plasma work added fuzzy matching so partial
   or misspelled names still hit.
3. **Categories (DOC):** Kickoff Applications is a category tree
   beside the favorites pane — two-pane Win7/Cinnamon shape.
   KRunner has no categories: one ranked list.
4. **Favorites/recents (DOC):** Kickoff favorites are explicit
   (right-click → Add to Favorites) and stable; Recently Used is
   a separate tab, so recency never disturbs the favorites grid.
   KRunner learns usage weakly through its runners.
5. **Icons/text (DOC):** Kickoff grid/list toggle, icon + label;
   descriptions available. KRunner rows are dense icon+title.
6. **Steps:** Kickoff K ≈ open + click favorite = 2; search K ≈
   open + type + Enter = 3. B ≈ open + category click + app = 3.
   KRunner K ≈ 3. S (Kickoff Leave) ≈ open + Leave + choice = 3.
7. **Power (DOC):** Kickoff's Leave button opens a session dialog
   (Suspend, Hibernate if available, Reboot, Shut Down, Log Out)
   with per-action options — the power actions are grouped in
   one labelled place, away from app rows, and the dialog is a
   deliberate extra step. KRunner has no power actions.
8. **Discovery (DOC/INFERENCE):** Kickoff is the discovery
   surface (visible favorites + categories + places in words).
   KRunner assumes you know the name. KDE ships both because
   neither alone serves both users.
9. **Old machines (INFERENCE):** Plasma's shell is C++/Qt with
   the model in the panel widget; Kickoff opens from cached
   desktop-entry data. KRunner plugins can be the slow part if
   a runner scans the filesystem, but app search itself is cheap.
10. **Complaints (FIELD):** Kickoff rewrites (5.21, Plasma 6)
    drew the usual "where did my menu go" reaction, then settled
    because the two-pane shape matched Win7 expectations.
    KRunner complaints centre on plugin results crowding out
    apps — the same mixed-source problem as Spotlight/Win10.

Sources: KDE docs and release coverage (Plasma 5.21 Kickoff
rewrite; Plasma 6.5 fuzzy KRunner via
[9to5linux.com](https://9to5linux.com/kde-plasma-6-5-desktop-environment-officially-released-this-is-whats-new));
[Plasma panel handbook](https://docs.kde.org/stable_kf6/en/plasma-desktop/plasma-desktop/panel.html).

### 4.10 COSMIC (Pop!_OS / System76)

1. **Before typing (DOC):** the Launcher (Super) opens a search
   box with recent apps/windows ready to rank; before typing it
   is close to empty. The separate App Library (Super+A) shows
   the full grid.
2. **Search (DOC):** one box ranks apps, open windows and files
   together. Prefixes scope it: `/` or `~/` browse paths, `find`
   searches files, `t:` runs terminal commands, `?` documents
   the rest (web/GitHub search, calculator). Every result shows
   a Ctrl+Number hint, so Enter is not the only fast path.
3. **Categories (DOC):** App Library organizes by category
   buttons (System, Utilities, Office…) under a search bar;
   alphabetical within. The Launcher itself has no categories.
4. **Favorites/recents (DOC):** recents rank in the Launcher;
   the dock holds favorites persistently (outside the launcher).
   No pinned row inside the Launcher.
5. **Icons/text (DOC):** Launcher rows are icon+name+hint;
   App Library is large icons with labels, bottom category bar.
6. **Steps:** K ≈ Super + type + Enter (or Ctrl+N) = 3. B via App
   Library ≈ Super+A + scan/category ≈ 3. S: panel/applications
   menu, outside the Launcher ≈ 3.
7. **Power (DOC):** outside the launcher, in the panel menu —
   same separation as GNOME/macOS. No confirm inside COSMIC
   itself beyond the session action.
8. **Discovery (DOC):** `?` inside the launcher is a small,
   copyable idea: the search box documents itself on demand.
   Category buttons in App Library make browsing name-free.
9. **Old machines (INFERENCE):** Rust/Wayland shell (cosmic-comp,
   cosmic-launcher); no Electron. Lighter than GNOME Shell,
   heavier than fuzzel, with cost in the resident compositor
   rather than the launcher process.
10. **Complaints (FIELD):** pre-1.0 polish complaints (ranking
    quirks fixed across Epoch releases — case sensitivity,
    keyword relevance) rather than design backlash. The
    Super-key habit itself is praised in reviews.

Sources: [System76 — Keyboard shortcuts](https://system76.com/support/pop-cosmic-keyboard-shortcuts),
[Pop!_OS Basics](https://system76.com/support/pop-basics);
release-fix coverage for launcher ranking
([vmorecloud.com](https://vmorecloud.com/cosmic-desktop-1-11-touchpad-gpu-fixes/)).

### 4.11 ChromeOS Launcher

1. **Before typing (DOC):** recent apps row under the search box,
   then "All apps" continues below. The last-used apps are the
   empty state; nothing needs typing for the common five.
2. **Search (DOC):** keyword search over apps (including Android
   and web shortcuts), files and settings; selecting from search
   works like the recents row. Ranking is mild and mostly
   recency-flavoured; positions in All apps are alphabetical
   and stable.
3. **Categories (DOC):** All apps is a scrollable grid with
   category folders (some system-made, user folders by dragging
   one icon onto another). Left-rail categories existed in older
   versions; current help describes recents + All apps scroll.
4. **Favorites/recents (DOC):** recents are automatic and first;
   favorites are Shelf pins — a persistent slot outside the
   Launcher launches or switches, like a dock pin.
5. **Icons/text (DOC):** icon grid with labels underneath in
   All apps; recents are icon rows. Touch-sized targets.
6. **Steps:** K ≈ Launcher key + type + Enter/click = 3. B ≈
   Launcher + scroll/click folder ≈ 3. S: outside — status area
   → power → Shut down = 3.
7. **Power (DOC):** the status area (system tray equivalent)
   owns power, sign-out and settings. The Launcher never shuts
   anything down.
8. **Discovery (DOC/INFERENCE):** the strongest newcomer story
   for non-typists after Kickoff/Win7: recents + a visible
   everything-grid, with pins teaching themselves ("Pin to
   Shelf" in the context menu).
9. **Old machines (DOC):** ChromeOS is engineered for cheap
   hardware; the launcher is a browser-process surface with an
   app list from installed entries. Cost is the OS baseline,
   not the menu.
10. **Complaints (FIELD):** minor and persistent — All-apps
    scrolling on large libraries, Android/web app clutter in
    the same grid as native apps. No redesign backlash; the
    Launcher has been boring in the good way for years.

Sources: [Chromebook Help — Find & organize apps](https://support.google.com/chromebook/answer/6206362),
[Shelf and pins](https://support.google.com/chromebook/answer/3113576).

### 4.12 Cinnamon Menu (Linux Mint)

1. **Before typing (DOC):** left sidebar shows user name/places,
   Favorites (Calculator, Calendar, Text Editor, Software
   Manager, Settings by default, user-editable), and session
   buttons at the very bottom. Centre shows the selected
   category's apps. Search field has focus on open.
2. **Search (DOC):** typing filters apps instantly; the box also
   finds settings, recent files, bookmarks and can offer to
   install a matching package. Results replace the centre list
   in place; sidebar and categories stay visible.
3. **Categories (DOC):** two-pane classic: category list left of
   the app list (sidebar holds Favorites/Places), apps centre.
   Recent Applications is an optional category. Layout is
   configurable (search top/bottom, buttons sidebar or by
   search) but the shape is stable by default.
4. **Favorites/recents (DOC):** Favorites column is explicit
   (right-click → Add to Favorites; drag to reorder/remove) and
   never reordered by the system. Recents optional, separate.
5. **Icons/text (DOC):** icon + label + optional description in
   the centre list; sidebar entries icon + label. Dense enough
   for a dozen favorites plus a full category on one screen.
6. **Steps:** K ≈ Super/Alt+F1 + type + Enter = 3, or click a
   favorite = 2. B ≈ open + category click + app click = 3.
   S ≈ open + bottom-left power button = 2 (then OS/session
   handling).
7. **Power (DOC):** Lock/Log out/Shut down buttons pinned at the
   bottom of the sidebar, separated from app rows, with a
   lock-screen/logout flow handled by the session. Power is
   visible before typing but spatially apart from apps.
8. **Discovery (DOC/INFERENCE):** excellent. It is Win7's shape
   with Mint's labels: everything typed out, favorites visible,
   search explained by being focused. The audience that finds
   GNOME's grid button opaque finds this obvious.
9. **Old machines (DOC/INFERENCE):** Cinnamon is a Metacity-lineage
   shell (Muffin + JS extensions); the menu is an applet over
   cached menu data. Lighter than GNOME Shell, not minimal —
   the menu itself is not the bottleneck on old hardware.
10. **Complaints (FIELD):** remarkably few about the menu shape;
    complaints target layout customisation churn (search/buttons
    moving between versions is now a user option precisely
    because defaults changing annoyed people). The stability of
    the two-pane default is the lesson.

Sources: DeepWiki Cinnamon Menu applet overview
([deepwiki.com](https://deepwiki.com/linuxmint/cinnamon/3.1-menu-applet));
Mint forum configuration threads on favorites/recents/search
([forums.linuxmint.com](https://forums.linuxmint.com/viewtopic.php?p=2137475&sid=76c3caa1ff7526de367f5f6cee6ccf79)).

### 4.13 rofi

1. **Before typing (DOC):** the full list (drun = desktop apps,
   run = PATH commands, window, ssh, combi merges modes). rofi
   opens already populated; typing filters. History-based
   ordering, if enabled, puts last-25 choices on top.
2. **Search (DOC):** tokenised (words any order), case-insensitive
   option, fuzzy/regex/glob/prefix matching. Sorting is fzf-like
   or Levenshtein, both switchable, and sorting can be disabled
   entirely (-no-sort) — the user chooses whether results move.
3. **Categories (DOC):** none built in. Scripts/plugins provide
   modes that feel like categories; Combi merges them into one
   list. Categories are the user's script's job.
4. **Favorites/recents (DOC):** drun has a favorites list with
   frequently used programs sorted on top, plus optional
   history ordering. Both can be turned off.
5. **Icons/text (DOC):** themeable grid or list; icons optional
   and theme-controlled. Default density is high (many rows).
6. **Steps:** K ≈ hotkey + type + Enter = 3. B ≈ hotkey + arrows/
   scroll ≈ 3–6 depending on list length. S: no built-in power;
   whatever script/mode the user wired.
7. **Power (DOC):** rofi itself has none. Sessions menus are
   scripts calling rofi as a frontend. Accident prevention is
   entirely the script author's choice (commonly a confirm via
   a second rofi prompt).
8. **Discovery (DOC/FIELD):** poor for newcomers out of the box:
   keyboard-first, theme/config-file driven, wiki unmaintained
   (README says so). Powerful once configured; opaque before.
9. **Old machines (DOC/INFERENCE):** C with Cairo/Pango; runs on
   demand (or as server), scans desktop files at start. One of
   the cheapest real launchers here. Icon rendering is the main
   variable cost and is theme-controlled.
10. **Complaints (FIELD):** configuration complexity and Wayland
    mode gaps historically; sorting surprises when history is
    on. The "results jumped" complaint is answered in the docs
    by turning sorting/history off — user-controlled instability.

Sources: [rofi README](https://raw.githubusercontent.com/davatorium/rofi/master/README.md),
[rofi(1) man page](https://manpages.debian.org/buster/rofi/rofi.1.en.html).

### 4.14 fuzzel

1. **Before typing (DOC):** the application list immediately,
   most commonly launched first when the cache is used. "No
   applications found" is the empty state, not a blank box.
2. **Search (DOC):** match modes exact/fzf/fuzzy (Levenshtein),
   with minimum-length and length-discrepancy guards so very
   short queries do not fuzzy-match everything. Sorting uses
   launch count and match quality, and `-no-sort` disables all
   comparisons. Config file fuzzel.ini controls fields matched
   (name, generic name, keywords, comment…).
3. **Categories (DOC):** none. One list; dmenu mode takes lines
   from stdin for script-built menus.
4. **Favorites/recents (DOC):** the cache file records launch
   counts to sort frequent apps top. No explicit favorites pin.
   Deleting the cache resets ordering — documented, simple.
5. **Icons/text (DOC):** PNG/SVG icons from the icon theme can
   be enabled (`yes` by default in fuzzel.ini); list layout,
   configurable lines. Small, dense, terminal-adjacent.
6. **Steps:** K ≈ hotkey + type + Enter = 3 (often 2 with cache
   ordering). B ≈ hotkey + arrows = 3+. S: none built in;
   fuzzel is a picker, scripts add power rows if wanted.
7. **Power (DOC):** none. Same script-author responsibility as
   rofi, with less built-in prompt machinery.
8. **Discovery (DOC):** aimed at keyboard users who know names.
   The full list on open helps ("what do I have?") more than an
   empty box would; there is no category help.
9. **Old machines (DOC/INFERENCE):** C/Wayland-native, inspired
   by rofi/dmenu, ~1k stars small codebase. Designed to be
   fast and small; cache file avoids rescanning history.
   Probably the cheapest launcher in this survey per launch.
10. **Complaints (FIELD):** sparse users, feature requests
    rather than backlash: fuzzy false positives on short
    queries (hence the length guards), no built-in modes beyond
    apps/dmenu.

Sources: [fuzzel project](https://codeberg.org/dnkl/fuzzel),
[fuzzel(1)](https://man.archlinux.org/man/fuzzel.1.en),
[fuzzel.ini(5)](https://man.archlinux.org/man/fuzzel.ini.5).

### 4.15 Walker (+ Elephant)

1. **Before typing (DOC):** desktop applications from the
   Elephant `desktopapplications` provider; Walker is a GTK4
   frontend, Elephant is the background service supplying data.
   Opens fast when run as a service ("Keep Walker running as a
   service so it opens instantly" — project docs).
2. **Search (DOC):** fuzzy matching with configurable ordering.
   Prefixes switch provider: `=` calculator, `/` files, `:`
   clipboard, `.` symbols, `;` provider list, plus web search,
   windows, bookmarks, packages (install/delete on Arch),
   snippets, todo, Bluetooth/audio controls. Ordering is
   configurable; providers can be included/excluded.
3. **Categories (DOC):** providers are the categories, switched
   by prefix or excluded. Custom menus are built through
   Elephant integrations and displayed by Walker.
4. **Favorites/recents (DOC):** ordering by use is configurable
   per provider; bookmarks are explicit items with categories.
   No single pinned-favorites row inside the default view.
5. **Icons/text (DOC):** GTK4 list with icons; themes control
   density. Rows carry provider subtitles (path, action hint).
6. **Steps:** K ≈ hotkey + type + Enter = 3. B ≈ hotkey + prefix
   for provider, then scan ≈ 3–4. S: via provider/script rows
   if configured; no built-in power item in the default set.
7. **Power (INFERENCE from DOC):** none built in; a Walker menu
   can offer power actions like any script menu. Separation is
   by provider, not by friction.
8. **Discovery (FIELD):** prefix system is powerful and must be
   learned (`;` lists providers — the escape hatch). Omarchy's
   adoption made it the default Hyprland launcher for many
   users, which normalised the prefix habit.
9. **Old machines (INFERENCE):** two processes (Walker +
   Elephant service) and GTK4. Instant-open when warm, but a
   permanent service + GTK stack costs more idle RAM than
   fuzzel/rofi on-demand. The split buys instant data.
10. **Complaints (FIELD):** complexity complaints (two binaries,
    provider quirks), and the usual fuzzy-ranking surprises.
    No redesign backlash — Walker is young and opt-in.

Sources: [Walker README](https://raw.githubusercontent.com/abenz1267/walker/master/README.md),
[Walker on GitHub](https://github.com/abenz1267/walker).

### 4.16 Vicinae (open Raycast model, Linux-first)

1. **Before typing (DOC):** root search with items and
   favorites as configured; Raycast-compatible views. Like
   Raycast, the empty state is populated, not blank.
2. **Search (DOC):** app search with keyboard-driven incremental
   matching; file search module with full-text indexing can
   feed root search directly. Ranking follows the Raycast
   model (aliases, favorites, usage) as reimplemented —
   exact internals are the project's docs, not Raycast's.
3. **Categories (DOC):** root list plus per-module views
   (clipboard, emoji, fonts, window switcher, calculator,
   browser tabs, snippets). Extensions add views; script
   commands and dmenu-style menus are supported.
4. **Favorites/recents (DOC):** Raycast-style favorites exist
   in the model; clipboard history is a first-class recent
   list with its own view.
5. **Icons/text (DOC):** C++/Qt with QML UI (project knowledge
   sources differ on Widgets vs QML across versions; the
   README presents a Raycast-like list UI). Dense rows,
   shortcut hints.
6. **Steps:** K ≈ hotkey + type + Enter = 3 (1 with hotkey).
   B ≈ module view ≈ 3. S: power-management controls are a
   built-in module (listed in project summaries) ≈ 3.
7. **Power (DOC/INFERENCE):** built-in modules include volume
   and power-management controls, so shutdown can be a typed
   row. No special confirm beyond the OS/session layer.
8. **Discovery (DOC):** modules are discoverable from root
   search by typing their names; extension store lowers setup
   cost. Newcomer path is "type words", same caveat as Raycast.
9. **Old machines (INFERENCE):** native C++/Qt, no Electron —
   deliberately fast, resident service for indexing/clipboard.
   Heavier than fuzzel, lighter than an Electron launcher;
   file indexing is the background cost, toggleable in spirit
   (module-based).
10. **Complaints (FIELD):** young project; complaints are
    compatibility (wlroots-first, extension API partial) and
    polish, not interaction backlash. The Raycast interaction
    model itself travels well.

Sources: [Vicinae README](https://raw.githubusercontent.com/vicinaehq/vicinae/main/README.md),
[LinuxLinks — Vicinae](https://www.linuxlinks.com/vicinae-native-launcher-desktop/).

## 5. What the evidence actually says

### 5.1 Study evidence (controlled)

- **Static beats adaptive.** Findlater & McGrenere (CHI 2004,
  27 participants) compared static, adaptive (system-reordered)
  and adaptable (user-reordered) menus: static was significantly
  faster than adaptive; user-controlled reordering was preferred
  and, under some conditions, faster than adaptive. ([ACM](https://dl.acm.org/doi/pdf/10.1145/985692.985704),
  [UBC PDF](http://www.cs.ubc.ca/labs/edapt/papers/findlater2004.pdf))
- **Spatial stability pays experts.** Scarr, Cockburn, Gutwin &
  Bunt (CHI 2012) found a flat, spatially stable command layout
  (CommandMaps) significantly faster than menus/Ribbon for
  experienced users. Position memory is a real performance
  resource; breaking it spends that resource. (Summarised in
  [hci-nerdz](https://hci-nerdz.github.io/blog/when-the-same-menu-means-two-things/))
- **Split menus are the studied compromise.** Sears &
  Shneiderman's split-menu idea — a few frequent items promoted
  in a stable block, the rest left in stable order — keeps most
  of the speed of adaptivity without moving everything.
  (Cited in the same HCI summaries; treat as STUDY-derived
  design guidance, not a launcher test.)
- **Wholesale redesign hurts everyone.** NNGroup's Windows 8
  testing (2012) found hidden features, low density and dual
  environments slowed novices and experts alike. It tested
  Windows 8, not launchers in general, but Start was its centre.
- **No study here times rofi vs fuzzel vs Walker.** Claims about
  those tools' speed are DOC (design intent) plus INFERENCE
  (process model), not measurements. Anyone quoting "fuzzel is
  faster" without numbers is expressing opinion.

### 5.2 Field evidence (what users did when vendors changed things)

- GNOME deleted its own Frequent grid for moving positions,
  fresh-install uselessness and one-off clutter (issue 1425).
- Apple deleted user-organised Launchpad grids in Tahoe;
  documented backlash centred on lost folders/layouts and a
  replacement better at search than launching.
- Microsoft spent 2015–2025 walking Start back toward Win7:
  tiles shrunk/optionalised, Win11's split Pinned/All Apps +
  Recommended feed reconsolidated into one scrollable surface
  with category/grid/list views in 2025.
- Windows and Spotlight search failures recur as "the indexer
  is the product": stale/thin indexes and web-mixed ranking
  produce "search is broken" reports on both platforms.
- KDE and Cinnamon, which changed least (two-pane, stable
  favorites, separate recents), produce the fewest menu-shape
  complaints in this survey. Absence of backlash is weak
  evidence, but it points the same way as the studies.

### 5.3 Opinion (labelled, mine)

- For a system menu like Go — part launcher, part settings
  tree, part power menu — stability and labelled text matter
  more than in a pure app launcher (Raycast/Alfred), because
  Go's job includes discovery and rare destructive actions,
  not only launching known apps fast.
- Learned ranking is good *inside typed search* (per-query
  latch, Alfred/Raycast) and bad *in browse lists* (GNOME
  Frequent). That split explains most apparent contradictions
  in the field reports.
- Icons help recognition at grid sizes and hurt little in
  lists, but icon-only rows would hurt Go: many Go labels
  (Setup, Trigger, Install) have no distinctive icon, and
  Tamlinux already stores icons it does not render.

## 6. Best practices distilled

1. **Never reorder the browse list.** Favorites, categories and
   the full app list keep user/data order. If recency appears,
   give it its own stable block (split-menu pattern) with a
   fixed size, below pinned items, clearly separated.
2. **Learn only per typed query.** Exact alias > alias prefix >
   title match > keywords > frecency-for-this-phrase (Raycast
   priority; Alfred latching). Ship an off switch and a reset.
3. **Show something useful before typing.** Pinned favorites
   and/or the curated route list. A blank box (KRunner) is fine
   for experts and a dead end for newcomers.
4. **One surface, filtered in place.** Search should narrow the
   list the user is looking at (Cinnamon/Kickoff) or show all
   matches with their route named (Raycast). Replacing the
   whole screen per keystroke forces reorientation.
5. **Label everything in words.** Icon + text in lists; icon +
   label-under in grids. Subtitles that name the kind ("App",
   "Setting", route path) do quiet teaching work.
6. **Keep power actions grouped, last, and findable — once.**
   A labelled power group (Kickoff Leave, Cinnamon bottom) or
   the system menu (GNOME/ChromeOS) beats duplicates. Add
   friction proportional to harm: typed full word or a second
   confirm step for Shutdown/Reboot; Suspend/Lock can be direct.
7. **Pre-select the top search hit.** Enter must always do the
   obvious thing (Kickoff/KRunner/COSMIC Ctrl+Number hints).
   Highlight matched text so "why is this here?" answers itself.
8. **Separate sources visibly.** Apps, files, web and settings
   in one ranked soup is the Win10/Spotlight failure mode.
   Group heads or a kind subtitle cost one line and save trust.
9. **Pay indexing costs in the background, never at open time.**
   Cache the app list; open instantly; degrade search scope
   rather than blocking. fuzzel's cache file and Walker's
   resident Elephant are two ends of this trade.
10. **Make the box document itself.** Placeholder text ("Type
    to search apps and actions"), COSMIC-style `?` help, and
    visible key hints (Enter opens, Esc closes) teach without
    a manual.

## 7. Mistakes to avoid (each seen in the field)

1. **Auto-reordering browse grids by frequency** — GNOME
   Frequent; positions always changing.
2. **Deleting user organisation in a redesign** — Tahoe
   Launchpad; folders/pages/muscle memory gone, backlash for years.
3. **Splitting pinned from all-apps across screens** — Win11
   (pre-2025); users could not see both, and asked for years
   to get one surface back.
4. **Web/ads/recommendations inside app results** — Win10/11
   Recommended, Spotlight Siri drift; destroys trust in the
   top hit.
5. **Large tiles / low density** — Win8/Win10 live tiles;
   showing fewer apps per screen in the name of touch.
6. **Duplicating destructive actions in two homes with
   different behaviour** — Go today (two Suspends that differ).
   Users cannot form one habit for "how do I suspend?".
7. **Deep submenu trees without cross-search** — three-level
   Go paths (Setup → Defaults → Browser) cost a click per
   level to browse and a "Go back" to escape. If depth stays,
   search must reach every leaf from the root and name its path.
8. **Icon-only or cryptic-label rows** — recognition fails for
   abstract actions (Install/Remove/Trigger). Text first.
9. **Opaque ranking with no reset** — "why is X first now?"
   with no answer (Spotlight/Win10) vs Alfred's documented
   latch + clear-knowledge. Opacity, not learning itself, is
   the complaint.
10. **Blocking open on indexing/scanning** — perceived as a
    broken menu on old hardware (Win Search/SearchUI reports).

## 8. Design directions for Go

Five directions, deliberately different. Step counts use the
section 1 convention. "Known app" = type-ahead launch;
"Deep setting" = e.g. default browser; "Shutdown" = full path.

### A. Two-pane stable menu (Win7 / Cinnamon / Kickoff evolution)

```
+------------------+--------------------------------+
| Search…          | [current section items]        |
| ★ Quick Launch   |  Browser          Terminal     |
| Apps             |  Editor           Files        |
| Learn  Trigger   |  …                             |
| Style  Setup     |                                |
| Install Remove   |                                |
| Update About     |                                |
| System  (power)  |                                |
+------------------+--------------------------------+
```

Left rail is Go's 12 routes, fixed forever, plus a pinned
Quick Launch block; right pane shows the selected route (apps
alphabetical, actions in data order). Search filters the right
pane in place; typing at root searches Quick Launch + routes
and shows route subtitles. Power only under System, bottom of
rail separated by a rule; choosing Shutdown/Reboot asks a
one-row confirm ("Shut down?  [Shut down] [Go back]"), Suspend
and Lock fire directly.

- Known app ≈ 3 (open, type, Enter). Deep setting ≈ open,
  click Setup, click Browser, click Firefox = 4 (2 with search).
  Shutdown ≈ open, System, Shutdown, confirm = 4.
- Tradeoffs: best discovery and spatial stability; familiar to
  every Win7/Cinnamon/KDE user. Costs screen width (fine on
  desktop, tight on small screens — rail can collapse to icons
  with labels on hover/expand) and keeps two-pane implementation
  work in tam-dock. No learning, no recents magic.
- Old hardware: excellent — same cached catalog, no index.

### B. Search-first with guarded learning (Raycast/Alfred-lite)

```
+--------------------------------------------------+
| Search apps and actions…                         |
| ★ Browser   ★ Terminal   ★ Editor   (pinned)     |
| ──────────────────────────────────────────────── |
| Recent (fixed block, max 5)                      |
|  Firefox  Files  …                               |
| ──────────────────────────────────────────────── |
| [rows appear as you type, ranked]                |
+--------------------------------------------------+
```

Empty state: user-pinned favorites (Go's Quick Launch actions
default-pinned, reorderable by the user, never by the system),
then a fixed-size Recent block. Typed state: one ranked list —
exact alias, alias prefix, title, keywords (incl. route path),
then per-phrase frecency latch. Enter launches top hit;
Ctrl+1…9 launch by number (COSMIC-style hints shown). A small
action list per row (Pin/Unpin, Open route, Copy action) via
Tab or a trailing key, keeping query on back-out. Power rows
appear only on typed match ("shutdown") in a separated bottom
group, and fire through the existing tam-system-* actions.
Settings toggle: "Learn from use" on/off; Reset ranking button.

- Known app ≈ 2–3 (often 2 once latched). Deep setting ≈ 3
  (type "default browser"). Shutdown ≈ 3 (type full word).
- Tradeoffs: fastest known-item path and the only direction
  that gets faster with use; per-query latch avoids GNOME's
  browse-list failure. Risks: ranking opacity (mitigated by
  published priority + reset), empty-state still needs the
  pinned set curated well, and learning state adds a file to
  manage/backup. Browse-only users live on the pinned block.
- Old hardware: good — ranking over a few hundred rows is
  trivial; no new indexer if steps stay within Go's catalog.

### C. One flat list, no submenus (fuzzel/Walker shape)

```
+--------------------------------------------------+
| > search…   ( >Apps  >Set  >Pow  prefixes )      |
|  Firefox — App                                   |
|  Files — App                                     |
|  Setup › Defaults › Browser — Setting            |
|  …every action and app, one list…                |
+--------------------------------------------------+
```

All Go actions (flattened leaf actions with full-path labels),
all apps, in one list sorted stably (actions in data order,
apps alphabetical, interleaved by section heads or one
combined alphabetical order — pick one and keep it). Prefixes
narrow: `app `, `set `, `pow `. No "Go back" exists because
there is nowhere to go back from. Optional frecency sort is a
settings toggle, off by default (fuzzel `-no-sort` lesson).

- Known app ≈ 3. Deep setting ≈ 3 (type "browser" → row named
  Setup › Defaults › Browser). Shutdown ≈ 3 (type + confirm row).
- Tradeoffs: simplest mental model ("type what you want, see
  everything"), deletes the depth problem outright, cheapest
  to implement (one list builder). Loses browsable structure:
  newcomers must type or scroll a long list; Setup without
  typing becomes scanning hundreds of rows. Section heads and
  prefix hints mitigate, not eliminate.
- Old hardware: excellent; one list, cached apps (fuzzel model).

### D. Icon grid with user-owned organisation (Launchpad done right)

```
+--------------------------------------------------+
| Search…        [All][Apps][Style][Setup]…        |
|  (⌂) (◐) …   large icons, labels beneath         |
|  Browser  Files  Editor  Calc  …                 |
| ● ○ ○  (pages you made, named by you)            |
+--------------------------------------------------+
```

Category rail (Go's 12, minus power) + icon grid with labels;
search fades non-matches in place (Launchpad behaviour) so
positions never move. Users drag to reorder and folder;
layout persists in user config. Power lives only in a corner
System button opening a small dialog (Kickoff Leave model).

- Known app ≈ 3 (open, type, Enter/click). Browse ≈ 2–3
  clicks. Shutdown ≈ 3 (System → choice → confirm).
- Tradeoffs: most recognisable and touch-friendly; the Tahoe
  lesson is honoured by making organisation user-owned and
  never auto-applied. Costs the most screen space and render
  work (icon scaling), fits Go's small menu card worst, and
  dense action sets (Setup leaves) grid poorly. Alphabetical
  fallback needed for users who never organise.
- Old hardware: weakest — icon rendering at large sizes and
  grid layout per keystroke; still small in absolute terms.

### E. Keep the hierarchy, fix search scope and power (minimal evolution)

Today's single-pane list and routes stay. Changes: (1) root
search matches *every* leaf action and app, each row subtitled
with its route ("Setup › Defaults › Browser"); matching text
highlighted; Enter on a route row still drills in, Enter on a
leaf runs it. (2) Icons rendered (data already has them),
icon+text rows, same density. (3) Power only in System (Quick
Launch keeps Lock only — or keeps power but identical actions;
pick one home); Shutdown/Reboot get a confirm row, Suspend
differs nowhere. (4) "Go back" becomes a breadcrumb
(Go › Setup › Defaults) whose parts are clickable. (5) Empty
state gains a fixed Recent block (max 5, below the 12 routes,
stable size) — split-menu compromise without ranking.

- Known app ≈ 2–3 (root search now reaches apps directly —
  today it reaches only the current route's descendants).
  Deep setting ≈ 3 (type "browser", Enter). Shutdown ≈ 3–4.
- Tradeoffs: least new machinery, preserves existing routes,
  aliases, providers and habits; fixes Go's two clearest
  defects (scoped search, duplicate power). Does not gain
  B's learned speed or C's simplicity; breadcrumb rows and
  highlights are new rendering work in tam-dock.
- Old hardware: excellent — same catalog, no new resident
  process; row rebuild per keystroke already happens.

### Comparison and a suggested order (opinion)

| Direction | Known app | Deep setting | Browse-new | Risk |
|---|---|---|---|---|
| A Two-pane | 3 | 4 (2 searched) | Best | Screen width |
| B Guarded learning | 2–3 | 3 | Good (pinned) | Ranking opacity |
| C Flat list | 3 | 3 | Weakest | Long-list scan |
| D User grid | 3 | 3 | Good | Space + render cost |
| E Minimal fix | 2–3 | 3 | Same as today | Least change |

Opinion: E first (it repairs defects every direction agrees
on: root-wide search with named routes, one power home with
confirm for shutdown, rendered icons, fixed recent block),
then B's per-query latch behind a settings toggle if trials
show typed-search misses. A is the right destination only if
Go grows into a full start-menu surface; C only if Tamlinux
decides routes should not exist; D only with evidence users
want a grid — Tahoe shows even grid-loving users abandon a
grid they cannot organise.

## 9. Sources

Vendor/project documentation (DOC): Microsoft Start/Search
support and Answers; Apple macOS Tahoe/Spotlight guides via
Apple Support summaries; [Raycast Manual](https://manual.raycast.com/search-bar);
[Alfred result ordering](https://www.alfredapp.com/help/kb/understanding-result-ordering/);
[GNOME Help](https://help.gnome.org/gnome-help/shell-apps-open.html);
[KDE Plasma handbook](https://docs.kde.org/stable_kf6/en/plasma-desktop/plasma-desktop/panel.html);
[System76 shortcuts](https://system76.com/support/pop-cosmic-keyboard-shortcuts);
[Chromebook Help](https://support.google.com/chromebook/answer/6206362);
[rofi README](https://raw.githubusercontent.com/davatorium/rofi/master/README.md)
and rofi(1); [fuzzel](https://codeberg.org/dnkl/fuzzel),
fuzzel(1), fuzzel.ini(5); [Walker README](https://raw.githubusercontent.com/abenz1267/walker/master/README.md);
[Vicinae README](https://raw.githubusercontent.com/vicinaehq/vicinae/main/README.md).

Studies and field records (STUDY/FIELD): Findlater & McGrenere
CHI 2004 ([ACM](https://dl.acm.org/doi/pdf/10.1145/985692.985704));
Scarr et al. CHI 2012 via HCI summaries
([hci-nerdz](https://hci-nerdz.github.io/blog/when-the-same-menu-means-two-things/));
NNGroup Windows 8 findings via
[Computerworld](https://www.computerworld.com/article/1488168/interface-design-guru-windows-8-is-weak-on-tablets-terrible-for-pcs.html);
[GNOME issue 1425](https://gitlab.gnome.org/GNOME/gnome-shell/-/issues/1425);
Tahoe Launchpad removal and backlash via
[MacObserver](https://www.macobserver.com/news/launchpad-is-gone-in-macos-26-and-users-hate-the-replacement/)
and [Macworld](https://www.macworld.com/article/2830963/macos-tahoe-apps-replaces-launchpad.html);
Windows 11 Start reconsolidation via
[XDA](https://www.xda-developers.com/microsoft-is-finally-updating-the-start-menu-for-the-better/)
and [How-To Geek](https://www.howtogeek.com/windows-is-testing-major-improvements-to-the-start-menu/);
Cinnamon menu capabilities via
[DeepWiki](https://deepwiki.com/linuxmint/cinnamon/3.1-menu-applet)
and Mint forums.

Tamlinux sources: tam-twig `src/desktop/menu/default.jsonc`,
`src/menu-model.c` (matching, caps), `src/main.c` (row
rendering, routes, Start rows), `plans/P08-go-menu.md`, and
prior notes in `ideas/` (windows.md, macos.md, raycast.md,
gnome-shell.md, kde-plasma.md, chromeos.md, synthesis.md).

Coverage limits: launched-and-timed comparisons were not run;
rofi/fuzzel/Walker/Vicinae behaviour is from READMEs/man pages,
not local trials; macOS 27/Siri and Windows 2026 items are
beta/rolling coverage and may change. Where sources disagreed
on versions, the newest vendor doc found was preferred and
the disagreement is noted in place.
