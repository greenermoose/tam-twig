#!/usr/bin/lua5.5
-- SPDX-License-Identifier: GPL-3.0-or-later
-- Run one named compositor operation (Hyprland via hyprctl, or tam-pane via IPC).
--
-- Reads always run. Mutations record and return success unless
-- TAMLINUX_COMPOSITOR_LIVE_ACTIONS=1. There is no generic argument list.

local _h = os.getenv("HOME") or ""; package.cpath = (_h ~= "" and (_h .. "/.local/lib/lua/5.5/?.so;") or "") .. "/usr/lib/lua/5.5/?.so;" .. package.cpath
local ffi = require("ffi")
local bit = require("bit")

-- Resolve sibling compositor_commands when invoked directly as a script.
local is_main = not pcall(debug.getlocal, 4, 1)
if is_main and arg and arg[0] then
    local dir = arg[0]:match("^(.*)/[^/]+$") or "."
    package.path = dir .. "/?.lua"
    package.cpath = ""
end

local commands = require("compositor_commands")

ffi.cdef[[
typedef int32_t pid_t;
typedef int64_t time_t;
typedef int64_t ssize_t;
typedef uint32_t socklen_t;

struct timespec {
    time_t tv_sec;
    long tv_nsec;
};

struct pollfd {
    int fd;
    short events;
    short revents;
};

struct sockaddr_un {
    unsigned short sun_family;
    char sun_path[108];
};

int clock_gettime(int clk_id, struct timespec *tp);
int socket(int domain, int type, int protocol);
int connect(int sockfd, const void *addr, socklen_t addrlen);
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
int poll(struct pollfd *fds, unsigned long nfds, int timeout);
int close(int fd);
int fcntl(int fd, int cmd, ...);
int pipe(int pipefd[2]);
pid_t fork(void);
int dup2(int oldfd, int newfd);
int open(const char *pathname, int flags, ...);
int execve(const char *pathname, char *const argv[], char *const envp[]);
void _exit(int status);
pid_t waitpid(pid_t pid, int *status, int options);
int kill(pid_t pid, int sig);
ssize_t read(int fd, void *buf, size_t count);
]]

local AF_UNIX = 1
local SOCK_STREAM = 1
local SOCK_CLOEXEC = 0x80000
local SOCK_NONBLOCK = 0x800
local POLLIN = 0x001
local POLLOUT = 0x004
local CLOCK_MONOTONIC = 1
local F_GETFL = 3
local F_SETFL = 4
local O_NONBLOCK = 0x800
local O_RDONLY = 0
local EINTR = 4
local EAGAIN = 11
local EINPROGRESS = 115
local WNOHANG = 1
local SIGKILL = 9

local function monotonic_sec()
    local ts = ffi.new("struct timespec")
    ffi.C.clock_gettime(CLOCK_MONOTONIC, ts)
    return tonumber(ts.tv_sec) + tonumber(ts.tv_nsec) * 1e-9
end

local M = {}

M.commands = commands
M.READS = {
    binds = true,
    ["desktop-state"] = true,
    devices = true,
    monitors = true,
    ["monitors-all"] = true,
    workspaces = true,
    ["active-workspace"] = true,
    ["config-errors"] = true,
    rollinglog = true,
}
M.MUTATIONS = {
    ["desktop-cycle"] = true,
    ["select-output-workspace"] = true,
    ["focus-workspace"] = true,
    ["focus-workspace-fallback"] = true,
    ["focus-output"] = true,
    ["focus-output-fallback"] = true,
    ["move-window"] = true,
    ["move-window-fallback"] = true,
    ["move-workspace"] = true,
    ["move-workspace-fallback"] = true,
    dpms = true,
    ["dpms-fallback"] = true,
    batch = true,
    ["monitor-rule"] = true,
    reload = true,
}
M.DEADLINES = {
    ["monitors-all"] = 4.0,
    batch = 5.0,
    ["monitor-rule"] = 5.0,
    ["config-errors"] = 5.0,
    rollinglog = 4.0,
    reload = 8.0,
}

local error_mt = {
    __tostring = function(self)
        return "CompositorCommandError: " .. tostring(self.message)
    end,
}

local function cmd_error(msg)
    error(setmetatable({ kind = "CompositorCommandError", message = tostring(msg) }, error_mt), 2)
end

local timeout_mt = {
    __tostring = function() return "TimeoutExpired" end,
}

