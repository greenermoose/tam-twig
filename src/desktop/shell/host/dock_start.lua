#!/usr/bin/lua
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

function M.shell_version(shell)
    shell = shell or SHELL
    local share_tam = dirname(shell)
    local share = dirname(share_tam)
    if basename(share_tam) == "tamlinux" and basename(share) == "share" then
        local bundle_path = dirname(share) .. "/BUNDLE"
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
    local source = dirname(share_tam) .. "/VERSION"
    if not is_file(source) then
        source = dirname(dirname(share_tam)) .. "/VERSION"
    end
    local target = exists_or_symlink(packaged) and packaged or source
    local data = read_file(target)
    if not data then return "unknown" end
    return (data:gsub("^%s+", ""):gsub("%s+$", ""))
end

function M.shell_version_notes(shell)
    shell = shell or SHELL
    local packaged = dirname(shell) .. "/version-notes.txt"
    return is_file(packaged) and packaged or ""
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

function M.initialize_defaults(env)
    if (not env.HOME or env.HOME == "") and (not env.XDG_CONFIG_HOME or env.XDG_CONFIG_HOME == "") then
        error("HOME or XDG_CONFIG_HOME is required for mutable defaults", 0)
    end
    local config = M.config_home(env) .. "/tamlinux/shell"
    local layout = (env.TAMLINUX_BAR_LAYOUT and env.TAMLINUX_BAR_LAYOUT ~= "")
        and env.TAMLINUX_BAR_LAYOUT or (config .. "/layout.json")
    local defaults = {
        { config .. "/settings.json", '{"version": 1, "entries": {}}\n' },
        { layout, nil },
    }
    for _, item in ipairs(defaults) do
        if item[1]:sub(1, 1) ~= "/" then
            error("Mutable default destinations must be absolute", 0)
        end
    end
    for _, item in ipairs(defaults) do
        local target, contents = item[1], item[2]
        if not exists_or_symlink(target) then
            if contents == nil then
                local src = M.default_layout(env)
                local data, err = read_file(src)
                if not data then
                    error("unable to read default dock layout " .. src .. ": " .. tostring(err), 0)
                end
                contents = data
            end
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
            local w_ok, w_err = pcall(function()
                local wrote, err2 = write_all(fd, contents)
                if not wrote then error("write failed: " .. err2, 0) end
                if C.fsync(fd) ~= 0 then
                    error("fsync failed: " .. ffi.string(C.strerror(ffi.errno())), 0)
                end
                C.close(fd)
                fd = -1
                if C.link(temp_path, target) ~= 0 then
                    local lerr = ffi.errno()
                    if lerr ~= EEXIST then
                        error("link failed: " .. ffi.string(C.strerror(lerr)), 0)
                    end
                end
            end)
            if fd >= 0 then C.close(fd) end
            C.unlink(temp_path)
            if not w_ok then error(w_err, 0) end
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
    env.TAMLINUX_VERSION = M.shell_version()
    local notes = M.shell_version_notes()
    if notes ~= "" then env.TAMLINUX_VERSION_NOTES = notes end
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
