# B4: The time zone pickers do nothing without systemd

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** 0.4.53 and earlier
- **Fixed in:** 0.4.54
- **Reported:** 2026-12-25, from checks of Tamlinux 0.8.11 in Alpine, Void and Gentoo images

## What happens

On Alpine, Void and Gentoo the dock's picker says "Timezones unavailable"
and the menu's picker closes. The clock stays on UTC.

## What should happen

Both pickers list the zones and set the one chosen.

## Steps to reproduce

Run `tam-menu-timezone` on a system without systemd.

## Cause

Both pickers call `timedatectl`, which is part of systemd. There is a
second fault behind it on musl (Alpine and Void): the dock would keep the
old zone for notification and clipboard times until it restarts, because
musl's `tzset` does not read `/etc/localtime` again while `TZ` is unchanged.

## Fix and verification

`tam-timezone` takes the same two verbs. It hands them to `timedatectl`
where systemd runs. Elsewhere it lists the zone files and links
`/etc/localtime` as root through `tam-pkexec`. The dock makes the C library
read the zone again when that link changes. See W103 for the checks.