local function timeout_error()
    error(setmetatable({ kind = "TimeoutExpired", message = "deadline" }, timeout_mt), 2)
end

local function get_env(key)
    if M._env_override then
        return M._env_override[key]
    end
    return os.getenv(key)
end

function M.live_actions()
    return get_env("TAMLINUX_COMPOSITOR_LIVE_ACTIONS") == "1"
end

function M.closed_env()
    local env = { PATH = "/usr/bin" }
    for _, key in ipairs({ "XDG_RUNTIME_DIR", "HYPRLAND_INSTANCE_SIGNATURE" }) do
        local value = get_env(key)
        if value and value ~= "" then
            env[key] = value
        end
    end
    return env
end

function M.tam_pane_socket()
    local sig = get_env("HYPRLAND_INSTANCE_SIGNATURE")
    if sig and sig ~= "" then
        return ""
    end
    return get_env("TAM_PANE_SOCKET") or ""
end

local function pair(payload)
    if type(payload) ~= "table" or #payload ~= 2 then
        cmd_error("arguments")
    end
    return payload[1], payload[2]
end

local function follow_bool(value)
    if value == true or value == "follow" then return true end
    if value == false or value == "stay" then return false end
    cmd_error("follow")
end

local function monitor_rule_argv(payload)
    if type(payload) ~= "table" or #payload == 0 then
        cmd_error("monitor-rule")
    end
    if #payload == 2 and payload[2] == "disabled" then
        return commands.monitor_rule_argv(tostring(payload[1]), { disabled = true })
    end
    if #payload == 4 then
        return commands.monitor_rule_argv(tostring(payload[1]), {
            disabled = false,
            mode = payload[2],
            position = payload[3],
            scale = payload[4],
        })
    end
    if #payload == 5 then
        return commands.monitor_rule_argv(tostring(payload[1]), {
            disabled = false,
            mode = payload[2],
            position = payload[3],
            scale = payload[4],
            transform = payload[5],
        })
    end
    cmd_error("monitor-rule")
end

function M.argv_for(operation, payload)
    if operation == "binds" then return commands.binds_argv()
    elseif operation == "desktop-state" then return { "tam-pane", "msg", "desktop" }
    elseif operation == "desktop-cycle" then return { "tam-pane", "msg", "desktop", "cycle" }
    elseif operation == "devices" then return commands.devices_argv()
    elseif operation == "monitors" then return commands.monitors_argv()
    elseif operation == "monitors-all" then return commands.monitors_all_argv()
    elseif operation == "workspaces" then return commands.workspaces_argv()
    elseif operation == "active-workspace" then return commands.active_workspace_argv()
    elseif operation == "config-errors" then return commands.config_errors_argv()
    elseif operation == "rollinglog" then return commands.rollinglog_argv()
    elseif operation == "reload" then return commands.reload_argv()
    elseif operation == "select-output-workspace" then
        local ws, out = pair(payload)
        return commands.select_output_workspace_argv(ws, out)
    elseif operation == "focus-workspace" then
        return commands.dispatch_focus_workspace_argv(payload)
    elseif operation == "focus-workspace-fallback" then
        return commands.focus_workspace_fallback_argv(payload)
    elseif operation == "focus-output" then
        return commands.focus_output_argv(tostring(payload))
    elseif operation == "focus-output-fallback" then
        return commands.focus_output_fallback_argv(tostring(payload))
    elseif operation == "move-window" then
        local ws, fl = pair(payload)
        return commands.move_window_argv(ws, follow_bool(fl))
    elseif operation == "move-window-fallback" then
        local ws, fl = pair(payload)
        return commands.move_window_fallback_argv(ws, follow_bool(fl))
    elseif operation == "move-workspace" then
        return commands.move_workspace_argv(tostring(payload))
    elseif operation == "move-workspace-fallback" then
        local ws, out = pair(payload)
        return commands.move_workspace_fallback_argv(ws, tostring(out))
    elseif operation == "dpms" then
        local out, on = pair(payload)
        return commands.set_dpms_argv(tostring(out), on)
    elseif operation == "dpms-fallback" then
        local out, on = pair(payload)
        return commands.set_dpms_fallback_argv(tostring(out), on)
    elseif operation == "batch" then
        return commands.batch_argv(payload)
    elseif operation == "monitor-rule" then
        return monitor_rule_argv(payload)
    end
    cmd_error("operation")
