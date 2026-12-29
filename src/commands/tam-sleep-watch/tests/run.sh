#!/bin/sh
# Usage: run.sh FAKE-LOGIN WATCHER. Runs on a private bus, never the real one.
set -eu
dir=$(mktemp -d)
trap 'rm -rf -- "${dir:?}"' EXIT
printf '#!/bin/sh\n: >"%s/locked"\n' "$dir" >"$dir/lock"
chmod 755 "$dir/lock"
dbus-run-session -- sh -c 'DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS exec "$@"' sh \
  "$1" "$2" "$dir/lock" "$dir/locked"
# The session gives a plain name. It is found on PATH at each sleep.
rm -f "$dir/locked"
PATH="$dir:$PATH" dbus-run-session -- sh -c 'DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS exec "$@"' sh \
  "$1" "$2" lock "$dir/locked"
echo "tam-sleep-watch: suspend and wake ok"
