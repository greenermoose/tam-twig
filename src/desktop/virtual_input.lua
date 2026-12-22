--- Wayland virtual keyboard and pointer synthesis for Tamlinux desktop
--- tests. tam-moon FFI port of virtual_input.py: connects via
--- libwayland-client.so.0, binds zwp_virtual_keyboard_manager_v1 (uploading
--- the real active XKB keymap compiled via libxkbcommon.so.0) and
--- zwlr_virtual_pointer_manager_v1. Dual emergency stop: Meta+Shift+Escape
--- sentinel plus physical-mouse-grab detection (default 25 px).
local ffi = require("ffi")

local M = {}

M.WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 = 1
M.WL_KEYBOARD_KEY_STATE_RELEASED = 0
M.WL_KEYBOARD_KEY_STATE_PRESSED = 1
M.WL_POINTER_BUTTON_STATE_RELEASED = 0
M.WL_POINTER_BUTTON_STATE_PRESSED = 1
M.WL_POINTER_AXIS_VERTICAL_SCROLL = 0
M.WL_POINTER_AXIS_HORIZONTAL_SCROLL = 1
M.WL_POINTER_AXIS_SOURCE_WHEEL = 0
M.BTN_LEFT = 272
M.BTN_RIGHT = 273
M.BTN_MIDDLE = 274
M.BUTTON_CODES = {
  left = 272, lmb = 272, ["mouse:272"] = 272,
  right = 273, rmb = 273, ["mouse:273"] = 273,
  middle = 274, mmb = 274, ["mouse:274"] = 274,
}
M.MOD_SHIFT = 1
M.MOD_CAPS = 2
M.MOD_CTRL = 4
M.MOD_ALT = 8
M.MOD_NUM = 16
M.MOD_META = 64

M.EVDEV_KEYS = {
  ESC = 1, ESCAPE = 1,
  ["1"] = 2, ["2"] = 3, ["3"] = 4, ["4"] = 5, ["5"] = 6, ["6"] = 7,
  ["7"] = 8, ["8"] = 9, ["9"] = 10, ["0"] = 11,
  MINUS = 12, EQUAL = 13, BACKSPACE = 14, TAB = 15,
  Q = 16, W = 17, E = 18, R = 19, T = 20, Y = 21, U = 22, I = 23,
  O = 24, P = 25, LEFTBRACE = 26, BRACKETLEFT = 26,
  RIGHTBRACE = 27, BRACKETRIGHT = 27, ENTER = 28, RETURN = 28,
  LEFTCTRL = 29, CTRL = 29, CONTROL = 29,
  A = 30, S = 31, D = 32, F = 33, G = 34, H = 35, J = 36, K = 37,
  L = 38, SEMICOLON = 39, APOSTROPHE = 40, GRAVE = 41,
  LEFTSHIFT = 42, SHIFT = 42, BACKSLASH = 43,
  Z = 44, X = 45, C = 46, V = 47, B = 48, N = 49, M = 50,
  COMMA = 51, PERIOD = 52, DOT = 52, SLASH = 53, RIGHTSHIFT = 54,
  KPASTERISK = 55, LEFTALT = 56, ALT = 56, SPACE = 57, CAPSLOCK = 58,
  F1 = 59, F2 = 60, F3 = 61, F4 = 62, F5 = 63, F6 = 64, F7 = 65,
  F8 = 66, F9 = 67, F10 = 68, NUMLOCK = 69, SCROLLLOCK = 70,
  KP_7 = 71, KP7 = 71, KP_8 = 72, KP8 = 72, KP_9 = 73, KP9 = 73,
  KPMINUS = 74, KP_4 = 75, KP4 = 75, KP_5 = 76, KP5 = 76,
  KP_6 = 77, KP6 = 77, KPPLUS = 78, KP_1 = 79, KP1 = 79,
  KP_2 = 80, KP2 = 80, KP_3 = 81, KP3 = 81, KP_0 = 82, KP0 = 82,
  KPDOT = 83, F11 = 87, F12 = 88, KPENTER = 96, RIGHTCTRL = 97,
  KPSLASH = 98, SYSRQ = 99, PRINT = 99, RIGHTALT = 100,
  HOME = 102, UP = 103, PAGEUP = 104, PRIOR = 104,
  LEFT = 105, RIGHT = 106, END = 107, DOWN = 108,
  PAGEDOWN = 109, NEXT = 109, INSERT = 110, DELETE = 111,
  MUTE = 113, VOLUMEDOWN = 114, VOLUMEUP = 115, POWER = 116,
  PAUSE = 119, LEFTMETA = 125, META = 125, SUPER = 125, WIN = 125,
  RIGHTMETA = 126,
}

local EV = M.EVDEV_KEYS
M.MODIFIER_SPECS = {
  SHIFT = { EV.LEFTSHIFT, 1 }, LEFTSHIFT = { EV.LEFTSHIFT, 1 },
  RIGHTSHIFT = { EV.RIGHTSHIFT, 1 },
  CTRL = { EV.LEFTCTRL, 4 }, CONTROL = { EV.LEFTCTRL, 4 },
  LEFTCTRL = { EV.LEFTCTRL, 4 }, RIGHTCTRL = { EV.RIGHTCTRL, 4 },
  ALT = { EV.LEFTALT, 8 }, LEFTALT = { EV.LEFTALT, 8 },
  RIGHTALT = { EV.RIGHTALT, 8 },
  META = { EV.LEFTMETA, 64 }, SUPER = { EV.LEFTMETA, 64 },
  WIN = { EV.LEFTMETA, 64 }, LOGO = { EV.LEFTMETA, 64 },
  MOD4 = { EV.LEFTMETA, 64 }, LEFTMETA = { EV.LEFTMETA, 64 },
  RIGHTMETA = { EV.RIGHTMETA, 64 },
}

