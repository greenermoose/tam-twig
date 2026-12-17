#!/bin/sh
exec "${LUA:-lua}" "$(dirname "$0")/control-routing.lua" "$@"
