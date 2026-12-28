# P17 — Graphical workshops

**Status** — In progress for Tamlinux 0.9.2. The showcase and the
designs Today and Quiet are done in source, 0.4.68
([W118](../work/W118-workshop)).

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
- `src/dock-designs.h`: designs that need new dock code. Only
  `build/tam-dock-designs`, a second build of the dock, contains them.

Commands that would change the computer are replaced by one that says what
it would have run.

## The dock designs

- **Today**: the dock as it is, with the person's own layout.
- **Quiet**: Go, workspaces, clock and one status button. The button opens
  everything else.
- **Islands** (WS04): three separate rounded groups with the backdrop
  between them.
- **Named** (WS05): fewer items, each with a short word beside its icon.

## Order of work

The slices, what is done and what comes next are in one place, the [project
plan](https://github.com/greenermoose/tamlinux/blob/dev/plans/P42-workshop.md).
WS02 built the first part of this plan, and WS03 (0.4.72) finished the showcase:
Meta keys and Meta+drag act inside it, with tam-pane 0.9.20.
Islands (WS04) and Named (WS05) are ideas. They wait until Fred asks for
them, after the workshop itself works well (2026-12-27).
