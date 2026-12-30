#!/usr/bin/lua5.5
-- SPDX-License-Identifier: GPL-3.0-or-later
-- Start the native tam-dock bar, menu, and panels in the graphical session.

local _h = os.getenv("HOME") or ""; package.cpath = (_h ~= "" and (_h .. "/.local/lib/lua/5.5/?.so;") or "") .. "/usr/lib/lua/5.5/?.so;" .. package.cpath
local ffi = require("ffi")

ffi.cdef[[
typedef int64_t ssize_t;
typedef uint32_t mode_t;
typedef struct __dirstream DIR;

extern char **environ;

char *realpath(const char *path, char *resolved_path);
void free(void *ptr);
int access(const char *pathname, int mode);
ssize_t readlink(const char *pathname, char *buf, size_t bufsiz);
DIR *opendir(const char *name);
int closedir(DIR *dirp);
int mkdir(const char *pathname, mode_t mode);
int mkstemp(char *template);
ssize_t write(int fd, const void *buf, size_t count);
int fsync(int fd);
int close(int fd);
int link(const char *oldpath, const char *newpath);
int rename(const char *oldpath, const char *newpath);
int unlink(const char *pathname);
int execve(const char *pathname, char *const argv[], char *const envp[]);
char *strerror(int errnum);
]]

local C = ffi.C
local F_OK = 0
local X_OK = 1
local EEXIST = 17

local M = {}

local function dirname(path)
    if not path or path == "" then return "." end
    local clean = path:gsub("/+$", "")
    if clean == "" then return "/" end
    local dir = clean:match("^(.*)/[^/]+$")
    if not dir then return "." end
    if dir == "" then return "/" end
    return dir
end

local function basename(path)
    if not path or path == "" then return "" end
    local clean = path:gsub("/+$", "")
    if clean == "" then return "/" end
    return clean:match("([^/]+)$") or clean
end

local function resolve_path(path)
    local p = C.realpath(path, nil)
    if p == nil then return path end
    local s = ffi.string(p)
    C.free(p)
    return s
end

local function is_symlink(path)
    local buf = ffi.new("char[1]")
    return C.readlink(path, buf, 1) >= 0
end

local function exists_or_symlink(path)
    return C.access(path, F_OK) == 0 or is_symlink(path)
end

local function is_dir(path)
    local d = C.opendir(path)
    if d ~= nil then
        C.closedir(d)
        return true
    end
    return false
end

local function is_file(path)
    return C.access(path, F_OK) == 0 and not is_dir(path)
end

local function is_executable_file(path)
    return C.access(path, X_OK) == 0 and not is_dir(path)
end

local function read_file(path)
    local f, err = io.open(path, "rb")
    if not f then return nil, err end
    local data = f:read("*a")
    f:close()
    return data
end

local function mkdirp(path, mode)
    if path == "" or path == "/" or is_dir(path) then return true end
    local parent = dirname(path)
    if parent ~= path and parent ~= "." then
        local ok, err = mkdirp(parent, mode)
        if not ok then return nil, err end
    end
    if C.mkdir(path, mode) ~= 0 then
        local err = ffi.errno()
        if err ~= EEXIST or not is_dir(path) then
            return nil, ("mkdir %s: %s"):format(path, ffi.string(C.strerror(err)))
        end
    end
    return true
end

local function write_all(fd, data)
    local total = #data
    local ptr = ffi.cast("const char *", data)
    local off = 0
    while off < total do
        local n = tonumber(C.write(fd, ptr + off, total - off))
        if n <= 0 then
            return nil, ffi.string(C.strerror(ffi.errno()))
        end
        off = off + n
    end
    return true
end

local function script_paths()
    local src = debug.getinfo(1, "S").source
    if src and src:sub(1, 1) == "@" then
        local resolved = resolve_path(src:sub(2))
        local host = dirname(resolved)
        return host, dirname(host)
    end
    return ".", "."
end

local HOST, SHELL = script_paths()

local function current_env()
    local env = {}
    local ep = C.environ
    if ep == nil then return env end
    local i = 0
    while ep[i] ~= nil do
        local entry = ffi.string(ep[i])
        local k, v = entry:match("^([^=]*)=(.*)$")
        if k then env[k] = v end
        i = i + 1
    end
    return env
end

function M.config_home(env)
    local xdg = env.XDG_CONFIG_HOME
    if xdg and xdg ~= "" then return xdg end
    return (env.HOME or "") .. "/.config"
end

