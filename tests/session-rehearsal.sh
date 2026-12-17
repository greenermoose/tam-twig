#!/bin/sh
exec "${LUA:-lua}" "$(dirname "$0")/rehearse.lua" session "$@"
