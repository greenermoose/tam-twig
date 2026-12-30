#!/usr/bin/env lua5.5
local path = arg[0]:match("^(.*)/[^/]+$") or "."
local parent = path:match("^(.*)/[^/]+$") or "."
package.path = parent .. "/?/init.lua;" .. parent .. "/?.lua;" .. package.path
os.exit(require("tam_test").main(arg))
