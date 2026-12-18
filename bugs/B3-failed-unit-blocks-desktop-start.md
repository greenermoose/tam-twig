# B3: tam-desktop does not start after a session service fails at logout

- **Status:** Fix available
- **Severity:** medium
- **Affected versions:** 0.4.22 and earlier
- **Fixed in:** 0.4.23
- **Reported:** 2026-12-18, by Fred

## What happens

After a logout, tam-desktop returns to the console with
`Failed to start transient scope unit: Unit tam-pane-session.scope was
already loaded or has a fragment file.` Every later attempt fails too.

## What should happen

The desktop starts.

## Steps to reproduce

With no desktop running, start a unit that fails and has
`PartOf=tam-pane-session.target`. Then run `session-owner.lua run
/usr/bin/true` twice. The second run fails.

## Cause

systemd does not unload a failed unit or the units it refers to.
tam-ring-polkit sometimes sees the compositor close before its own stop
signal arrives, and exits with status 1. The failed service keeps
tam-pane-session.target loaded, whose `BindsTo=` keeps the finished
tam-pane-session.scope loaded. systemd will not create a scope whose
name is still loaded.

## Fix and verification

The session owner runs `systemctl --user reset-failed` on the units that
are part of the target before it creates the scope. The steps above fail
with the older owner and pass with 0.4.23. On an older version,
`systemctl --user reset-failed` in the console clears the block.
