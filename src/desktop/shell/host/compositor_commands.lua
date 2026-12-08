-- SPDX-License-Identifier: GPL-3.0-or-later
-- Argv builders and bounded validators for the compositor adapter.
-- This module does not launch processes or perform I/O.

local M = {}

M.HYPRCTL = "/usr/bin/hyprctl"
M.WORKSPACE_MIN = 1
M.WORKSPACE_MAX = 10
M.DISPATCH_WORKSPACE_MAX = 160
M.BATCH_LIMIT = 64
M.BINDS_LIMIT = 262144
M.DEVICES_LIMIT = 262144
M.MONITORS_LIMIT = 262144
M.KEYMAP_LIMIT = 128
M.DESCRIPTION_LIMIT = 128
M.WINDOW_LIMIT = 8
M.TITLE_LIMIT = 80
M.CLASS_LIMIT = 64
M.WORKSPACE_LIST_LIMIT = 64
M.KEYBOARD_LIMIT = 16
M.CompositorCommandError = "CompositorCommandError"

local error_mt = {
    __tostring = function(self)
        return "CompositorCommandError: " .. tostring(self.message)
    end,
}

local function cmd_error(msg)
    error(setmetatable({ kind = "CompositorCommandError", message = tostring(msg) }, error_mt), 2)
end

local array_mt = { __json_array = true }

function M.json_array(t)
    return setmetatable(t or {}, array_mt)
end

local function is_int(v)
    return type(v) == "number" and v == v and v ~= math.huge and v ~= -math.huge and math.floor(v) == v
end

local function is_digits(s)
    return type(s) == "string" and #s > 0 and s:match("^%d+$") ~= nil
end

-- Minimal strict JSON encoder/decoder (no external dependencies).

local escape_map = {
    ['"'] = '\\"',
    ['\\'] = '\\\\',
    ['\b'] = '\\b',
    ['\f'] = '\\f',
    ['\n'] = '\\n',
    ['\r'] = '\\r',
    ['\t'] = '\\t',
}

local function json_escape_str(s)
    return '"' .. s:gsub('[%z\1-\31\\"]', function(c)
        return escape_map[c] or string.format("\\u%04x", string.byte(c))
    end) .. '"'
end

local function is_json_array(t)
    local mt = getmetatable(t)
    if mt and mt.__json_array then
        return true
    end
    local n = #t
    if n == 0 then
        return false
    end
    local count = 0
    for k in pairs(t) do
        if not is_int(k) or k < 1 or k > n then
            return false
        end
        count = count + 1
    end
    return count == n
end

