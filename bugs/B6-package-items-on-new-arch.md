# B6: Package and AUR cannot work on a new Arch installation

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** 0.4.58 and earlier
- **Fixed in:** 0.4.59, with `fzf` in the Arch package list of `tamlinux`
- **Reported:** 2026-12-25, found while checking menu commands
- **Found by:**

## What happens

On a new Arch installation, Install > Package and AUR, and Remove > Package,
open a window that closes again. In a terminal, `tam-pkg-install` says
`fzf: command not found`.

## What should happen

Package opens the list of packages. AUR shows only where it can work.

## Steps to reproduce

Install Tamlinux on an empty Arch drive and open Install > Package.

## Cause

The lists are shown with `fzf`, and AUR also needs `yay`. Tamlinux installed
neither.

## Fix and verification

The Arch package list has `fzf`. `yay` comes from the AUR itself, so the AUR
item shows only for someone who has installed it. Test:
`tests/test_menu_packages.lua`. The real run is in
[W108](../work/W108-arch-packages). Not yet checked in a build Fred runs.
