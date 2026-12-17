#!/bin/sh
exec "${LUA:-lua}" "$(dirname "$0")/clipboard.lua" "$@"