-- US layout character -> {key_name, needs_shift}
M.CHAR_TO_KEY = {
  [" "] = { "SPACE", false }, ["\n"] = { "RETURN", false },
  ["\t"] = { "TAB", false }, ["-"] = { "MINUS", false },
  ["_"] = { "MINUS", true }, ["="] = { "EQUAL", false },
  ["+"] = { "EQUAL", true }, ["["] = { "LEFTBRACE", false },
  ["{"] = { "LEFTBRACE", true }, ["]"] = { "RIGHTBRACE", false },
  ["}"] = { "RIGHTBRACE", true }, ["\\"] = { "BACKSLASH", false },
  ["|"] = { "BACKSLASH", true }, [";"] = { "SEMICOLON", false },
  [":"] = { "SEMICOLON", true }, ["'"] = { "APOSTROPHE", false },
  ['"'] = { "APOSTROPHE", true }, ["`"] = { "GRAVE", false },
  ["~"] = { "GRAVE", true }, [","] = { "COMMA", false },
  ["<"] = { "COMMA", true }, ["."] = { "PERIOD", false },
  [">"] = { "PERIOD", true }, ["/"] = { "SLASH", false },
  ["?"] = { "SLASH", true }, ["!"] = { "1", true },
  ["@"] = { "2", true }, ["#"] = { "3", true },
  ["$"] = { "4", true }, ["%"] = { "5", true },
  ["^"] = { "6", true }, ["&"] = { "7", true },
  ["*"] = { "8", true }, ["("] = { "9", true },
  [")"] = { "0", true },
}
for i = 1, #("abcdefghijklmnopqrstuvwxyz") do
  local ch = ("abcdefghijklmnopqrstuvwxyz"):sub(i, i)
  M.CHAR_TO_KEY[ch] = { ch:upper(), false }
  M.CHAR_TO_KEY[ch:upper()] = { ch:upper(), true }
end
for i = 1, #("0123456789") do
  local d = ("0123456789"):sub(i, i)
  M.CHAR_TO_KEY[d] = { d, false }
end

local function fail(name, msg) error({ name = name, message = msg }, 0) end
local function vfail(msg) fail("ValueError", msg) end
M._fail = fail
function M.EmergencyStopError(message)
  return { name = "EmergencyStopError", message = message }
end

ffi.cdef[[
struct timespec_vi { long tv_sec; long tv_nsec; };
int clock_gettime(int clk_id, void *tp);
int getuid(void);
int kill(int pid, int sig);
]]

local libc_path = "libc.so.6"
local function libc()
  return ffi.load(libc_path)
end

local function now_mono()
  local ts = ffi.new("struct timespec_vi")
  libc().clock_gettime(1, ts) -- CLOCK_MONOTONIC = 1
  return tonumber(ts.tv_sec) + tonumber(ts.tv_nsec) / 1e9
end

local function now_wall()
  local ts = ffi.new("struct timespec_vi")
  libc().clock_gettime(0, ts)
  return tonumber(ts.tv_sec) + tonumber(ts.tv_nsec) / 1e9
end
M._now_wall = now_wall

local function sleep_s(seconds)
  if seconds <= 0 then return end
  os.execute("sleep " .. string.format("%.6f", seconds) .. " 2>/dev/null")
end

function M.runtime_state_paths()
  local base = os.getenv("XDG_RUNTIME_DIR")
  if not base or base == "" then
    base = "/tmp/tamlinux-" .. tostring(libc().getuid())
  end
  os.execute("mkdir -p '" .. base:gsub("'", "'\\''") .. "' 2>/dev/null")
  return base .. "/tamlinux-desktop-test.pid",
    base .. "/tamlinux-desktop-test.stop"
end

function M.trigger_emergency_stop(reason)
  reason = reason or "Emergency stop keybinding pressed"
  local pid_path, stop_path = M.runtime_state_paths()
  local f = io.open(stop_path, "wb")
  if f then f:write(reason .. "\n"); f:close() end
  local signaled = false
  local pf = io.open(pid_path, "rb")
  if pf then
    local pid = tonumber(pf:read("*a"))
    pf:close()
    if pid then
      local rc = libc().kill(pid, 10) -- SIGUSR1
      signaled = (rc == 0)
    end
  end
  return signaled
end

function M.resolve_evdev_key(key)
  if type(key) == "number" then
    if key <= 0 or key ~= math.floor(key) then
      vfail("invalid evdev keycode: " .. tostring(key))
    end
    return key
  end
  local token = tostring(key):gsub("^%s+", ""):gsub("%s+$", "")
  if token == "" then vfail("empty key token") end
  if token:sub(1, 5):lower() == "code:" then
    local xkb_code = tonumber(token:sub(6))
    if not xkb_code then vfail("invalid evdev keycode: " .. token) end
    if xkb_code < 8 then vfail("XKB keycode must be >= 8: " .. token) end
    return xkb_code - 8
  end
  local upper = token:upper()
  if M.EVDEV_KEYS[upper] then return M.EVDEV_KEYS[upper] end
  if #token == 1 and M.CHAR_TO_KEY[token] then
    return M.EVDEV_KEYS[M.CHAR_TO_KEY[token][1]]
  end
  vfail("unknown key token: " .. string.format("%q", key))
end