function M.state_home(env)
    local xdg = env.XDG_STATE_HOME
    if xdg and xdg ~= "" then return xdg end
    if env.HOME and env.HOME ~= "" then return env.HOME .. "/.local/state" end
    return nil
end

M.SYSTEM_SHARE_ROOTS = {
    "/usr/share/tamlinux",
    "/usr/lib/tamlinux/current/share/tamlinux",
}

local function is_installed_share(share_tam)
    return basename(share_tam) == "tamlinux" and basename(dirname(share_tam)) == "share"
end

local function read_trimmed_version(path)
    local data = read_file(path)
    if not data then return nil end
    local trimmed = (data:gsub("^%s+", ""):gsub("%s+$", ""))
    return trimmed ~= "" and trimmed or nil
end

local function read_version_in_share(share_tam)
    if is_installed_share(share_tam) then
        local bundle_path = dirname(dirname(share_tam)) .. "/BUNDLE"
        local text = read_file(bundle_path)
        if text then
            local values = {}
            for line in text:gmatch("[^\r\n]+") do
                if line ~= "" and line:sub(1, 1) ~= "#" then
                    local k, v = line:match("^([^ ]+) (.*)$")
                    if k == "format" or k == "name" or k == "version" then
                        values[k] = v
                    end
                end
            end
            local ver = values.version or ""
            if values.format == "1" and values.name == "tamlinux"
                and #ver >= 1 and #ver <= 100
                and ver:match("^[A-Za-z0-9][A-Za-z0-9._+-]*$") then
                return ver
            end
        end
    end
    local packaged = share_tam .. "/version"
    if exists_or_symlink(packaged) then
        local ver = read_trimmed_version(packaged)
        if ver then return ver end
    end
    local source = dirname(share_tam) .. "/VERSION"
    if not is_file(source) then
        source = dirname(dirname(share_tam)) .. "/VERSION"
    end
    return read_trimmed_version(source)
end

-- Select a delivery once. Older component installs put the stem version
-- in the local share with cultivar Development and no delivery notes.
local function delivery(shell, system_roots)
    local share = dirname(shell or SHELL)
    local function metadata(root)
        local version = read_version_in_share(root)
        if not version then return end
        local notes = root .. "/version-notes.txt"
        return version, is_file(notes) and notes or ""
    end
    local version, notes = metadata(share)
    if is_installed_share(share) then
        if notes == "" and read_trimmed_version(share .. "/cultivar") == "Development"
            and not is_file(dirname(dirname(share)) .. "/BUNDLE") then
            version = nil
        end
        if not version then
            for _, root in ipairs(system_roots or M.SYSTEM_SHARE_ROOTS) do
                if root ~= share then
                    local v, n = metadata(root)
                    if v then return v, n end
                end
            end
        end
    end
    return version or "unknown", notes or ""
end

function M.shell_version(shell, system_roots)
    return (delivery(shell, system_roots))
end

function M.shell_version_notes(shell, system_roots)
    local _, notes = delivery(shell, system_roots)
    return notes
end

function M.default_layout(env)
    env = env or {}
    local override = env.TAMLINUX_DEFAULT_BAR_LAYOUT
    if override and override ~= "" then
        if override:sub(1, 1) ~= "/" then
            error("TAMLINUX_DEFAULT_BAR_LAYOUT must be absolute", 0)
        end
        return override
    end
    local installed = HOST .. "/dock-layout.json"
    if is_file(installed) then return installed end
    -- A tam-twig source checkout (src/desktop/shell/host) keeps it in data/ (D303).
    local checkout = dirname(dirname(dirname(SHELL))) .. "/data/dock-layout.json"
    if is_file(checkout) then return checkout end
    return installed
end

local KNOWN_STOCK_SIGNATURES = {
    -- Pre-Glance stock layouts (tam-twig 0.4.x before W140 / 0.4.92).
    ["fred.clock|fred.workspaces|tamlinux.indicators,fred.tamversion,fred.clock,tamlinux.keyboard-layout,fred.weather,fred.tides|tamlinux.tray,fred.agents,tamlinux.bluetooth,tamlinux.network,tamlinux.audio,fred.keyboard,fred.monitor,fred.sysinfo"] = true,
    ["fred.clock|fred.workspaces|tamlinux.indicators,fred.tamversion,fred.clock,tamlinux.keyboard-layout,fred.weather,fred.tides|tamlinux.tray,tamlinux.notifications,fred.agents,tamlinux.bluetooth,tamlinux.network,tamlinux.audio,fred.keyboard,fred.monitor,fred.sysinfo"] = true,
}