function M.json_encode(val)
    local tv = type(val)
    if val == nil then
        return "null"
    elseif tv == "boolean" then
        return val and "true" or "false"
    elseif tv == "number" then
        if val ~= val or val == math.huge or val == -math.huge then
            return "null"
        end
        if is_int(val) and math.abs(val) < 9007199254740992 then
            return string.format("%.0f", val)
        end
        return tostring(val)
    elseif tv == "string" then
        return json_escape_str(val)
    elseif tv == "table" then
        if is_json_array(val) then
            local out = {}
            for i = 1, #val do
                out[i] = M.json_encode(val[i])
            end
            return "[" .. table.concat(out, ",") .. "]"
        else
            local keys = {}
            for k in pairs(val) do
                if type(k) == "string" then
                    keys[#keys + 1] = k
                end
            end
            table.sort(keys)
            local out = {}
            for i = 1, #keys do
                local k = keys[i]
                out[i] = json_escape_str(k) .. ":" .. M.json_encode(val[k])
            end
            return "{" .. table.concat(out, ",") .. "}"
        end
    end
    return "null"
end

function M.json_decode(str)
    if type(str) ~= "string" then
        return nil, "not a string"
    end
    local pos = 1
    local len = #str

    local function skip_ws()
        while pos <= len do
            local b = str:byte(pos)
            if b == 32 or b == 9 or b == 10 or b == 13 then
                pos = pos + 1
            else
                break
            end
        end
    end

    local parse_value

    local function parse_string()
        pos = pos + 1
        local buf = {}
        while pos <= len do
            local b = str:byte(pos)
            if b == 34 then
                pos = pos + 1
                return table.concat(buf)
            elseif b == 92 then
                pos = pos + 1
                if pos > len then
                    return nil, "unterminated escape"
                end
                local e = str:sub(pos, pos)
                if e == '"' or e == "\\" or e == "/" then
                    buf[#buf + 1] = e
                    pos = pos + 1
                elseif e == "b" then buf[#buf + 1] = "\b"; pos = pos + 1
                elseif e == "f" then buf[#buf + 1] = "\f"; pos = pos + 1
                elseif e == "n" then buf[#buf + 1] = "\n"; pos = pos + 1
                elseif e == "r" then buf[#buf + 1] = "\r"; pos = pos + 1
                elseif e == "t" then buf[#buf + 1] = "\t"; pos = pos + 1
                elseif e == "u" then
                    local hex = str:sub(pos + 1, pos + 4)
                    if #hex ~= 4 or not hex:match("^[0-9a-fA-F]+$") then
                        return nil, "invalid unicode escape"
                    end
                    local cp = tonumber(hex, 16)
                    if cp < 0x80 then
                        buf[#buf + 1] = string.char(cp)
                    elseif cp < 0x800 then
                        buf[#buf + 1] = string.char(0xC0 + math.floor(cp / 64), 0x80 + (cp % 64))
                    else
                        buf[#buf + 1] = string.char(
                            0xE0 + math.floor(cp / 4096),
                            0x80 + (math.floor(cp / 64) % 64),
                            0x80 + (cp % 64)
                        )
                    end
                    pos = pos + 5
                else
                    return nil, "invalid escape"
                end
            elseif b < 32 then
                return nil, "control char in string"
            else
                local start = pos
                while pos <= len do
                    local c = str:byte(pos)
                    if c == 34 or c == 92 or c < 32 then
                        break
                    end
                    pos = pos + 1
                end
                buf[#buf + 1] = str:sub(start, pos - 1)
            end
        end
        return nil, "unterminated string"
    end

    local function parse_number()
        local s, e = str:find("^-?%d+%.?%d*[eE]?[+-]?%d*", pos)
        if not s then
            return nil, "invalid number"
        end
        local raw = str:sub(s, e)
        local num = tonumber(raw)
        if not num then
            return nil, "invalid number"
        end
        pos = e + 1
        return num
    end

    local function parse_array(depth)
        if depth > 64 then return nil, "too deep" end
        pos = pos + 1
        local arr = M.json_array({})
        skip_ws()
        if str:byte(pos) == 93 then
            pos = pos + 1
            return arr
        end
        while true do
            local v, err = parse_value(depth + 1)
            if err then return nil, err end
            arr[#arr + 1] = v
            skip_ws()
            local b = str:byte(pos)
            if b == 93 then
                pos = pos + 1
                return arr
            elseif b == 44 then
                pos = pos + 1
            else
                return nil, "expected , or ]"
            end
        end
    end

    local function parse_object(depth)
        if depth > 64 then return nil, "too deep" end
        pos = pos + 1
        local obj = {}
        skip_ws()
        if str:byte(pos) == 125 then
            pos = pos + 1
            return obj
        end
        while true do
            skip_ws()
            if str:byte(pos) ~= 34 then
                return nil, "expected string key"
            end
            local k, err = parse_string()
            if err then return nil, err end
            skip_ws()
            if str:byte(pos) ~= 58 then
                return nil, "expected :"
            end
            pos = pos + 1
            local v, verr = parse_value(depth + 1)
            if verr then return nil, verr end
            obj[k] = v
            skip_ws()
            local b = str:byte(pos)
            if b == 125 then
                pos = pos + 1
                return obj
            elseif b == 44 then
                pos = pos + 1
            else
                return nil, "expected , or }"
            end
        end
    end

    parse_value = function(depth)
        skip_ws()
        if pos > len then return nil, "unexpected eof" end
        local b = str:byte(pos)
        if b == 34 then return parse_string()
        elseif b == 91 then return parse_array(depth)
        elseif b == 123 then return parse_object(depth)
        elseif b == 116 and str:sub(pos, pos + 3) == "true" then pos = pos + 4; return true
        elseif b == 102 and str:sub(pos, pos + 4) == "false" then pos = pos + 5; return false
        elseif b == 110 and str:sub(pos, pos + 3) == "null" then pos = pos + 4; return nil
        elseif b == 45 or (b >= 48 and b <= 57) then return parse_number()
        end
        return nil, "unexpected token"
    end

    local val, err = parse_value(0)
    if err then return nil, err end
    skip_ws()
    if pos <= len then return nil, "trailing garbage" end
    return val
end

-- Validators

function M.require_output(name)
    if type(name) ~= "string" or #name < 1 or #name > 64 or not name:match("^[A-Za-z0-9._-]+$") then
        cmd_error("output")
    end
    return name
end

function M.require_workspace(workspace_id)
    if not is_int(workspace_id) or workspace_id < M.WORKSPACE_MIN or workspace_id > M.WORKSPACE_MAX then
        cmd_error("workspace")
    end
    return workspace_id
end

function M.require_dispatch_workspace(workspace_id)
    if not is_int(workspace_id) or workspace_id < M.WORKSPACE_MIN or workspace_id > M.DISPATCH_WORKSPACE_MAX then
        cmd_error("workspace")
    end
    return workspace_id
end

function M.parse_workspace(value, public)
    local number
    if is_int(value) then
        number = value
    elseif is_digits(value) then
        number = tonumber(value)
    else
        cmd_error("workspace")
    end
    if public then
        return M.require_workspace(number)
    end
    return M.require_dispatch_workspace(number)
end

function M.require_app_name(name)
    if type(name) ~= "string" or #name < 1 or #name > 64 or not name:match("^[A-Za-z0-9][A-Za-z0-9 ._+-]*$") then
        cmd_error("app")
    end
    return name
end

function M.require_address(address)
    if type(address) ~= "string" then
        cmd_error("address")
    end
    local hex = address:match("^0x([0-9a-fA-F]+)$") or address:match("^([0-9a-fA-F]+)$")
    if not hex or #hex < 1 or #hex > 16 then
        cmd_error("address")
    end
    return "0x" .. hex:lower()
end

function M.format_scale(value)
    local number
    if type(value) == "number" then
        number = value
    elseif type(value) == "string" then
        if not value:match("^%d+$") and not value:match("^%d+%.%d+$") then
            cmd_error("scale")
        end
        number = tonumber(value)
    else
        cmd_error("scale")
    end
    if not number or number ~= number or number < 0.1 or number > 10 then
        cmd_error("scale")
    end
    local text = string.format("%.3f", number):gsub("0+$", ""):gsub("%.$", "")
    if text == "" or text == "-0" then
        cmd_error("scale")
    end
    return text
end

function M.require_mode(mode)
    if type(mode) ~= "string" then
        cmd_error("mode")
    end
    if mode == "preferred" then
        return mode
    end
    local w, h, hz, frac = mode:match("^([1-9]%d*)x([1-9]%d*)@([1-9]%d*)(%.%d+)Hz$")
    if not w then
        w, h, hz, frac = mode:match("^([1-9]%d*)x([1-9]%d*)@([1-9]%d*)(%.%d+)$")
    end
    if not w then
        w, h, hz = mode:match("^([1-9]%d*)x([1-9]%d*)@([1-9]%d*)Hz$")
        frac = ""
    end
    if not w then
        w, h, hz = mode:match("^([1-9]%d*)x([1-9]%d*)@([1-9]%d*)$")
        frac = ""
    end
    if not w or #w > 5 or #h > 5 or #hz > 4 or (#frac > 0 and #frac > 4) then
        cmd_error("mode")
    end
    return mode
end

function M.require_position(position)
    if type(position) ~= "string" then
        cmd_error("position")
    end
    local x, y = position:match("^(-?%d+)x(-?%d+)$")
    if not x then
        cmd_error("position")
    end
    local xd = x:gsub("^-", "")
    local yd = y:gsub("^-", "")
    if #xd < 1 or #xd > 6 or #yd < 1 or #yd > 6 then
        cmd_error("position")
    end
    return position
end

function M.require_transform(value)
    local n = value
    if is_digits(n) then
        n = tonumber(n)
    end
    if not is_int(n) or n < 0 or n > 7 then
        cmd_error("transform")
    end
    return n
end

-- Argv builders

function M.binds_argv() return { M.HYPRCTL, "binds" } end
function M.devices_argv() return { M.HYPRCTL, "-j", "devices" } end
function M.monitors_argv() return { M.HYPRCTL, "-j", "monitors" } end
function M.workspaces_argv() return { M.HYPRCTL, "-j", "workspaces" } end
function M.monitors_all_argv() return { M.HYPRCTL, "monitors", "all", "-j" } end
function M.active_workspace_argv() return { M.HYPRCTL, "activeworkspace", "-j" } end
function M.config_errors_argv() return { M.HYPRCTL, "configerrors" } end
function M.rollinglog_argv() return { M.HYPRCTL, "rollinglog" } end
function M.reload_argv() return { M.HYPRCTL, "reload" } end

local function focus_workspace_dispatch(number)
    return { M.HYPRCTL, "dispatch", string.format('hl.dsp.focus({ workspace = "%d" })', number) }
end

function M.focus_workspace_argv(workspace_id)
    return focus_workspace_dispatch(M.require_workspace(workspace_id))
end

function M.dispatch_focus_workspace_argv(workspace_id)
    return focus_workspace_dispatch(M.parse_workspace(workspace_id, false))
end

function M.select_output_workspace_argv(workspace_id, output)
    local number = M.parse_workspace(workspace_id, false)
    local name = M.require_output(output)
    return {
        M.HYPRCTL,
        "dispatch",
        string.format('hl.dsp.workspace.select({ workspace = "%d", monitor = "%s" })', number, name),
    }
end

function M.focus_workspace_fallback_argv(workspace_id)
    local number = M.parse_workspace(workspace_id, false)
    return { M.HYPRCTL, "dispatch", "workspace", tostring(number) }
end

function M.focus_output_argv(name)
    local output = M.require_output(name)
    return { M.HYPRCTL, "dispatch", string.format('hl.dsp.focus({ monitor = "%s" })', output) }
end

function M.focus_window_argv(address)
    return {
        M.HYPRCTL,
        "dispatch",
        string.format('hl.dsp.focus({ window = "address:%s" })', M.require_address(address)),
    }
end

function M.focus_output_fallback_argv(name)
    return { M.HYPRCTL, "dispatch", "focusmonitor", M.require_output(name) }
end

function M.move_window_argv(workspace_id, follow)
    local number = M.parse_workspace(workspace_id, false)
    if type(follow) ~= "boolean" then
        cmd_error("follow")
    end
    local word = follow and "true" or "false"
    return {
        M.HYPRCTL,
        "dispatch",
        string.format('hl.dsp.window.move({ workspace = "%d", follow = %s })', number, word),
    }
end

function M.move_window_fallback_argv(workspace_id, follow)
    local number = M.parse_workspace(workspace_id, false)
    if type(follow) ~= "boolean" then
        cmd_error("follow")
    end
    local subcommand = follow and "movetoworkspace" or "movetoworkspacesilent"
    return { M.HYPRCTL, "dispatch", subcommand, tostring(number) }
end

function M.move_workspace_argv(name)
    local output = M.require_output(name)
    return { M.HYPRCTL, "dispatch", string.format('hl.dsp.workspace.move({ monitor = "%s" })', output) }
end

function M.move_named_workspace_argv(workspace_id, name)
    local number = M.parse_workspace(workspace_id, false)
    local output = M.require_output(name)
    return {
        M.HYPRCTL,
        "dispatch",
        string.format('hl.dsp.workspace.move({ workspace = "%d", monitor = "%s" })', number, output),
    }
end

function M.move_workspace_fallback_argv(workspace_id, name)
    local number = M.parse_workspace(workspace_id, false)
    local output = M.require_output(name)
    return { M.HYPRCTL, "dispatch", "moveworkspacetomonitor", tostring(number), output }
end

local function dpms_word(on)
    if on == true or on == "on" then return "on" end
    if on == false or on == "off" then return "off" end
    cmd_error("dpms")
end

function M.set_dpms_argv(name, on)
    local output = M.require_output(name)
    local action = dpms_word(on)
    return {
        M.HYPRCTL,
        "dispatch",
        string.format('hl.dsp.dpms({ action = "%s", monitor = "%s" })', action, output),
    }
end

function M.set_dpms_fallback_argv(name, on)
    local output = M.require_output(name)
    local action = dpms_word(on)
    return { M.HYPRCTL, "dispatch", "dpms", action, output }
end

function M.monitor_rule_text(output, opts)
    local name = M.require_output(output)
    if type(opts) ~= "table" or type(opts.disabled) ~= "boolean" then
        cmd_error("monitor-rule")
    end
    if opts.disabled then
        return string.format('hl.monitor({ output = "%s", disabled = true })', name)
    end
    local shown_mode = M.require_mode(opts.mode)
    local shown_position = M.require_position(opts.position)
    local shown_scale = M.format_scale(opts.scale)
    if opts.transform == nil then
        return string.format(
            'hl.monitor({ output = "%s", mode = "%s", position = "%s", scale = %s })',
            name, shown_mode, shown_position, shown_scale
        )
    end
    local shown_transform = M.require_transform(opts.transform)
    return string.format(
        'hl.monitor({ output = "%s", mode = "%s", position = "%s", scale = %s, transform = %d, disabled = false })',
        name, shown_mode, shown_position, shown_scale, shown_transform
    )
end

function M.monitor_rule_argv(output, opts)
    return { M.HYPRCTL, "eval", M.monitor_rule_text(output, opts) }
end

local function dispatch_expression(argv)
    if type(argv) ~= "table" or #argv ~= 3 or argv[1] ~= M.HYPRCTL or argv[2] ~= "dispatch" then
        cmd_error("batch")
    end
    return argv[3]
end

function M.batch_argv(steps)
    if type(steps) ~= "table" or #steps == 0 or #steps > M.BATCH_LIMIT then
        cmd_error("batch")
    end
    local parts = {}
    for i = 1, #steps do
        local step = steps[i]
        if type(step) ~= "table" or #step ~= 2 then
            cmd_error("batch")
        end
        local kind, value = step[1], step[2]
        local expression
        if kind == "select-output-workspace" then
            if type(value) ~= "table" or #value ~= 2 then cmd_error("batch") end
            expression = dispatch_expression(M.select_output_workspace_argv(value[1], value[2]))
        elseif kind == "focus-workspace" then
            expression = dispatch_expression(M.dispatch_focus_workspace_argv(value))
        elseif kind == "focus-output" then
            expression = dispatch_expression(M.focus_output_argv(value))
        elseif kind == "move-workspace" then
            expression = dispatch_expression(M.move_workspace_argv(value))
        elseif kind == "move-workspace-to" then
            if type(value) ~= "table" or #value ~= 2 then cmd_error("batch") end
            expression = dispatch_expression(M.move_named_workspace_argv(value[1], value[2]))
        else
            cmd_error("batch")
        end
        parts[i] = "dispatch " .. expression
    end
    return { M.HYPRCTL, "--batch", table.concat(parts, "; ") }
end

function M.switch_keyboard_layout_argv(name)
    if type(name) ~= "string" or #name < 1 or #name > 64 or not name:match("^[A-Za-z0-9._-]+$") then
        cmd_error("keyboard")
    end
    return { M.HYPRCTL, "switchxkblayout", name, "next" }
end

function M.bounded_description(text)
    if type(text) ~= "string" then
        return ""
    end
    local flat = text:gsub("\r", " "):gsub("\n", " ")
    if #flat > M.DESCRIPTION_LIMIT then
        return flat:sub(1, M.DESCRIPTION_LIMIT)
    end
    return flat
end

function M.active_keymap(payload)
    if type(payload) == "string" then
        if #payload > M.DEVICES_LIMIT then
            return ""
        end
        local decoded = M.json_decode(payload)
        if not decoded then
            return ""
        end
        payload = decoded
    end
    if type(payload) ~= "table" or type(payload.keyboards) ~= "table" then
        return ""
    end
    local fallback = ""
    for i = 1, #payload.keyboards do
        local board = payload.keyboards[i]
        if type(board) == "table" then
            local name = board.active_keymap
            if type(name) == "string" and name ~= "" and not name:find("[\r\n]") then
                if #name > M.KEYMAP_LIMIT then
                    name = name:sub(1, M.KEYMAP_LIMIT)
                end
                if board.main == true then
                    return name
                end
                if fallback == "" then
                    fallback = name
                end
            end
        end
    end
    return fallback
end

function M.keyboards_from(payload)
    if type(payload) == "string" then
        if #payload > M.DEVICES_LIMIT then
            return {}
        end
        local decoded = M.json_decode(payload)
        if not decoded then
            return {}
        end
        payload = decoded
    end
    if type(payload) ~= "table" or type(payload.keyboards) ~= "table" then
        return {}
    end
    local found = {}
    for i = 1, #payload.keyboards do
        if #found >= M.KEYBOARD_LIMIT then
            break
        end
        local board = payload.keyboards[i]
        if type(board) == "table" then
            local name = board.name
            if type(name) == "string" and #name >= 1 and #name <= 64 and name:match("^[A-Za-z0-9._-]+$") then
                local keymap = board.active_keymap
                if type(keymap) ~= "string" or keymap:find("[\r\n]") then
                    keymap = ""
                end
                local layout = board.layout
                local layout_val = nil
                if layout ~= nil then
                    layout_val = tostring(layout):sub(1, M.KEYMAP_LIMIT)
                end
                local index = board.active_layout_index
                found[#found + 1] = {
                    name = name,
                    layout = layout_val,
                    activeKeymap = keymap:sub(1, M.KEYMAP_LIMIT),
                    activeLayoutIndex = (is_int(index) and index >= 0) and index or 0,
                    main = board.main == true,
                }
            end
        end
    end
    return found
end

function M.snapshot_from_monitors(data)
    if type(data) ~= "table" then
        cmd_error("monitors")
    end
    local names, name_set = {}, {}
    local focused = ""
    local workspaces, ws_set = {}, {}
    for i = 1, #data do
        local item = data[i]
        if type(item) == "table" then
            local name = item.name
            if type(name) == "string" and #name >= 1 and #name <= 64 and name:match("^[A-Za-z0-9._-]+$") then
                if not name_set[name] then
                    name_set[name] = true
                    names[#names + 1] = name
                end
                if item.focused == true then
                    focused = name
                end
                local ws = item.activeWorkspace
                if type(ws) == "table" and is_int(ws.id) and ws.id > 0 then
                    if not ws_set[ws.id] then
                        ws_set[ws.id] = true
                        workspaces[#workspaces + 1] = ws.id
                    end
                end
            end
        end
    end
    table.sort(names)
    table.sort(workspaces)
    return { names = names, focused = focused, workspaces = workspaces }
end

return M