function M.resolve_modifiers(mods)
  local keycodes, mask, seen = {}, 0, {}
  for _, mod in ipairs(mods or {}) do
    local token = tostring(mod):gsub("^%s+", ""):gsub("%s+$", ""):upper()
    if token ~= "" then
      local spec = M.MODIFIER_SPECS[token]
      if not spec then vfail("unknown modifier: " .. string.format("%q", mod)) end
      if not seen[spec[1]] then
        seen[spec[1]] = true; keycodes[#keycodes + 1] = spec[1]
      end
      mask = mask | spec[2]
    end
  end
  return keycodes, mask
end

function M.parse_chord(chord)
  local parts = {}
  for part in tostring(chord):gmatch("[^+]+") do
    local trimmed = part:gsub("^%s+", ""):gsub("%s+$", "")
    if trimmed ~= "" then parts[#parts + 1] = trimmed end
  end
  if #parts == 0 then vfail("empty chord") end
  local mods, key = {}, ""
  for idx, part in ipairs(parts) do
    if M.MODIFIER_SPECS[part:upper()] and idx < #parts then
      mods[#mods + 1] = part:upper()
    else
      key = part
    end
  end
  if key == "" then vfail("chord has no primary key: " .. string.format("%q", chord)) end
  return mods, key
end

function M.interpolate_path(x1, y1, x2, y2, steps)
  steps = math.max(1, math.floor(steps or 6))
  local points = {}
  for i = 1, steps do
    local t = i / steps
    local s = t * t * (3.0 - 2.0 * t)
    local px = math.floor(x1 + (x2 - x1) * s + 0.5)
    local py = math.floor(y1 + (y2 - y1) * s + 0.5)
    if #points == 0 or points[#points][1] ~= px or points[#points][2] ~= py then
      points[#points + 1] = { px, py }
    end
  end
  if #points == 0 or points[#points][1] ~= math.floor(x2)
    or points[#points][2] ~= math.floor(y2) then
    points[#points + 1] = { math.floor(x2), math.floor(y2) }
  end
  return points
end

function M.wl_fixed_from_double(value)
  -- Python round() is banker's rounding; math.floor(x+0.5) matches for the
  -- .5 cases reachable here except exact negative halves, where Python
  -- rounds to even. Mirror that for fidelity.
  local x = tonumber(value) * 256.0
  local fl = math.floor(x)
  local diff = x - fl
  if diff > 0.5 then return fl + 1 end
  if diff < 0.5 then return fl end
  if fl % 2 == 0 then return fl end
  return fl + 1
end

-- Minimal JSON decoder for hyprctl replies.
local JSON_NULL = setmetatable({}, { __tostring = function() return "null" end })
M.JSON_NULL = JSON_NULL
local function json_decode(s)
  local pos, len = 1, #s
  local function ws()
    while pos <= len and s:sub(pos, pos):find("%s") do pos = pos + 1 end
  end
  local parse_value
  local function parse_string()
    pos = pos + 1
    local out = {}
    while pos <= len do
      local c = s:sub(pos, pos)
      if c == '"' then pos = pos + 1; return table.concat(out) end
      if c == '\\' then
        local e = s:sub(pos + 1, pos + 1)
        local map = { ['"'] = '"', ['\\'] = '\\', ['/'] = '/', b = '\b',
          f = '\f', n = '\n', r = '\r', t = '\t' }
        if e == 'u' then
          local cp = tonumber(s:sub(pos + 2, pos + 5), 16) or 0
          pos = pos + 6
          if cp >= 0xD800 and cp <= 0xDBFF and s:sub(pos, pos + 1) == '\\u' then
            local lo = tonumber(s:sub(pos + 2, pos + 5), 16)
            if lo and lo >= 0xDC00 and lo <= 0xDFFF then
              cp = 0x10000 + (cp - 0xD800) * 0x400 + (lo - 0xDC00); pos = pos + 6
            end
          end
          if cp < 0x80 then out[#out + 1] = string.char(cp)
          elseif cp < 0x800 then
            out[#out + 1] = string.char(0xC0 + cp / 64, 0x80 + cp % 64)
          elseif cp < 0x10000 then
            out[#out + 1] = string.char(0xE0 + cp / 4096,
              0x80 + (cp / 64) % 64, 0x80 + cp % 64)
          else
            out[#out + 1] = string.char(0xF0 + cp / 262144,
              0x80 + (cp / 4096) % 64, 0x80 + (cp / 64) % 64, 0x80 + cp % 64)
          end
        elseif map[e] then out[#out + 1] = map[e]; pos = pos + 2
        else error("bad JSON escape", 0) end
      else out[#out + 1] = c; pos = pos + 1 end
    end
    error("unterminated JSON string", 0)
  end
  parse_value = function()
    ws()
    local c = s:sub(pos, pos)
    if c == '"' then return parse_string()
    elseif c == '{' then
      pos = pos + 1; local obj = {}; ws()
      if s:sub(pos, pos) == '}' then pos = pos + 1; return obj end
      while true do
        ws(); local k = parse_string(); ws()
        if s:sub(pos, pos) ~= ':' then error("expected :", 0) end
        pos = pos + 1; obj[k] = parse_value(); ws()
        local d = s:sub(pos, pos)
        if d == ',' then pos = pos + 1
        elseif d == '}' then pos = pos + 1; return obj
        else error("expected , or }", 0) end
      end
    elseif c == '[' then
      pos = pos + 1; local arr = {}; ws()
      if s:sub(pos, pos) == ']' then pos = pos + 1; return arr end
      while true do
        arr[#arr + 1] = parse_value(); ws()
        local d = s:sub(pos, pos)
        if d == ',' then pos = pos + 1
        elseif d == ']' then pos = pos + 1; return arr
        else error("expected , or ]", 0) end
      end
    elseif s:sub(pos, pos + 3) == "true" then pos = pos + 4; return true
    elseif s:sub(pos, pos + 4) == "false" then pos = pos + 5; return false
    elseif s:sub(pos, pos + 3) == "null" then pos = pos + 4; return JSON_NULL
    else
      local num = s:match("^%-?%d+%.?%d*[eE][+%-]?%d+", pos)
        or s:match("^%-?%d+%.?%d*", pos)
      if not num then error("bad JSON value", 0) end
      pos = pos + #num; return tonumber(num)
    end
  end
  return parse_value()
end
M.json_decode = json_decode

local function shell_q(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end

local function run_capture(argv, timeout)
  local outf, errf = os.tmpname(), os.tmpname()
  local parts = { "timeout", "-s", "KILL", tostring(timeout or 3) }
  for _, a in ipairs(argv) do parts[#parts + 1] = shell_q(a) end
  local cmd = table.concat(parts, " ") .. " >" .. shell_q(outf)
    .. " 2>" .. shell_q(errf)
  local st, why, n = os.execute(cmd)
  local code = 0
  if type(st) == "number" then
    code = st >= 256 and math.floor(st / 256) or st
  elseif st == true then
    code = 0
  elseif why == "signal" then
    code = 128 + (n or 0)
  else
    code = n or 1
  end
  local f = io.open(outf, "rb")
  local out = f and f:read("*a") or ""
  if f then f:close() end
  os.remove(outf); os.remove(errf)
  if code ~= 0 then return nil end
  return out
end

-- XKB keymap compilation via libxkbcommon.
ffi.cdef[[
typedef struct xkb_context xkb_context;
typedef struct xkb_keymap xkb_keymap;
struct xkb_rule_names { const char *rules; const char *model;
  const char *layout; const char *variant; const char *options; };
xkb_context *xkb_context_new(int flags);
void xkb_context_unref(xkb_context *context);
xkb_keymap *xkb_keymap_new_from_names(xkb_context *context,
  const struct xkb_rule_names *names, int flags);
char *xkb_keymap_get_as_string(xkb_keymap *keymap, int format);
void xkb_keymap_unref(xkb_keymap *keymap);
void free(void *ptr);
]]

function M.compile_xkb_keymap(rules, model, layout, variant, options)
  rules = rules ~= nil and rules or "evdev"
  model = model ~= nil and model or "pc105"
  layout = layout ~= nil and layout or "us"
  variant = variant or ""
  options = options or ""
  local xkb = ffi.load(os.getenv("TAMLINUX_XKBCOMMON") or "libxkbcommon.so.0")
  local ctx = xkb.xkb_context_new(0)
  if ctx == nil then fail("RuntimeError", "xkb_context_new failed") end
  local ok, result = pcall(function()
    local names = ffi.new("struct xkb_rule_names")
    names.rules = rules ~= "" and rules or nil
    names.model = model ~= "" and model or nil
    names.layout = layout ~= "" and layout or nil
    names.variant = variant ~= "" and variant or nil
    names.options = options ~= "" and options or nil
    local keymap = xkb.xkb_keymap_new_from_names(ctx, names, 0)
    if keymap == nil then
      fail("RuntimeError", string.format(
        "xkb_keymap_new_from_names failed for layout=%q variant=%q",
        layout, variant))
    end
    local ok2, res2 = pcall(function()
      local ptr = xkb.xkb_keymap_get_as_string(
        keymap, M.WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1)
      if ptr == nil then
        fail("RuntimeError", "xkb_keymap_get_as_string returned NULL")
      end
      local raw = ffi.string(ptr)
      ffi.C.free(ffi.cast("void *", ptr))
      return raw
    end)
    xkb.xkb_keymap_unref(keymap)
    if not ok2 then error(res2, 0) end
    return res2
  end)
  xkb.xkb_context_unref(ctx)
  if not ok then error(result, 0) end
  return result .. "\0"
end

function M.detect_active_xkb_config()
  local defaults = { rules = "evdev", model = "pc105", layout = "us",
    variant = "", options = "" }
  local out = run_capture({ "hyprctl", "devices", "-j" }, 3)
  if out then
    local ok, data = pcall(json_decode, out)
    if ok and type(data) == "table" then
      local keyboards = data.keyboards or {}
      local chosen = nil
      for _, k in ipairs(keyboards) do
        if k.main then chosen = k; break end
      end
      chosen = chosen or keyboards[1]
      if chosen then
        for _, field in ipairs({ "rules", "model", "layout", "variant",
          "options" }) do
          local val = chosen[field]
          if type(val) == "string"
            and (val ~= "" or field == "variant" or field == "options") then
            defaults[field] = val
          end
        end
      end
    end
  end
  return defaults
end

-- Wayland protocol definitions (static wl_interface tables).
ffi.cdef[[
typedef long off_t;
typedef long ssize_t;
struct wl_object { void *impl; };
struct wl_message { const char *name; const char *signature;
  const struct wl_interface **types; };
struct wl_interface { const char *name; int version; int method_count;
  const struct wl_message *methods; int event_count;
  const struct wl_message *events; };
extern const struct wl_interface wl_seat_interface;
extern const struct wl_interface wl_output_interface;
extern const struct wl_interface wl_registry_interface;
extern const struct wl_interface wl_callback_interface;
union wl_argument { int32_t i; uint32_t u; int32_t f; const char *s;
  struct wl_object *o; uint32_t n; void *a; int32_t h; };
struct wl_proxy *wl_display_connect(const char *name);
void wl_display_disconnect(struct wl_proxy *display);
int wl_display_roundtrip(struct wl_proxy *display);
int wl_display_flush(struct wl_proxy *display);
uint32_t wl_proxy_get_version(struct wl_proxy *proxy);
void wl_proxy_destroy(struct wl_proxy *proxy);
int wl_proxy_add_listener(struct wl_proxy *proxy, void *implementation, void *data);
struct wl_proxy *wl_proxy_marshal_array_flags(struct wl_proxy *proxy,
  uint32_t opcode, const struct wl_interface *iface, uint32_t version,
  uint32_t flags, union wl_argument *args);
int memfd_create(const char *name, unsigned int flags);
ssize_t write(int fd, const void *buf, size_t count);
off_t lseek(int fd, off_t offset, int whence);
int close(int fd);
]]

local function iface_ptr(p) return ffi.cast("const struct wl_interface *", p) end

local function build_protocols(wl)
  local proto = { _keepalive = {} }
  local function keep(x) proto._keepalive[#proto._keepalive + 1] = x; return x end
  local null_types = keep(ffi.new("const struct wl_interface *[8]"))
  local function messages(list)
    local arr = ffi.new("struct wl_message[?]", #list)
    for i, m in ipairs(list) do
      arr[i - 1].name = m[1]
      arr[i - 1].signature = m[2]
      arr[i - 1].types = m[3]
    end
    return keep(arr)
  end
  local function iface(name, version, method_list)
    local arr = ffi.new("struct wl_interface[1]")
    local it = arr[0]
    it.name = name; it.version = version
    it.method_count = #method_list
    it.methods = messages(method_list)
    it.event_count = 0; it.events = nil
    return keep(arr)
  end
  proto.wl_seat_interface = iface_ptr(wl.wl_seat_interface)
  proto.wl_output_interface = iface_ptr(wl.wl_output_interface)
  proto.wl_registry_interface = iface_ptr(wl.wl_registry_interface)
  proto.wl_callback_interface = iface_ptr(wl.wl_callback_interface)

  local vk_methods = {
    { "keymap", "uhu", null_types }, { "key", "uuu", null_types },
    { "modifiers", "uuuu", null_types }, { "destroy", "", null_types },
  }
  proto.zwp_virtual_keyboard_v1_interface =
    iface("zwp_virtual_keyboard_v1", 1, vk_methods)
  local vkm_types = keep(ffi.new("const struct wl_interface *[?]", 2,
    { proto.wl_seat_interface, proto.zwp_virtual_keyboard_v1_interface }))
  local vkm_methods = {
    { "create_virtual_keyboard", "on", vkm_types },
  }
  proto.zwp_virtual_keyboard_manager_v1_interface =
    iface("zwp_virtual_keyboard_manager_v1", 1, vkm_methods)

  local vp_methods = {
    { "motion", "uff", null_types }, { "motion_absolute", "uuuuu", null_types },
    { "button", "uuu", null_types }, { "axis", "uuf", null_types },
    { "frame", "", null_types }, { "axis_source", "u", null_types },
    { "axis_stop", "uu", null_types }, { "axis_discrete", "uufi", null_types },
    { "destroy", "1", null_types },
  }
  proto.zwlr_virtual_pointer_v1_interface =
    iface("zwlr_virtual_pointer_v1", 2, vp_methods)
  local vpm_types_0 = keep(ffi.new("const struct wl_interface *[?]", 2,
    { proto.wl_seat_interface, proto.zwlr_virtual_pointer_v1_interface }))
  local vpm_types_2 = keep(ffi.new("const struct wl_interface *[?]", 3,
    { proto.wl_seat_interface, proto.wl_output_interface,
      proto.zwlr_virtual_pointer_v1_interface }))
  local vpm_methods = {
    { "create_virtual_pointer", "?on", vpm_types_0 },
    { "destroy", "1", null_types },
    { "create_virtual_pointer_with_output", "2?o?on", vpm_types_2 },
  }
  proto.zwlr_virtual_pointer_manager_v1_interface =
    iface("zwlr_virtual_pointer_manager_v1", 2, vpm_methods)
  return proto
end

local Input = {}
Input.__index = Input
M.WaylandVirtualInput = Input

function Input.new(opts)
  opts = opts or {}
  local self = setmetatable({}, Input)
  self.display_name = opts.display_name
  self.mouse_grab_threshold_px = opts.mouse_grab_threshold_px or 25.0
  self.event_sink = opts.event_sink
  self._start_monotonic = now_mono()
  self._pressed_keys = {}
  self._pressed_mods = 0
  self._pressed_buttons = {}
  self.last_target_pos = nil
  self._aborted_reason = nil
  self.wl = ffi.load(os.getenv("TAMLINUX_WAYLAND_CLIENT")
    or "libwayland-client.so.0", true)
  self.proto = build_protocols(self.wl)
  self.display = nil; self.registry = nil; self.seat = nil
  self.vk_manager = nil; self.vp_manager = nil
  self.vk = nil; self.vp = nil; self._keymap_fd = nil
  self._globals = {}
  self.xkb_config = {}
  return self
end

function Input:_now_ms()
  return math.floor((now_mono() - self._start_monotonic) * 1000) & 0xFFFFFFFF
end

function Input:_emit_log(kind, payload)
  if self.event_sink then
    local record = { ts = now_wall(), kind = kind }
    for k, v in pairs(payload or {}) do record[k] = v end
    self.event_sink(record)
  end
end

function Input:notify_signal_abort(reason)
  self._aborted_reason = reason
end

function Input._registry_bind(self, name, iface, max_version)
  local g = self._globals[name]
  local version = math.max(1, math.min(max_version, g[2]))
  local args = ffi.new("union wl_argument[4]")
  args[0].u = g[1]
  args[1].s = iface.name
  args[2].u = version
  args[3].n = 0
  local proxy = self.wl.wl_proxy_marshal_array_flags(
    self.registry, 0, iface, version, 0, args)
  if proxy == nil then
    fail("RuntimeError", "wl_registry_bind failed for " .. name)
  end
  return proxy
end

function Input.query_cursor_pos()
  local out = run_capture({ "hyprctl", "cursorpos", "-j" }, 2)
  if not out then return nil end
  local ok, data = pcall(json_decode, out)
  if not ok or type(data) ~= "table" or data.x == nil then return nil end
  return { math.floor(data.x), math.floor(data.y) }
end

function Input.query_layout_box()
  local out = run_capture({ "hyprctl", "monitors", "all", "-j" }, 2)
  if out then
    local ok, monitors = pcall(json_decode, out)
    if ok and type(monitors) == "table" then
      local enabled = {}
      for _, m in ipairs(monitors) do
        if not m.disabled then enabled[#enabled + 1] = m end
      end
      if #enabled > 0 then
        local min_x, min_y = math.huge, math.huge
        local max_x, max_y = -math.huge, -math.huge
        for _, m in ipairs(enabled) do
          local scale = m.scale or 1.0
          min_x = math.min(min_x, math.floor(m.x))
          min_y = math.min(min_y, math.floor(m.y))
          max_x = math.max(max_x,
            math.floor(m.x + math.floor(m.width / scale + 0.5)))
          max_y = math.max(max_y,
            math.floor(m.y + math.floor(m.height / scale + 0.5)))
        end
        return { min_x, min_y, math.max(1, max_x - min_x),
          math.max(1, max_y - min_y) }
      end
    end
  end
  return { 0, 0, 1920, 1080 }
end

function Input:check_emergency_stop(check_mouse)
  if check_mouse == nil then check_mouse = true end
  if self._aborted_reason then
    fail("EmergencyStopError", self._aborted_reason)
  end
  local _, stop_path = M.runtime_state_paths()
  local f = io.open(stop_path, "rb")
  if f then
    local reason = f:read("*a"); f:close()
    reason = reason and reason:gsub("^%s+", ""):gsub("%s+$", "") or nil
    if reason == "" then reason = nil end
    self._aborted_reason = reason or "Emergency stop sentinel detected"
    fail("EmergencyStopError", self._aborted_reason)
  end
  if check_mouse and self.mouse_grab_threshold_px > 0
    and self.last_target_pos then
    local actual = Input.query_cursor_pos()
    if actual then
      local dx = actual[1] - self.last_target_pos[1]
      local dy = actual[2] - self.last_target_pos[2]
      local dist = math.sqrt(dx * dx + dy * dy)
      if dist > self.mouse_grab_threshold_px then
        self._aborted_reason = string.format(
          "Physical mouse grab detected: cursor moved to {%d, %d} "
            .. "(%.1f px from expected {%d, %d})",
          actual[1], actual[2], dist,
          self.last_target_pos[1], self.last_target_pos[2])
        fail("EmergencyStopError", self._aborted_reason)
      end
    end
  end
end

function Input:connect()
  self.display = self.wl.wl_display_connect(self.display_name)
  if self.display == nil then
    fail("RuntimeError", string.format(
      "Failed to connect to Wayland display %q",
      self.display_name or os.getenv("WAYLAND_DISPLAY")))
  end
  local args = ffi.new("union wl_argument[1]")
  args[0].n = 0
  self.registry = self.wl.wl_proxy_marshal_array_flags(
    self.display, 1, self.proto.wl_registry_interface,
    self.wl.wl_proxy_get_version(self.display), 0, args)
  if self.registry == nil then
    fail("RuntimeError", "wl_display_get_registry failed")
  end
  local on_global = function(_, _, name, iface, ver)
    local iface_name = ffi.string(iface)
    if not self._globals[iface_name] then
      self._globals[iface_name] = { tonumber(name), tonumber(ver) }
    end
  end
  self._global_cb = ffi.cast(
    "void (*)(void *, void *, uint32_t, const char *, uint32_t)", on_global)
  self._remove_cb = ffi.cast("void (*)(void *, void *, uint32_t)",
    function(_, _, _) end)
  self._registry_listener = ffi.new("void *[2]")
  self._registry_listener[0] = ffi.cast("void *", self._global_cb)
  self._registry_listener[1] = ffi.cast("void *", self._remove_cb)
  self.wl.wl_proxy_add_listener(self.registry, self._registry_listener, nil)
  self.wl.wl_display_roundtrip(self.display)
  for _, required in ipairs({ "wl_seat", "zwp_virtual_keyboard_manager_v1",
    "zwlr_virtual_pointer_manager_v1" }) do
    if not self._globals[required] then
      fail("RuntimeError", string.format(
        "Compositor does not expose required Wayland protocol %q", required))
    end
  end
  self.seat = self:_registry_bind("wl_seat",
    self.proto.wl_seat_interface, 1)
  self.vk_manager = self:_registry_bind("zwp_virtual_keyboard_manager_v1",
    self.proto.zwp_virtual_keyboard_manager_v1_interface, 1)
  self.vp_manager = self:_registry_bind(
    "zwlr_virtual_pointer_manager_v1",
    self.proto.zwlr_virtual_pointer_manager_v1_interface, 2)
  local vk_args = ffi.new("union wl_argument[2]")
  vk_args[0].o = ffi.cast("struct wl_object *", self.seat)
  vk_args[1].n = 0
  self.vk = self.wl.wl_proxy_marshal_array_flags(self.vk_manager, 0,
    self.proto.zwp_virtual_keyboard_v1_interface, 1, 0, vk_args)
  if self.vk == nil then fail("RuntimeError", "create_virtual_keyboard failed") end
  self.xkb_config = M.detect_active_xkb_config()
  local cfg = self.xkb_config
  local keymap_bytes = M.compile_xkb_keymap(
    cfg.rules, cfg.model, cfg.layout, cfg.variant, cfg.options)
  local fd = ffi.C.memfd_create("tamlinux-vkbd-keymap", 1) -- MFD_CLOEXEC = 1
  if fd < 0 then fail("RuntimeError", "memfd_create failed") end
  ffi.C.write(fd, keymap_bytes, #keymap_bytes)
  ffi.C.lseek(fd, 0, 0)
  self._keymap_fd = fd
  local km_args = ffi.new("union wl_argument[3]")
  km_args[0].u = M.WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1
  km_args[1].h = fd
  km_args[2].u = #keymap_bytes
  self.wl.wl_proxy_marshal_array_flags(self.vk, 0, nil, 1, 0, km_args)
  local vp_ver = math.min(2,
    self._globals["zwlr_virtual_pointer_manager_v1"][2])
  local vp_args = ffi.new("union wl_argument[2]")
  vp_args[0].o = ffi.cast("struct wl_object *", self.seat)
  vp_args[1].n = 0
  self.vp = self.wl.wl_proxy_marshal_array_flags(self.vp_manager, 0,
    self.proto.zwlr_virtual_pointer_v1_interface, vp_ver, 0, vp_args)
  if self.vp == nil then fail("RuntimeError", "create_virtual_pointer failed") end
  self.wl.wl_display_roundtrip(self.display)
  local pos = Input.query_cursor_pos()
  if pos then self.last_target_pos = pos end
end

local function marshal(self, proxy, opcode, args)
  return self.wl.wl_proxy_marshal_array_flags(proxy, opcode, nil, 1, 0, args)
end

function Input:_pointer_frame()
  if self.vp == nil then return end
  marshal(self, self.vp, 4, ffi.new("union wl_argument[1]"))
end

function Input:_pointer_motion_abs(x, y, min_x, min_y, ext_x, ext_y)
  if self.vp == nil then return end
  local scale = 65535
  local nx = math.max(0, math.min(scale,
    math.floor((x - min_x) * scale / math.max(1, ext_x) + 0.5)))
  local ny = math.max(0, math.min(scale,
    math.floor((y - min_y) * scale / math.max(1, ext_y) + 0.5)))
  local args = ffi.new("union wl_argument[5]")
  args[0].u = self:_now_ms(); args[1].u = nx; args[2].u = ny
  args[3].u = scale; args[4].u = scale
  marshal(self, self.vp, 1, args)
  self:_pointer_frame()
end

function Input:_pointer_motion_rel(dx, dy)
  if self.vp == nil then return end
  local args = ffi.new("union wl_argument[3]")
  args[0].u = self:_now_ms()
  args[1].f = M.wl_fixed_from_double(dx)
  args[2].f = M.wl_fixed_from_double(dy)
  marshal(self, self.vp, 0, args)
  self:_pointer_frame()
end

function Input:move_to(x, y, opts)
  opts = opts or {}
  local duration_ms = opts.duration_ms or 60
  local steps = opts.steps or 6
  local check_abort = opts.check_abort
  if check_abort == nil then check_abort = true end
  if check_abort then self:check_emergency_stop(true) end
  local target_x = math.floor(x + 0.5)
  local target_y = math.floor(y + 0.5)
  local start = Input.query_cursor_pos() or self.last_target_pos
    or { target_x, target_y }
  local box = Input.query_layout_box()
  local waypoints = M.interpolate_path(start[1], start[2],
    target_x, target_y, steps)
  local step_sleep = math.max(0.0,
    (duration_ms / 1000.0) / math.max(1, #waypoints))
  for _, wp in ipairs(waypoints) do
    self:_pointer_motion_abs(wp[1], wp[2], box[1], box[2], box[3], box[4])
    if self.display ~= nil then self.wl.wl_display_flush(self.display) end
    if step_sleep > 0 then sleep_s(step_sleep) end
  end
  if self.display ~= nil then
    self.wl.wl_display_roundtrip(self.display)
  end
  local actual = Input.query_cursor_pos()
  if actual and (math.abs(actual[1] - target_x) > 1
    or math.abs(actual[2] - target_y) > 1) then
    self:_pointer_motion_rel(target_x - actual[1], target_y - actual[2])
    if self.display ~= nil then
      self.wl.wl_display_roundtrip(self.display)
    end
    actual = Input.query_cursor_pos()
  end
  self.last_target_pos = actual or { target_x, target_y }
  self:_emit_log("pointer_move", {
    target = { target_x, target_y },
    actual = { self.last_target_pos[1], self.last_target_pos[2] },
    duration_ms = duration_ms,
  })
  return self.last_target_pos
end

local function button_code(button)
  if type(button) == "number" then return button end
  return M.BUTTON_CODES[tostring(button):lower()] or M.BTN_LEFT
end

function Input:button_down(button)
  local code = button_code(button or "left")
  local args = ffi.new("union wl_argument[3]")
  args[0].u = self:_now_ms(); args[1].u = code; args[2].u = 1
  marshal(self, self.vp, 2, args)
  self:_pointer_frame()
  if self.display ~= nil then
    self.wl.wl_display_roundtrip(self.display)
  end
  self._pressed_buttons[code] = true
  return code
end

function Input:button_up(button)
  local code = button_code(button or "left")
  local args = ffi.new("union wl_argument[3]")
  args[0].u = self:_now_ms(); args[1].u = code; args[2].u = 0
  marshal(self, self.vp, 2, args)
  self:_pointer_frame()
  if self.display ~= nil then
    self.wl.wl_display_roundtrip(self.display)
  end
  self._pressed_buttons[code] = nil
  return code
end

function Input:click(opts)
  opts = opts or {}
  local button = opts.button or "left"
  local mods = opts.mods or {}
  local hold_ms = opts.hold_ms or 18
  local move_duration_ms = opts.move_duration_ms or 55
  self:check_emergency_stop(true)
  if opts.x ~= nil and opts.y ~= nil then
    self:move_to(opts.x, opts.y, { duration_ms = move_duration_ms })
  end
  local mod_codes, mod_mask = M.resolve_modifiers(mods)
  local ok, err = pcall(function()
    if #mod_codes > 0 then self:_press_modifiers(mod_codes, mod_mask) end
    local code = self:button_down(button)
    if hold_ms > 0 then sleep_s(hold_ms / 1000.0) end
    self:button_up(code)
  end)
  if #mod_codes > 0 then self:_release_modifiers(mod_codes) end
  if not ok then error(err, 0) end
  local pos = Input.query_cursor_pos()
  if pos then self.last_target_pos = pos end
  self:_emit_log("pointer_click", {
    button = tostring(button), mods = mods,
    pos = self.last_target_pos and { self.last_target_pos[1],
      self.last_target_pos[2] } or { 0, 0 },
  })
end

function Input:drag(x1, y1, x2, y2, opts)
  opts = opts or {}
  local button = opts.button or "left"
  local mods = opts.mods or {}
  local duration_ms = opts.duration_ms or 80
  local steps = opts.steps or 8
  self:check_emergency_stop(true)
  self:move_to(x1, y1, { duration_ms = 50 })
  local mod_codes, mod_mask = M.resolve_modifiers(mods)
  local code = button_code(button)
  local ok, err = pcall(function()
    if #mod_codes > 0 then
      self:_press_modifiers(mod_codes, mod_mask); sleep_s(0.01)
    end
    self:button_down(code)
    sleep_s(0.015)
    self:move_to(x2, y2,
      { duration_ms = duration_ms, steps = steps, check_abort = false })
    sleep_s(0.015)
  end)
  if self._pressed_buttons[code] then self:button_up(code) end
  if #mod_codes > 0 then self:_release_modifiers(mod_codes) end
  if not ok then error(err, 0) end
  local pos = Input.query_cursor_pos()
  if pos then self.last_target_pos = pos end
  self:_emit_log("pointer_drag", {
    button = tostring(button), mods = mods,
    start = { math.floor(x1), math.floor(y1) },
    ["end"] = { math.floor(x2), math.floor(y2) },
  })
end

function Input:scroll(opts)
  opts = opts or {}
  local dy = opts.dy or 15.0
  local discrete = opts.discrete or 1
  local axis = opts.axis or M.WL_POINTER_AXIS_VERTICAL_SCROLL
  local mods = opts.mods or {}
  self:check_emergency_stop(true)
  local mod_codes, mod_mask = M.resolve_modifiers(mods)
  local ok, err = pcall(function()
    if #mod_codes > 0 then self:_press_modifiers(mod_codes, mod_mask) end
    local src = ffi.new("union wl_argument[1]")
    src[0].u = M.WL_POINTER_AXIS_SOURCE_WHEEL
    marshal(self, self.vp, 5, src)
    local disc = ffi.new("union wl_argument[4]")
    disc[0].u = self:_now_ms(); disc[1].u = axis
    disc[2].f = M.wl_fixed_from_double(dy); disc[3].i = math.floor(discrete)
    marshal(self, self.vp, 7, disc)
    self:_pointer_frame()
    if self.display ~= nil then
      self.wl.wl_display_roundtrip(self.display)
    end
  end)
  if #mod_codes > 0 then self:_release_modifiers(mod_codes) end
  if not ok then error(err, 0) end
  self:_emit_log("pointer_scroll",
    { axis = axis, dy = dy, discrete = discrete, mods = mods })
end

function Input:_send_key(evdev_code, state)
  if self.vk == nil then return end
  local args = ffi.new("union wl_argument[3]")
  args[0].u = self:_now_ms(); args[1].u = evdev_code; args[2].u = state
  marshal(self, self.vk, 1, args)
  if state == 1 then self._pressed_keys[evdev_code] = true
  else self._pressed_keys[evdev_code] = nil end
end

function Input:_send_modifiers(depressed)
  if self.vk == nil then return end
  local args = ffi.new("union wl_argument[4]")
  args[0].u = depressed; args[1].u = 0; args[2].u = 0; args[3].u = 0
  marshal(self, self.vk, 2, args)
  self._pressed_mods = depressed
end

function Input:_press_modifiers(mod_codes, mod_mask)
  for _, code in ipairs(mod_codes) do self:_send_key(code, 1) end
  self:_send_modifiers(mod_mask)
  if self.display ~= nil then
    self.wl.wl_display_roundtrip(self.display)
  end
end

function Input:_release_modifiers(mod_codes)
  for i = #mod_codes, 1, -1 do self:_send_key(mod_codes[i], 0) end
  self:_send_modifiers(0)
  if self.display ~= nil then
    self.wl.wl_display_roundtrip(self.display)
  end
end

function Input:key_tap(key, opts)
  opts = opts or {}
  local mods = opts.mods or {}
  local hold_ms = opts.hold_ms or 12
  local check_mouse = opts.check_mouse
  if check_mouse == nil then check_mouse = true end
  self:check_emergency_stop(check_mouse)
  local evdev_code = M.resolve_evdev_key(key)
  local mod_codes, mod_mask = M.resolve_modifiers(mods)
  local ok, err = pcall(function()
    if #mod_codes > 0 then self:_press_modifiers(mod_codes, mod_mask) end
    self:_send_key(evdev_code, 1)
    if self.display ~= nil then
      self.wl.wl_display_roundtrip(self.display)
    end
    if hold_ms > 0 then sleep_s(hold_ms / 1000.0) end
    self:_send_key(evdev_code, 0)
    if self.display ~= nil then
      self.wl.wl_display_roundtrip(self.display)
    end
  end)
  if #mod_codes > 0 then self:_release_modifiers(mod_codes) end
  if not ok then error(err, 0) end
  local pos = Input.query_cursor_pos()
  if pos then self.last_target_pos = pos end
  self:_emit_log("key_tap",
    { key = tostring(key), evdev = evdev_code, mods = mods })
end

function Input:chord(chord_spec, opts)
  opts = opts or {}
  local mods, key = M.parse_chord(chord_spec)
  if key:sub(1, 6):lower() == "mouse:" then
    self:click({ button = key:lower(), mods = mods,
      hold_ms = opts.hold_ms or 12 })
  else
    self:key_tap(key, { mods = mods, hold_ms = opts.hold_ms or 12 })
  end
end

function Input:type_text(text, opts)
  opts = opts or {}
  local delay_ms = opts.delay_ms or 8
  self:check_emergency_stop(true)
  for i = 1, #text do
    local ch = text:sub(i, i)
    local spec = M.CHAR_TO_KEY[ch]
    if not spec then
      vfail("unsupported character in type_text: " .. string.format("%q", ch))
    end
    local mods = spec[2] and { "SHIFT" } or {}
    self:key_tap(spec[1],
      { mods = mods, hold_ms = math.max(4, math.floor(delay_ms / 2)) })
    if delay_ms > 0 then sleep_s(delay_ms / 1000.0) end
  end
  self:_emit_log("type_text", { text = text, length = #text })
end

function Input:release_all()
  if self.display == nil then return end
  pcall(function()
    local buttons = {}
    for code in pairs(self._pressed_buttons) do buttons[#buttons + 1] = code end
    for _, btn in ipairs(buttons) do pcall(function() self:button_up(btn) end) end
    local keys = {}
    for code in pairs(self._pressed_keys) do keys[#keys + 1] = code end
    for _, code in ipairs(keys) do
      pcall(function() self:_send_key(code, 0) end)
    end
    if self._pressed_mods ~= 0 or next(self._pressed_keys) then
      self:_send_modifiers(0)
    end
    if self.display ~= nil then
      self.wl.wl_display_roundtrip(self.display)
    end
  end)
end

function Input:close()
  self:release_all()
  if self._keymap_fd ~= nil then
    pcall(function() ffi.C.close(self._keymap_fd) end)
    self._keymap_fd = nil
  end
  for _, attr in ipairs({ "vp", "vk", "vp_manager", "vk_manager",
    "seat", "registry" }) do
    local proxy = self[attr]
    if proxy ~= nil then
      pcall(function() self.wl.wl_proxy_destroy(proxy) end)
      self[attr] = nil
    end
  end
  if self.display ~= nil then
    pcall(function() self.wl.wl_display_disconnect(self.display) end)
    self.display = nil
  end
end

-- Context-manager style helpers mirroring __enter__/__exit__.
function Input:with_connection(fn)
  self:connect()
  local ok, res = pcall(fn, self)
  self:close()
  if not ok then error(res, 0) end
  return res
end

return M




