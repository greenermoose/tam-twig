# B7: A session test overwrites the live desktop's compositor socket

- **Status:** Verified
- **Severity:** high
- **Affected versions:** 0.4.75 and earlier
- **Fixed in:** 0.4.76
- **Reported:** 2026-12-28, by Fred: the dock's tag selector was broken
- **Found by:**

## What happens

After `tests/test_tam_pane_controls.lua` runs on a live desktop, the next
start of the dock shows nine gray tags that do nothing. Every program the
user manager starts gets the wrong `TAM_PANE_SOCKET`.

## What should happen

A test leaves the live session alone.

## Steps to reproduce

1. Run the test from 0.4.75 or earlier inside a Tamlinux session.
2. `systemctl --user show-environment | grep TAM_PANE_SOCKET` names a
   removed folder, `/tmp/tam-pane-controls.*`.
3. Restart `tamlinux-dock.service`.

## Cause

The test runs the packaged `tam-pane.lua`. Its startup hook runs
`session-owner.lua ready`, which exports the sockets with
`dbus-update-activation-environment --systemd`. The test had private
folders but inherited `DBUS_SESSION_BUS_ADDRESS`, so the export reached
the live bus. `tests/run-nested-tam-pane-session` had the same leak.

## Fix and verification

Both now set `DBUS_SESSION_BUS_ADDRESS` to a missing path in their own
folder. On a private bus with `dbus-monitor`, the old test made four
`UpdateActivationEnvironment` calls and the new one makes none. The user
manager's environment is the same before and after each script.

To repair a session that already has the wrong value, run
`dbus-update-activation-environment --systemd TAM_PANE_SOCKET=<socket>`
with the running compositor's socket and restart `tamlinux-dock.service`.
