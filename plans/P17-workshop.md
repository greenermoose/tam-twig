# P17 — Graphical workshops

**Status** — In progress. The showcase is done
([W118](../work/W118-workshop)). Three dock designs wait for Fred's choice,
0.4.86 ([W134](../work/W134-three-dock-designs)).

## Goal

Show a design of the desktop, running, on one display, while
[`tam-workshop`](https://github.com/greenermoose/tam-stem/blob/dev/plans/P06-workshop.md)
in tam-stem explains and changes it from another. That plan has the whole
picture. This one has tam-twig's part.

## Parts

- `src/commands/tam-workshop-showcase`: starts a second `tam-pane` in a
  full-screen window, with a private home, sample files, sample dock data
  and its own D-Bus session. A switch reloads its settings and starts the
  dock again, so its windows stay open.
- `workshops/dock`: the first workshop, about the dock.
- `workshops/README-graphical`: what a design may hold.
- `src/designs`: designs that need new dock code, one file each.
  `src/dock-designs.h` has what they share. Only `build/tam-dock-designs`,
  a second build of the dock, contains them.

Commands that would change the computer are replaced by one that says what
it would have run.

## The dock designs

- **Today**: the dock as it is, with the person's own layout.
- **Essentials**, **Glance** and **Windows** each always show Go, the
  workspaces, the date and time, the version and one System item
  (Fred, 2026-12-28).
  - Essentials: nothing else. System opens like the Go menu.
  - Glance: weather, tides, agents, the network and the sound in words. The
    version opens the components with their release notes, and a gear at the
    end opens one page with a line for each control. Fred likes it best
    (2026-12-28, [W137](../work/W137-glance-versions)).
  - Windows: each workspace lists its windows. System opens a grid of large
    buttons.
- **Islands** (WS04): three separate rounded groups with the backdrop
  between them.
- **Named** (WS05): fewer items, each with a short word beside its icon.

## Order of work

The slices, what is done and what comes next are in one place, the [project
plan](https://github.com/greenermoose/tamlinux/blob/dev/plans/P42-workshop.md).
WS02 built the first part of this plan, and WS03 (0.4.72) finished the showcase:
Meta keys and Meta+drag act inside it, with tam-pane 0.9.20.
Fred asked for three designs on 2026-12-28 (WS11). Islands (WS04) and Named
(WS05) are ideas that wait until he asks for them.
