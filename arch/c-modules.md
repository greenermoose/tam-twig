# C modules in tam-twig

[Runtime](runtime.md) describes the user-visible behavior. The paths below
are relative to `src/`. Each C file builds independently. A component's
`*-private.h` connects its implementation files and tests. Other components
include its public header.

## Source map

The split follows the owner of each change. For example, changing the Wi-Fi
speed calculation belongs in the model, changing how often it runs belongs
in the widget, and changing its label placement belongs in the panel.

| Original file | Lines before | Where to edit now |
| --- | ---: | --- |
| main.c | 3,517 | main.c for lifecycle and configuration, dock-bar.c for output rows, dock-panels.c for input and panels, dock-menu.c for popups, dock-control.c for shell commands |
| commands/tam-macro/main.c | 2,468 | main.c for subcommands, storage.c for formats and rollback, support.c for keys, paths and process helpers, inject.c for typing and paste |
| network-widget.c | 1,985 | network-widget.c for jobs and callbacks, network-model.c for parsing and samples, network-panel.c for controls |
| tray-widget.c | 1,942 | tray-widget.c for bus and menu requests, tray-model.c for items, pixmaps and settings, tray-panel.c for the bar canvas and panel |
| keyboard-board.c | 1,418 | keyboard-layout.c for device selection, layout files and binding parsing, keyboard-board.c for requests, input and drawing |
| bluetooth-widget.c | 1,377 | bluetooth-widget.c for BlueZ and discovery, bluetooth-panel.c for commands and rows |
| go-menu.c | 1,318 | go-catalog.c for programs, actions and scoring, go-menu.c for navigation and drawing |
| audio-widget.c | 1,230 | audio-widget.c for device snapshots and polling, audio-panel.c for volume controls and actions |
| clipboard-history.c | 1,108 | clipboard-history.c for capture, storage and copying, clipboard-entry.c for display, search and URL extraction |

## Dock ownership

```mermaid
flowchart TD
    Main["main.c · output reconciliation"] --> Bars["dock-bar.c · one row per output"]
    Main --> Commands["dock-control.c · shell requests"]
    Bars -->|press or hover| Panels["dock-panels.c"]
    Commands --> Panels
    Panels --> Popup["dock-menu.c · popup or overlay"]
    Popup --> Go["go-menu.c · navigation"]
    Go --> Catalog["go-catalog.c · ranked rows"]
    Panels --> View["widget panel"]
    View -->|action| Widget["shared device state"]
    Widget -->|changed callback| Bars
```

The dock keeps up to 24 output slots and a separate desktop menu. Each
`struct dock` owns its controls, hover timers and placement. The process
tracks the open popup in `open_menu`. An applet with its own window uses
`applet_dock`. Widget state is shared across outputs. Each widget defines
one state object and its private header declares it. The keyboard board
uses `kb-private.h`.

A row has three groups of up to 32 controls. When it overflows,
`fit_items` visits removal priorities once, scanning controls backwards so
the last pin leaves first. After each removal it updates attention icons
and remeasures the row. For P priorities and C controls the selection work
is O(P × C), plus at most C + 1 fit checks. Restarting the priority scan
after every removal would repeat work. The priority list stays fixed
during a fit.

## Data and algorithm choices

- **Go.** GIO entries sort by display name ignoring ASCII case, then by
  desktop ID. The loader skips adjacent duplicates with the same name and
  command. A temporary hash table maps each exact label to its first
  retained program. Matching programs get a flag for showing the command
  basename. The table borrows its keys and values from the program array
  and goes away after loading. This takes expected linear time after the
  sort and removes a full catalog scan for every displayed row. Search
  still scans candidates and stably sorts matches by score.
- **Network.** Router and internet samples each occupy 24 doubles.
  A timeout contributes a missing value. The latency calculation uses
  the most recent five samples. Moving at most 23 doubles per insertion
  keeps the history in chronological order without ring indexing.
- **Keyboard.** The board holds up to 200 cells and 512 binds. Keeping
  the bounds explicit makes linear scans predictable. Revisit a reverse
  key index if larger boards make matching expensive.
- **Clipboard.** The default history holds 300 entries. A linear scan
  finds duplicates before insertion at the front. Eviction checks for
  remaining references before unlinking an image. Ordinary text without
  a file URI skips line splitting. URL extraction visits HTTP and HTTPS
  prefixes in text order and skips empty targets.

## Macro command

```mermaid
flowchart LR
    CLI["main.c · dispatch"] -->|load or save| Store["storage.c"]
    CLI -->|run| Inject["inject.c"]
    CLI --> Support["support.c"]
    Store --> Support
    Inject --> Support
    Store --> Files["actions or legacy files"]
    Inject --> Pane["focused window via tam-pane"]
```

The macro list owns its strings. The JSON reader limits it to 512 items.
Replacement compares the expected and current lists before committing.
File backups belong to the write operation. The injection path rechecks
the target window before fallback paste.

## Build and verification

The dock, workshop and native bus checks have separate object lists.
The workshop recompiles dock-bar, dock-panels, dock-control and bar-widgets
with `DOCK_DESIGNS`. The native bus check builds the device modules without
GLib. Widget tests for network, tray, Bluetooth, audio and the keyboard
board link the dock objects. The macro test executable shares the normal
objects except for injection, which uses a shorter timeout.

Run `make test` for the full suite. The focused catalog test covers identical
names separated by a case variant, and the clipboard test covers mixed
schemes and an empty URL. To check file lengths from the repository root,
run `git ls-files '*.c' '*.h' | xargs wc -l | sort -rn` and ignore the total.
