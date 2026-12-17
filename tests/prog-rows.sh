#!/bin/sh
exec "${LUA:-lua}" "$(dirname "$0")/prog-rows.lua" "$@"