end

-- tam-pane TSV parsing and JSON synthesis

local function unescape_tsv(raw)
    local out = {}
    local i, n = 1, #raw
    while i <= n do
        local ch = raw:sub(i, i)
        if ch == "\\" and i < n then
            local nxt = raw:sub(i + 1, i + 1)
            if nxt == "\\" then out[#out + 1] = "\\"; i = i + 2
            elseif nxt == "t" then out[#out + 1] = "\t"; i = i + 2
            elseif nxt == "n" then out[#out + 1] = "\n"; i = i + 2
            elseif nxt == "r" then out[#out + 1] = "\r"; i = i + 2
            else out[#out + 1] = ch; i = i + 1 end
        else
            out[#out + 1] = ch
            i = i + 1
        end
    end
    return table.concat(out)
end

local function parse_tsv_line(line)
    local parts = {}
    local start = 1
    while true do
        local tab = line:find("\t", start, true)
        if not tab then
            parts[#parts + 1] = line:sub(start)
            break
        end
        parts[#parts + 1] = line:sub(start, tab - 1)
        start = tab + 1
    end
    if #parts == 0 or parts[1] == "" then
        return nil
    end
    local fields = {}
    for i = 2, #parts do
        local eq = parts[i]:find("=", 1, true)
        if eq and eq > 1 then
            local k = parts[i]:sub(1, eq - 1)
            local v = parts[i]:sub(eq + 1)
            fields[k] = unescape_tsv(v)
        end
    end
    return parts[1], fields
end

local function mask_to_tags(mask)
    local out = {}
    if not mask or mask <= 0 then return out end
    for t = 1, 9 do
        if bit.band(mask, bit.lshift(1, t - 1)) ~= 0 then
            out[#out + 1] = t
        end
    end
    return out
end

local function modmask_from_names(mods_text)
    if not mods_text or mods_text == "" or mods_text == "none" then
        return 0
    end
    local mask = 0
    for part in mods_text:gmatch("[^+]+") do
        local m = part:match("^%s*(.-)%s*$"):lower()
        if m == "shift" then mask = bit.bor(mask, 1)
        elseif m == "ctrl" or m == "control" then mask = bit.bor(mask, 4)
        elseif m == "alt" or m == "mod1" then mask = bit.bor(mask, 8)
        elseif m == "meta" or m == "super" or m == "mod4" then mask = bit.bor(mask, 64)
        end
    end
    return mask
end

function M._tam_pane_monitors_json(lines)
    local monitors = commands.json_array({})
    for idx = 1, #lines do
        local kind, f = parse_tsv_line(lines[idx])
        if kind == "monitor" then
            local name = f.name or ""
            if #name >= 1 and #name <= 64 and name:match("^[A-Za-z0-9._-]+$") then
                local mask = tonumber(f.tags) or 0
                local tag_ids = mask_to_tags(mask)
                local active_id = tag_ids[1] or 1
                local scale = tonumber(f.scale) or 1.0
                local refresh_raw = tonumber(f.refresh) or 60.0
                local refresh
                if refresh_raw <= 0.0 then
                    refresh = 60.0
                elseif refresh_raw > 1000.0 then
                    refresh = math.floor(refresh_raw + 0.5) / 1000.0
                else
                    refresh = refresh_raw
                end
                local width = tonumber(f.phys_w) or tonumber(f.w) or 1920
                local height = tonumber(f.phys_h) or tonumber(f.h) or 1080
                monitors[#monitors + 1] = {
                    id = idx - 1,
                    name = name,
                    description = commands.bounded_description(f.description or ""),
                    width = width,
                    height = height,
                    refreshRate = refresh,
                    x = tonumber(f.x) or 0,
                    y = tonumber(f.y) or 0,
                    scale = scale,
                    transform = tonumber(f.transform) or 0,
                    focused = f.focused == "1",
                    dpmsStatus = f.dpms ~= "0",
                    disabled = (f.enabled or "1") == "0",
                    activeWorkspace = { id = active_id, name = tostring(active_id) },
                }
            end
        end
    end
    return commands.json_encode(monitors)
end

function M._tam_pane_workspaces_json(lines, active_only)
    local workspaces = commands.json_array({})
    local active = { id = 1, name = "1", monitor = "" }
    for idx = 1, #lines do
        local kind, f = parse_tsv_line(lines[idx])
        if kind == "tag" then
            local mon = f.monitor or ""
            local view_mask = tonumber(f.view) or 0
            local occ_mask = tonumber(f.occupied) or 0
            local view_tags = mask_to_tags(view_mask)
            if f.focused == "1" and view_tags[1] then
                active = { id = view_tags[1], name = tostring(view_tags[1]), monitor = mon }
            end
            local combined_set = {}
            for _, t in ipairs(view_tags) do combined_set[t] = true end
            for _, t in ipairs(mask_to_tags(occ_mask)) do combined_set[t] = true end
            local combined = {}
            for t in pairs(combined_set) do combined[#combined + 1] = t end
            table.sort(combined)
            for _, tid in ipairs(combined) do
                workspaces[#workspaces + 1] = {
                    id = tid,
                    name = tostring(tid),
                    monitor = mon,
                    windows = bit.band(occ_mask, bit.lshift(1, tid - 1)) ~= 0 and 1 or 0,
                }
            end
        end
    end
    return commands.json_encode(active_only and active or workspaces)
end

function M._tam_pane_devices_json(lines)
    local boards = commands.json_array({})
    for idx = 1, #lines do
        local kind, f = parse_tsv_line(lines[idx])
        if kind == "keyboard" then
            local name = f.name or ""
            if #name >= 1 and #name <= 64 and name:match("^[A-Za-z0-9._-]+$") then
                boards[#boards + 1] = {
                    name = name,
                    layout = f.layout or "",
                    active_keymap = f.active_keymap or "",
                    active_layout_index = tonumber(f.active_layout_index) or 0,
                    main = f.main == "1",
                }
            end
        end
    end
    return commands.json_encode({ keyboards = boards })
end

function M._tam_pane_binds_json(lines)
    local out = commands.json_array({})
    for idx = 1, #lines do
        local kind, f = parse_tsv_line(lines[idx])
        if kind == "bind" then
            local key = (f.key or ""):match("^%s*(.-)%s*$")
            if key ~= "" then
                local action = (f.action or ""):match("^%s*(.-)%s*$")
                local dispatcher, arg_rest = action:match("^(%S+)%s*(.*)$")
                out[#out + 1] = {
                    modmask = modmask_from_names(f.mods or ""),
                    key = key,
                    description = action,
                    dispatcher = dispatcher or action,
                    arg = (arg_rest or ""):match("^%s*(.-)%s*$"),
                }
            end
        end
    end
    return commands.json_encode(out)
end

function M._tam_pane_commands(operation, payload)
    if operation == "reload" then
        return { "reload" }
    elseif operation == "desktop-cycle" then
        return { "desktop cycle" }
    elseif operation == "select-output-workspace" then
        local ws, out = pair(payload)
        return { string.format("dispatch tag view %d %s",
            commands.parse_workspace(ws, false), commands.require_output(tostring(out))) }
    elseif operation == "focus-workspace" or operation == "focus-workspace-fallback" then
        return { string.format("dispatch tag view %d", commands.parse_workspace(payload, false)) }
    elseif operation == "focus-output" or operation == "focus-output-fallback" then
        return { string.format("dispatch monitor focus %s", commands.require_output(tostring(payload))) }
    elseif operation == "move-window" or operation == "move-window-fallback" then
        local ws_raw, fl = pair(payload)
        local ws = commands.parse_workspace(ws_raw, false)
        local cmds = { string.format("dispatch tag move %d", ws) }
        if follow_bool(fl) then
            cmds[#cmds + 1] = string.format("dispatch tag view %d", ws)
        end
        return cmds
    elseif operation == "move-workspace" then
        return { string.format("dispatch monitor focus %s", commands.require_output(tostring(payload))) }
    elseif operation == "move-workspace-fallback" then
        local ws, out = pair(payload)
        return { string.format("dispatch tag view %d %s",
            commands.parse_workspace(ws, false), commands.require_output(tostring(out))) }
    elseif operation == "dpms" or operation == "dpms-fallback" then
        local out, on = pair(payload)
        local action = (on == true or on == "on") and "on" or "off"
        return { string.format("dispatch dpms %s %s", action, commands.require_output(tostring(out))) }
    elseif operation == "monitor-rule" then
        cmd_error("monitor-rule unsupported on tam-pane")
    elseif operation == "batch" then
        local cmds = {}
        for i = 1, #payload do
            local step = payload[i]
            local kind, value = step[1], step[2]
            if kind == "select-output-workspace" or kind == "move-workspace-to" then
                cmds[#cmds + 1] = string.format("dispatch tag view %d %s",
                    commands.parse_workspace(value[1], false), commands.require_output(tostring(value[2])))
            elseif kind == "focus-workspace" then
                cmds[#cmds + 1] = string.format("dispatch tag view %d", commands.parse_workspace(value, false))
            elseif kind == "focus-output" or kind == "move-workspace" then
                cmds[#cmds + 1] = string.format("dispatch monitor focus %s", commands.require_output(tostring(value)))
            end
        end
        return cmds
    end
    cmd_error("operation")
end

-- Unix domain socket IPC to tam-pane

local function split_lines(text)
    local lines = {}
    local start = 1
    local len = #text
    while start <= len do
        local nl = text:find("\n", start, true)
        if not nl then
            local tail = text:sub(start):gsub("\r$", "")
            lines[#lines + 1] = tail
            break
        end
        lines[#lines + 1] = text:sub(start, nl - 1):gsub("\r$", "")
        start = nl + 1
    end
    return lines
end

local function tam_pane_rpc(sock_path, command, timeout)
    if #sock_path >= 107 then
        return 1, {}, "socket path too long\n"
    end
    local fd = ffi.C.socket(AF_UNIX, bit.bor(SOCK_STREAM, SOCK_CLOEXEC, SOCK_NONBLOCK), 0)
    if fd < 0 then
        return 1, {}, "socket failed\n"
    end

    local deadline = monotonic_sec() + timeout
    local addr = ffi.new("struct sockaddr_un")
    addr.sun_family = AF_UNIX
    ffi.copy(addr.sun_path, sock_path, #sock_path)
    local rc = ffi.C.connect(fd, addr, 2 + #sock_path + 1)
    if rc < 0 then
        local err = ffi.errno()
        if err ~= EINPROGRESS and err ~= EAGAIN then
            ffi.C.close(fd)
            return 1, {}, "tam-pane connect failed\n"
        end
        local pfd = ffi.new("struct pollfd[1]")
        pfd[0].fd = fd
        pfd[0].events = POLLOUT
        local rem = math.max(1, math.floor((deadline - monotonic_sec()) * 1000))
        if ffi.C.poll(pfd, 1, rem) <= 0 then
            ffi.C.close(fd)
            timeout_error()
        end
    end

    local payload = command .. "\n"
    local sent = 0
    while sent < #payload do
        local n = ffi.C.send(fd, ffi.cast("const char *", payload) + sent, #payload - sent, 0)
        if n > 0 then
            sent = sent + tonumber(n)
        elseif n < 0 then
            local err = ffi.errno()
            if err == EINTR then
                -- retry
            elseif err == EAGAIN then
                local rem = math.floor((deadline - monotonic_sec()) * 1000)
                if rem <= 0 then
                    ffi.C.close(fd)
                    timeout_error()
                end
                local pfd = ffi.new("struct pollfd[1]")
                pfd[0].fd = fd
                pfd[0].events = POLLOUT
                if ffi.C.poll(pfd, 1, rem) <= 0 then
                    ffi.C.close(fd)
                    timeout_error()
                end
            else
                ffi.C.close(fd)
                return 1, {}, "tam-pane send failed\n"
            end
        end
    end

    local chunks = {}
    local total = 0
    local buf = ffi.new("char[4096]")
    while total <= commands.MONITORS_LIMIT do
        local rem = math.floor((deadline - monotonic_sec()) * 1000)
        if rem <= 0 then
            ffi.C.close(fd)
            timeout_error()
        end
        local pfd = ffi.new("struct pollfd[1]")
        pfd[0].fd = fd
        pfd[0].events = POLLIN
        local pr = ffi.C.poll(pfd, 1, rem)
        if pr == 0 then
            ffi.C.close(fd)
            timeout_error()
        elseif pr < 0 then
            if ffi.errno() ~= EINTR then
                ffi.C.close(fd)
                return 1, {}, "tam-pane poll failed\n"
            end
        else
            local n = ffi.C.recv(fd, buf, 4096, 0)
            if n == 0 then
                break
            elseif n > 0 then
                local chunk = ffi.string(buf, tonumber(n))
                chunks[#chunks + 1] = chunk
                total = total + #chunk
                local text = table.concat(chunks)
                local lines = split_lines(text)
                if #lines > 0 and (lines[#lines] == "END" or lines[1]:sub(1, 3) == "ERR") then
                    ffi.C.close(fd)
                    if lines[1]:sub(1, 3) == "ERR" then
                        return 1, {}, lines[1] .. "\n"
                    end
                    local body = {}
                    for i = 2, #lines do
                        if lines[i] ~= "END" then
                            body[#body + 1] = lines[i]
                        end
                    end
                    return 0, body, ""
                end
            else
                local err = ffi.errno()
                if err ~= EINTR and err ~= EAGAIN then
                    ffi.C.close(fd)
                    return 1, {}, "tam-pane recv failed\n"
                end
            end
        end
    end

    ffi.C.close(fd)
    if total > commands.MONITORS_LIMIT then
        return 1, {}, "capped\n"
    end
    local text = table.concat(chunks)
    local lines = split_lines(text)
    if #lines > 0 and lines[1] == "OK" then
        local body = {}
        for i = 2, #lines do
            if lines[i] ~= "END" then
                body[#body + 1] = lines[i]
            end
        end
        return 0, body, ""
    end
    local trimmed = text:match("^%s*(.-)%s*$")
    return 1, {}, (trimmed ~= "" and trimmed or "tam-pane ipc failed") .. "\n"
end

local function run_tam_pane(sock_path, operation, payload, deadline)
    local argv = { "tam-pane", "msg", operation }
    if operation == "monitors" or operation == "monitors-all" then
        local rc, lines, err = tam_pane_rpc(sock_path, "monitors", deadline)
        return { args = argv, returncode = rc, stdout = rc == 0 and (M._tam_pane_monitors_json(lines) .. "\n") or "", stderr = err }
    elseif operation == "workspaces" then
        local rc, lines, err = tam_pane_rpc(sock_path, "tags", deadline)
        return { args = argv, returncode = rc, stdout = rc == 0 and (M._tam_pane_workspaces_json(lines, false) .. "\n") or "", stderr = err }
    elseif operation == "active-workspace" then
        local rc, lines, err = tam_pane_rpc(sock_path, "tags", deadline)
        return { args = argv, returncode = rc, stdout = rc == 0 and (M._tam_pane_workspaces_json(lines, true) .. "\n") or "", stderr = err }
    elseif operation == "devices" then
        local rc, lines, err = tam_pane_rpc(sock_path, "keyboards", deadline)
        return { args = argv, returncode = rc, stdout = rc == 0 and (M._tam_pane_devices_json(lines) .. "\n") or "", stderr = err }
    elseif operation == "binds" then
        local rc, lines, err = tam_pane_rpc(sock_path, "binds", deadline)
        return { args = argv, returncode = rc, stdout = rc == 0 and (M._tam_pane_binds_json(lines) .. "\n") or "", stderr = err }
    elseif operation == "desktop-state" then
        local rc, lines, err = tam_pane_rpc(sock_path, "desktop", deadline)
        return { args = argv, returncode = rc, stdout = rc == 0 and (table.concat(lines, "\n") .. "\n") or "", stderr = err }
    elseif operation == "config-errors" or operation == "rollinglog" then
        return { args = argv, returncode = 0, stdout = "", stderr = "" }
    end
    local cmds = M._tam_pane_commands(operation, payload)
    for i = 1, #cmds do
        local rc, _, err = tam_pane_rpc(sock_path, cmds[i], deadline)
        if rc ~= 0 then
            return { args = argv, returncode = rc, stdout = "", stderr = err }
        end
    end
    return { args = argv, returncode = 0, stdout = "ok\n", stderr = "" }
end

-- Closed-env subprocess execution (for Hyprland hyprctl fallback)

local function set_nonblock(fd)
    local flags = ffi.C.fcntl(fd, F_GETFL, 0)
    if flags >= 0 then
        ffi.C.fcntl(fd, F_SETFL, ffi.cast("int", bit.bor(flags, O_NONBLOCK)))
    end
end

local function exec_subprocess(argv, env_tbl, timeout)
    if M._exec_fn then
        return M._exec_fn(argv, env_tbl, timeout)
    end
    local out_pipe = ffi.new("int[2]")
    local err_pipe = ffi.new("int[2]")
    if ffi.C.pipe(out_pipe) ~= 0 then
        return { args = argv, returncode = 1, stdout = "", stderr = "pipe failed\n" }
    end
    if ffi.C.pipe(err_pipe) ~= 0 then
        ffi.C.close(out_pipe[0]); ffi.C.close(out_pipe[1])
        return { args = argv, returncode = 1, stdout = "", stderr = "pipe failed\n" }
    end

    local env_strs = {}
    for k, v in pairs(env_tbl) do
        env_strs[#env_strs + 1] = k .. "=" .. tostring(v)
    end
    local c_argv = ffi.new("char *[?]", #argv + 1)
    for i = 1, #argv do c_argv[i - 1] = ffi.cast("char *", argv[i]) end
    c_argv[#argv] = nil

    local c_envp = ffi.new("char *[?]", #env_strs + 1)
    for i = 1, #env_strs do c_envp[i - 1] = ffi.cast("char *", env_strs[i]) end
    c_envp[#env_strs] = nil

    local pid = ffi.C.fork()
    if pid < 0 then
        ffi.C.close(out_pipe[0]); ffi.C.close(out_pipe[1])
        ffi.C.close(err_pipe[0]); ffi.C.close(err_pipe[1])
        return { args = argv, returncode = 1, stdout = "", stderr = "fork failed\n" }
    elseif pid == 0 then
        local devnull = ffi.C.open("/dev/null", O_RDONLY)
        if devnull >= 0 then
            ffi.C.dup2(devnull, 0)
            ffi.C.close(devnull)
        end
        ffi.C.dup2(out_pipe[1], 1)
        ffi.C.dup2(err_pipe[1], 2)
        ffi.C.close(out_pipe[0]); ffi.C.close(out_pipe[1])
        ffi.C.close(err_pipe[0]); ffi.C.close(err_pipe[1])
        ffi.C.execve(argv[1], c_argv, c_envp)
        ffi.C._exit(127)
    end

    ffi.C.close(out_pipe[1])
    ffi.C.close(err_pipe[1])
    set_nonblock(out_pipe[0])
    set_nonblock(err_pipe[0])

    local out_open, err_open = true, true
    local out_chunks, err_chunks = {}, {}
    local out_len, err_len = 0, 0
    local buf = ffi.new("char[4096]")
    local deadline = monotonic_sec() + timeout
    local pfds = ffi.new("struct pollfd[2]")

    while out_open or err_open do
        local rem = math.floor((deadline - monotonic_sec()) * 1000)
        if rem <= 0 then
            ffi.C.kill(pid, SIGKILL)
            ffi.C.close(out_pipe[0])
            ffi.C.close(err_pipe[0])
            local st = ffi.new("int[1]")
            ffi.C.waitpid(pid, st, 0)
            timeout_error()
        end
        local nfds = 0
        if out_open then
            pfds[nfds].fd = out_pipe[0]; pfds[nfds].events = POLLIN; nfds = nfds + 1
        end
        if err_open then
            pfds[nfds].fd = err_pipe[0]; pfds[nfds].events = POLLIN; nfds = nfds + 1
        end
        local pr = ffi.C.poll(pfds, nfds, rem)
        if pr == 0 then
            ffi.C.kill(pid, SIGKILL)
            ffi.C.close(out_pipe[0])
            ffi.C.close(err_pipe[0])
            local st = ffi.new("int[1]")
            ffi.C.waitpid(pid, st, 0)
            timeout_error()
        elseif pr > 0 then
            if out_open then
                local n = ffi.C.read(out_pipe[0], buf, 4096)
                if n > 0 then
                    local s = ffi.string(buf, tonumber(n))
                    out_len = out_len + #s
                    if out_len <= commands.MONITORS_LIMIT + 1 then
                        out_chunks[#out_chunks + 1] = s
                    end
                elseif n == 0 or (n < 0 and ffi.errno() ~= EAGAIN and ffi.errno() ~= EINTR) then
                    out_open = false
                end
            end
            if err_open then
                local n = ffi.C.read(err_pipe[0], buf, 4096)
                if n > 0 then
                    local s = ffi.string(buf, tonumber(n))
                    err_len = err_len + #s
                    if err_len <= commands.MONITORS_LIMIT + 1 then
                        err_chunks[#err_chunks + 1] = s
                    end
                elseif n == 0 or (n < 0 and ffi.errno() ~= EAGAIN and ffi.errno() ~= EINTR) then
                    err_open = false
                end
            end
        end
    end

    ffi.C.close(out_pipe[0])
    ffi.C.close(err_pipe[0])
    local status = ffi.new("int[1]")
    while ffi.C.waitpid(pid, status, 0) < 0 and ffi.errno() == EINTR do end
    local exit_code = bit.rshift(bit.band(status[0], 0xff00), 8)
    if out_len > commands.MONITORS_LIMIT or err_len > commands.MONITORS_LIMIT then
        return { args = argv, returncode = 1, stdout = "", stderr = "capped\n" }
    end
    return {
        args = argv,
        returncode = exit_code,
        stdout = table.concat(out_chunks),
        stderr = table.concat(err_chunks),
    }
end

function M.run(operation, payload, opts)
    if not M.READS[operation] and not M.MUTATIONS[operation] then
        cmd_error("operation")
    end
    local argv = M.argv_for(operation, payload)
    if M.MUTATIONS[operation] and not M.live_actions() then
        return { args = argv, returncode = 0, stdout = "recorded\n", stderr = "" }
    end
    local base = M.DEADLINES[operation] or 2.0
    local timeout = opts and opts.timeout
    local deadline = timeout ~= nil and math.min(base, timeout) or base
    local sock = M.tam_pane_socket()
    if sock ~= "" then
        return run_tam_pane(sock, operation, payload, deadline)
    end
    if operation == "desktop-state" or operation == "desktop-cycle" then
        return { args = argv, returncode = 1, stdout = "", stderr = "tam-pane required\n" }
    end
    local result = exec_subprocess(argv, M.closed_env(), deadline)
    if #(result.stdout or "") > commands.MONITORS_LIMIT or #(result.stderr or "") > commands.MONITORS_LIMIT then
        return { args = argv, returncode = 1, stdout = "", stderr = "capped\n" }
    end
    return result
end

local NO_PAYLOAD_OPS = {
    ["desktop-state"] = true, ["desktop-cycle"] = true,
    reload = true, binds = true, devices = true, monitors = true,
    ["monitors-all"] = true, workspaces = true, ["active-workspace"] = true,
    ["config-errors"] = true, rollinglog = true,
}
local SINGLE_ARG_OPS = {
    ["focus-workspace"] = true, ["focus-workspace-fallback"] = true,
    ["focus-output"] = true, ["focus-output-fallback"] = true,
    ["move-workspace"] = true,
}
local MULTI_ARG_OPS = {
    ["select-output-workspace"] = true, dpms = true, ["dpms-fallback"] = true,
    ["move-window"] = true, ["move-window-fallback"] = true,
    ["move-workspace-fallback"] = true, ["monitor-rule"] = true,
}

function M.main(argv)
    local idx = 1
    local timeout_opt = nil
    if argv[idx] == "--timeout" then
        timeout_opt = tonumber(argv[idx + 1])
        if not timeout_opt or timeout_opt <= 0 then
            io.stderr:write("rejected\n")
            return 2
        end
        idx = idx + 2
    end
    local operation = argv[idx]
    if not operation then
        io.stderr:write("compositor operation required\n")
        return 2
    end

    local ok, result = pcall(function()
        local payload = nil
        if NO_PAYLOAD_OPS[operation] then
            payload = nil
        elseif SINGLE_ARG_OPS[operation] then
            payload = argv[idx + 1]
        elseif MULTI_ARG_OPS[operation] then
            payload = {}
            for i = idx + 1, #argv do
                payload[#payload + 1] = argv[i]
            end
        elseif operation == "batch" then
            local raw = argv[idx + 1]
            if not raw then cmd_error("batch") end
            local decoded = commands.json_decode(raw)
            if type(decoded) ~= "table" then cmd_error("batch") end
            payload = decoded
        else
            cmd_error("operation")
        end
        return M.run(operation, payload, timeout_opt and { timeout = timeout_opt } or nil)
    end)

    if not ok then
        if type(result) == "table" and result.kind == "CompositorCommandError" then
            io.stderr:write("rejected\n")
            return 2
        elseif type(result) == "table" and result.kind == "TimeoutExpired" then
            io.stderr:write("deadline\n")
            return 1
        end
        io.stderr:write(tostring(result) .. "\n")
        return 1
    end

    if result.stdout and result.stdout ~= "" then
        io.stdout:write(result.stdout)
    end
    if result.stderr and result.stderr ~= "" then
        io.stderr:write(result.stderr)
    end
    return result.returncode or 0
end

if is_main then
    os.exit(M.main(arg))
end

return M
