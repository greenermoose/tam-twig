# B5: Package, AUR and Font are offered where there is no pacman

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** 0.4.57 and earlier
- **Fixed in:** 0.4.58
- **Reported:** 2026-12-25, found while checking menu commands
- **Found by:**

## What happens

On Alpine, Void and Gentoo, Install > Package and AUR, Install > Style >
Font, and Remove > Package do nothing useful.

## What should happen

The menu offers only what can work.

## Steps to reproduce

Open Install > Package on one of those systems.

## Cause

The commands use Arch's `pacman` and Arch's package names. The menu did not
ask whether `pacman` is there.

## Fix and verification

Each item asks for `pacman`. A condition on the Font group alone would leave
its fonts in search, so every font has it, and the empty group then hides by
itself. Tests: `tests/test_menu_packages.lua` and `tests/menu-model.c`. Not
yet checked in a build Fred runs.

Making the items work with the other package managers is in the
[roadmap](../ROADMAP.md) under Later.