local JSON_NULL = {}

local function parse_json(text)
    if type(text) ~= "string" then return nil end
    local i, n = 1, #text
    local function skip()
        while i <= n do
            local b = text:byte(i)
            if b == 32 or b == 9 or b == 10 or b == 13 then i = i + 1 else break end
        end
    end
    local parse_value
    local function parse_string()
        i = i + 1
        local out = {}
        while i <= n do
            local c = text:sub(i, i)
            if c == '"' then i = i + 1; return table.concat(out) end
            if c == "\\" then
                i = i + 1
                if i > n then return nil end
                local e = text:sub(i, i)
                if e == '"' or e == "\\" or e == "/" then out[#out + 1] = e; i = i + 1
                elseif e == "b" then out[#out + 1] = "\b"; i = i + 1
                elseif e == "f" then out[#out + 1] = "\f"; i = i + 1
                elseif e == "n" then out[#out + 1] = "\n"; i = i + 1
                elseif e == "r" then out[#out + 1] = "\r"; i = i + 1
                elseif e == "t" then out[#out + 1] = "\t"; i = i + 1
                elseif e == "u" then
                    local hex = text:sub(i + 1, i + 4)
                    if not hex:match("^[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]$") then return nil end
                    out[#out + 1] = utf8.char(tonumber(hex, 16))
                    i = i + 5
                else return nil end
            else
                if text:byte(i) < 32 then return nil end
                out[#out + 1] = c
                i = i + 1
            end
        end
        return nil
    end
    local function parse_array()
        i = i + 1
        local arr = {}
        skip()
        if text:sub(i, i) == "]" then i = i + 1; return arr end
        while true do
            local v = parse_value()
            if v == nil then return nil end
            arr[#arr + 1] = v
            skip()
            local c = text:sub(i, i)
            if c == "]" then i = i + 1; return arr end
            if c ~= "," then return nil end
            i = i + 1
        end
    end
    local function parse_object()
        i = i + 1
        local obj = {}
        skip()
        if text:sub(i, i) == "}" then i = i + 1; return obj end
        while true do
            skip()
            if text:sub(i, i) ~= '"' then return nil end
            local k = parse_string()
            if k == nil then return nil end
            skip()
            if text:sub(i, i) ~= ":" then return nil end
            i = i + 1
            local v = parse_value()
            if v == nil then return nil end
            obj[k] = v
            skip()
            local c = text:sub(i, i)
            if c == "}" then i = i + 1; return obj end
            if c ~= "," then return nil end
            i = i + 1
        end
    end
    parse_value = function()
        skip()
        local c = text:sub(i, i)
        if c == '"' then return parse_string()
        elseif c == "{" then return parse_object()
        elseif c == "[" then return parse_array()
        elseif text:sub(i, i + 3) == "true" then i = i + 4; return true
        elseif text:sub(i, i + 4) == "false" then i = i + 5; return false
        elseif text:sub(i, i + 3) == "null" then i = i + 4; return JSON_NULL
        else
            local num = text:match("^-?%d+%.?%d*[eE]?[+-]?%d*", i)
            if not num or num == "" then return nil end
            local v = tonumber(num)
            if not v then return nil end
            i = i + #num
            return v
        end
    end
    local val = parse_value()
    if val == nil then return nil end
    skip()
    if i <= n then return nil end
    return val
end

local function layout_signature(doc)
    if type(doc) ~= "table" or type(doc.layout) ~= "table" then return nil end
    for k in pairs(doc) do
        if k ~= "centerAnchor" and k ~= "layout" and k ~= "position" and k ~= "transparent" then
            return nil
        end
    end
    if doc.centerAnchor ~= nil and type(doc.centerAnchor) ~= "string" then return nil end
    if doc.position ~= nil and type(doc.position) ~= "string" then return nil end
    if doc.transparent ~= nil and type(doc.transparent) ~= "boolean" then return nil end
    for k in pairs(doc.layout) do
        if k ~= "left" and k ~= "center" and k ~= "right" then return nil end
    end
    local groups = {}
    for _, name in ipairs({ "left", "center", "right" }) do
        local entries = doc.layout[name]
        if entries == nil then
            groups[#groups + 1] = ""
        elseif type(entries) ~= "table" then
            return nil
        else
            local ids = {}
            for idx, entry in ipairs(entries) do
                if type(entry) ~= "table" or type(entry.id) ~= "string" then return nil end
                for ek in pairs(entry) do
                    if ek ~= "id" then return nil end
                end
                ids[idx] = entry.id
            end
            for ek in pairs(entries) do
                if type(ek) ~= "number" or ek < 1 or ek > #ids then return nil end
            end
            groups[#groups + 1] = table.concat(ids, ",")
        end
    end
    return (doc.centerAnchor or "") .. "|" .. table.concat(groups, "|")
end

local function json_string(s)
    return '"' .. s:gsub('[\\"\b\f\n\r\t]', {
        ["\\"] = "\\\\", ['"'] = '\\"', ["\b"] = "\\b",
        ["\f"] = "\\f", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t",
    }) .. '"'
end

local function merge_user_layout_fields(stock_text, cur_doc)
    local extras = {}
    if type(cur_doc.position) == "string" then
        extras[#extras + 1] = '"position": ' .. json_string(cur_doc.position)
    end
    if type(cur_doc.transparent) == "boolean" then
        extras[#extras + 1] = '"transparent": ' .. (cur_doc.transparent and "true" or "false")
    end
    if #extras == 0 then return stock_text end
    local head, rest = stock_text:match("^(%s*{%s*\n)(.*)$")
    if head then
        local indent = rest:match("^([ \t]+)") or "  "
        local lines = {}
        for _, field in ipairs(extras) do
            lines[#lines + 1] = indent .. field .. ",\n"
        end
        return head .. table.concat(lines) .. rest
    end
    local chead, crest = stock_text:match("^(%s*{)(.*)$")
    if chead then
        return chead .. table.concat(extras, ", ") .. ", " .. crest
    end
    return stock_text
end

local function write_atomic(target, contents, replace)
    local parent = dirname(target)
    local ok, err = mkdirp(parent, tonumber("700", 8))
    if not ok then error(err, 0) end
    local tmpl_str = parent .. "/.tamlinux-default-XXXXXX"
    local tmpl = ffi.new("char[?]", #tmpl_str + 1, tmpl_str)
    local fd = C.mkstemp(tmpl)
    if fd < 0 then
        error("mkstemp failed: " .. ffi.string(C.strerror(ffi.errno())), 0)
    end
    local temp_path = ffi.string(tmpl)
    local moved = false
    local w_ok, w_err = pcall(function()
        local wrote, err2 = write_all(fd, contents)
        if not wrote then error("write failed: " .. err2, 0) end
        if C.fsync(fd) ~= 0 then
            error("fsync failed: " .. ffi.string(C.strerror(ffi.errno())), 0)
        end
        C.close(fd)
        fd = -1
        if replace then
            if C.rename(temp_path, target) ~= 0 then
                error("rename failed: " .. ffi.string(C.strerror(ffi.errno())), 0)
            end
            moved = true
        elseif C.link(temp_path, target) ~= 0 then
            local lerr = ffi.errno()
            if lerr ~= EEXIST then
                error("link failed: " .. ffi.string(C.strerror(lerr)), 0)
            end
        end
    end)
    if fd >= 0 then C.close(fd) end
    if not moved then C.unlink(temp_path) end
    if not w_ok then error(w_err, 0) end
end

local function record_stock_signature(sig_path, sig)
    if not sig_path or not sig then return end
    local existing = read_file(sig_path)
    if existing and existing:gsub("%s+$", "") == sig then return end
    pcall(write_atomic, sig_path, sig .. "\n", true)
end

function M.initialize_defaults(env)
    if (not env.HOME or env.HOME == "") and (not env.XDG_CONFIG_HOME or env.XDG_CONFIG_HOME == "") then
        error("HOME or XDG_CONFIG_HOME is required for mutable defaults", 0)
    end
    local config = M.config_home(env) .. "/tamlinux/shell"
    local layout = (env.TAMLINUX_BAR_LAYOUT and env.TAMLINUX_BAR_LAYOUT ~= "")
        and env.TAMLINUX_BAR_LAYOUT or (config .. "/layout.json")
    local settings = config .. "/settings.json"
    for _, target in ipairs({ settings, layout }) do
        if target:sub(1, 1) ~= "/" then
            error("Mutable default destinations must be absolute", 0)
        end
    end
    if not exists_or_symlink(settings) then
        write_atomic(settings, '{"version": 1, "entries": {}}\n', false)
    end
    local state = M.state_home(env)
    local sig_path = state and (state .. "/tamlinux/shell/stock-layout.sig") or nil
    if not exists_or_symlink(layout) then
        local src = M.default_layout(env)
        local data, err = read_file(src)
        if not data then
            error("unable to read default dock layout " .. src .. ": " .. tostring(err), 0)
        end
        write_atomic(layout, data, false)
        record_stock_signature(sig_path, layout_signature(parse_json(data)))
    elseif not is_symlink(layout) then
        local stock_text = read_file(M.default_layout(env))
        local stock_sig = stock_text and layout_signature(parse_json(stock_text)) or nil
        local cur_text = read_file(layout)
        local cur_doc = cur_text and parse_json(cur_text) or nil
        local cur_sig = cur_doc and layout_signature(cur_doc) or nil
        if stock_sig and cur_sig then
            if cur_sig == stock_sig then
                record_stock_signature(sig_path, stock_sig)
            else
                local saved = sig_path and read_file(sig_path) or nil
                local saved_sig = saved and saved:gsub("%s+$", "") or nil
                if KNOWN_STOCK_SIGNATURES[cur_sig] or (saved_sig and saved_sig == cur_sig) then
                    write_atomic(layout, merge_user_layout_fields(stock_text, cur_doc), true)
                    record_stock_signature(sig_path, stock_sig)
                end
            end
        end
    end
end

function M.resolve_dock(env)
    env = env or current_env()
    local selected = env.TAMLINUX_DOCK
    if selected and selected ~= "" then return selected end
    local path_env = env.PATH or ""
    for dir in path_env:gmatch("[^:]+") do
        local candidate = (dir == "" and "." or dir) .. "/tam-dock"
        if is_executable_file(candidate) then return candidate end
    end
    return nil, "tam-dock not found; set TAMLINUX_DOCK or install tam-dock on PATH"
end

function M.dock_environment(environ)
    local env = {}
    for k, v in pairs(environ) do
        if k:sub(1, 8) ~= "OMARCHY_" then env[k] = v end
    end
    local version, notes = delivery()
    env.TAMLINUX_VERSION = version
    env.TAMLINUX_VERSION_NOTES = notes ~= "" and notes or nil
    local config = M.config_home(env)
    if not env.TAMLINUX_BAR_LAYOUT or env.TAMLINUX_BAR_LAYOUT == "" then
        env.TAMLINUX_BAR_LAYOUT = config .. "/tamlinux/shell/layout.json"
    end
    if not env.TAMLINUX_BAR_EXCLUSIVE or env.TAMLINUX_BAR_EXCLUSIVE == "" then
        env.TAMLINUX_BAR_EXCLUSIVE = "1"
    end
    if not env.TAMLINUX_OUTPUT or env.TAMLINUX_OUTPUT == "" then
        env.TAMLINUX_OUTPUT = "all"
    end
    local menu_default = dirname(SHELL) .. "/menu/default.jsonc"
    if is_file(menu_default) and (not env.TAMLINUX_MENU_DEFAULT or env.TAMLINUX_MENU_DEFAULT == "") then
        env.TAMLINUX_MENU_DEFAULT = menu_default
    end
    return env
end

local function exec_dock(dock_bin, env)
    local argv = ffi.new("const char *[3]", dock_bin, "--menu-control", nil)
    local keys = {}
    for k in pairs(env) do keys[#keys + 1] = k end
    table.sort(keys)
    local entries = {}
    local envp = ffi.new("const char *[?]", #keys + 1)
    for i, k in ipairs(keys) do
        entries[i] = k .. "=" .. tostring(env[k])
        envp[i - 1] = entries[i]
    end
    envp[#keys] = nil
    C.execve(dock_bin, ffi.cast("char *const *", argv), ffi.cast("char *const *", envp))
    return ffi.string(C.strerror(ffi.errno()))
end

function M.main(environ)
    local env = M.dock_environment(environ or current_env())
    local dock_bin, missing = M.resolve_dock(env)
    if not dock_bin then
        io.stderr:write("tamlinux-dock: ", missing, "\n")
        return 3
    end
    if dock_bin:sub(1, 1) ~= "/" then
        io.stderr:write("tamlinux-dock: selected tam-dock executable must be absolute\n")
        return 2
    end
    local ok, err = pcall(M.initialize_defaults, env)
    if not ok then
        io.stderr:write("tamlinux-dock: ", tostring(err), "\n")
        return 1
    end
    local exec_err = exec_dock(dock_bin, env)
    io.stderr:write("tamlinux-dock: exec ", dock_bin, ": ", exec_err, "\n")
    return 1
end

local is_main = not pcall(debug.getlocal, 4, 1)
if is_main then
    os.exit(M.main())
end

return M
