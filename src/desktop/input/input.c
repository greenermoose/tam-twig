// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L
#include "expand.h"
#include "input-method-unstable-v2.h"
#include "template.h"
#include "virtual-keyboard-unstable-v1.h"
#include <dirent.h>
#include <limits.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <tam_actions.h>
#include <tam_keymap.h>
#include <tam_uni.h>
#include <unistd.h>

static struct tam_keymap map;
static struct tam_keymap_state state;
static struct tam_compose_text compose;
/* The keys of the pending sequence, for the preedit. */
static tam_keysym_t keys_typed[TAM_COMPOSE_TEXT_SEQ_MAX];
static unsigned key_count;
/* The user's Compose rules. `actions` owns the text they point to. */
static tam_actions_t *actions;
static struct tam_actions_compose user;
static uint64_t signature;
static char action_prefix[PATH_MAX];
static struct wl_seat *seat;
static struct zwp_input_method_manager_v2 *manager;
static struct zwp_virtual_keyboard_manager_v1 *keyboard_manager;
static struct zwp_virtual_keyboard_v1 *keyboard;
static struct zwp_input_method_v2 *method;
static struct zwp_input_method_keyboard_grab_v2 *grab;
static uint32_t serial;
static bool active, sensitive, terminal, consumed[KEY_CNT];
static struct expansion expansion;
static bool foreign, warned;
/* The preedit the editor has, so an unchanged one is not sent again. */
static char shown[64];

/* A Wayland string; a longer result cannot be sent. */
#define COMMIT_MAX 4000u

/* The pending sequence as the person typed it: a middle dot stands for the
   Compose key and each dead key shows its accent. */
static size_t pending_text(char *out, size_t cap) {
  size_t n = 0;
  unsigned count = tam_compose_text_active(&compose) ? key_count : 0;
  for (unsigned i = 0; i < count && n + 5 < cap; i++) {
    static const struct {
      tam_keysym_t sym;
      uint32_t cp;
    } marks[] = {
        {TAM_KEYSYM_Multi_key, 0x00b7},
        {TAM_KEYSYM_dead_grave, '`'},
        {TAM_KEYSYM_dead_acute, 0x00b4},
        {TAM_KEYSYM_dead_circumflex, '^'},
        {TAM_KEYSYM_dead_tilde, '~'},
        {TAM_KEYSYM_dead_diaeresis, 0x00a8},
        {TAM_KEYSYM_dead_abovering, 0x00b0},
        {TAM_KEYSYM_dead_cedilla, 0x00b8},
    };
    uint32_t cp = tam_keysym_to_utf32(keys_typed[i]);
    for (size_t m = 0; m < sizeof marks / sizeof marks[0]; m++)
      if (marks[m].sym == keys_typed[i])
        cp = marks[m].cp;
    if (cp < 0x20)
      cp = 0x00b7;
    n += (size_t)tam_utf8_encode(cp, out + n);
  }
  out[n] = '\0';
  return n;
}

/* Show the open template, with any pending keys in the current field. */
static void show(void) {
  static char text[EXPAND_TEXT_MAX + 1];
  char pending[64];
  size_t begin, end;
  pending_text(pending, sizeof pending);
  size_t n = template_render(text, pending, &begin, &end);
  if (!method)
    return;
  if (n)
    zwp_input_method_v2_set_preedit_string(method, text, (int32_t)begin,
                                           (int32_t)end);
  zwp_input_method_v2_commit(method, serial);
}

/* Forget the template and take its preedit off the screen. */
static void drop(void) {
  if (!template_active())
    return;
  template_close();
  tam_compose_text_reset(&compose);
  shown[0] = '\0';
  if (method && active)
    zwp_input_method_v2_commit(method, serial);
}

/* Commit `text`, if any, and show what is still pending. A commit without a
   preedit string clears the one on screen. */
static void send(const char *text) {
  if (template_active()) {
    show();
    return;
  }
  char pending[64];
  size_t n = pending_text(pending, sizeof pending);
  if (!text && !strcmp(pending, shown))
    return;
  strcpy(shown, pending);
  if (!method)
    return;
  if (text)
    zwp_input_method_v2_commit_string(method, text);
  if (n)
    zwp_input_method_v2_set_preedit_string(method, pending, (int32_t)n,
                                           (int32_t)n);
  zwp_input_method_v2_commit(method, serial);
}

static void clear_pending(void) {
  tam_compose_text_reset(&compose);
  if (active)
    send(NULL);
}

static bool feed(tam_keysym_t sym, const char **text, size_t *len) {
  *text = NULL;
  *len = 0;
  if (tam_keymap_state_effective_mods(&state) &
      (TAM_KEYMAP_MOD_CTRL | TAM_KEYMAP_MOD_MOD1 | TAM_KEYMAP_MOD_MOD4)) {
    tam_compose_text_reset(&compose);
    return false;
  }
  if (sym == TAM_KEYSYM_Shift_L || sym == TAM_KEYSYM_Shift_R ||
      sym == TAM_KEYSYM_ISO_Level3_Shift)
    return false;
  if (tam_compose_text_active(&compose) &&
      (sym == TAM_KEYSYM_Escape || sym == TAM_KEYSYM_BackSpace)) {
    tam_compose_text_reset(&compose);
    return true;
  }
  if (sym == TAM_KEYSYM_NO_SYMBOL) {
    tam_compose_text_reset(&compose);
    return false;
  }
  /* A key without a character, such as an arrow, cancels the sequence and
     goes to the application, as does any key that no rule accepts. */
  if (sym == TAM_KEYSYM_Multi_key || !tam_compose_text_active(&compose))
    key_count = 0;
  enum tam_compose_status status =
      tam_compose_text_feed(&compose, sym, text, len);
  if (status == TAM_COMPOSE_PENDING && key_count < TAM_COMPOSE_TEXT_SEQ_MAX)
    keys_typed[key_count++] = sym;
  return status == TAM_COMPOSE_PENDING || status == TAM_COMPOSE_COMPLETED;
}

static bool modifier(tam_keysym_t sym) {
  return (sym >= TAM_KEYSYM_Shift_L && sym <= 0xffee) || sym == 0xff7e ||
         sym == 0xff7f || sym == TAM_KEYSYM_ISO_Level3_Shift;
}

/* Keep the typed word in step with what the editor receives. */
static void track(tam_keysym_t sym, bool taken, const char *text, size_t len) {
  if (modifier(sym))
    return;
  if (taken) {
    if (len)
      expand_typed(text, len);
    return;
  }
  uint32_t cp = tam_keysym_to_utf32(sym);
  char utf8[4];
  if (tam_keymap_state_effective_mods(&state) &
      (TAM_KEYMAP_MOD_CTRL | TAM_KEYMAP_MOD_MOD1 | TAM_KEYMAP_MOD_MOD4))
    expand_break();
  else if (sym == TAM_KEYSYM_BackSpace)
    expand_erase();
  else if (cp > 0x20 && cp != 0x7f)
    expand_typed(utf8, (size_t)tam_utf8_encode(cp, utf8));
  else
    expand_break();
}

/* Delete the token and insert `expansion.text`, in one update. */
static void replace(void) {
  if (!method)
    return;
  zwp_input_method_v2_delete_surrounding_text(method, expansion.remove, 0);
  zwp_input_method_v2_commit_string(method, expansion.text);
  zwp_input_method_v2_commit(method, serial);
}

/* A plain Space after a token replaces it. A template with fields is opened
   as preedit instead, and the token stays until Enter. */
static bool expand(tam_keysym_t sym) {
  if (sym != ' ' || sensitive || tam_compose_text_active(&compose) ||
      (tam_keymap_state_effective_mods(&state) &
       (TAM_KEYMAP_MOD_SHIFT | TAM_KEYMAP_MOD_CTRL | TAM_KEYMAP_MOD_MOD1 |
        TAM_KEYMAP_MOD_MOD4)))
    return false;
  switch (expand_match(actions, terminal, &expansion)) {
  case EXPAND_TEXT:
    replace();
    return true;
  case EXPAND_FIELDS:
    template_open(&expansion.fields);
    show();
    return true;
  default:
    return false;
  }
}

/* Enter: insert the filled template, unless the editor has moved on. */
static void finish(void) {
  if (!expand_ends(expansion.token)) {
    drop();
    return;
  }
  size_t begin, end;
  template_render(expansion.text, "", &begin, &end);
  template_close();
  shown[0] = '\0';
  replace();
}

/* A key while a template is open; true if the application must not get it. */
static bool fill(tam_keysym_t sym) {
  if (modifier(sym))
    return false;
  uint32_t mods = tam_keymap_state_effective_mods(&state);
  if (mods &
      (TAM_KEYMAP_MOD_CTRL | TAM_KEYMAP_MOD_MOD1 | TAM_KEYMAP_MOD_MOD4)) {
    drop();
    return false;
  }
  bool composing = tam_compose_text_active(&compose);
  if (composing &&
      (sym == TAM_KEYSYM_Escape || sym == TAM_KEYSYM_BackSpace)) {
    tam_compose_text_reset(&compose);
    show();
    return true;
  }
  switch (sym) {
  case TAM_KEYSYM_Escape:
    drop();
    return true;
  case TAM_KEYSYM_Return:
  case TAM_KEYSYM_KP_Enter:
    tam_compose_text_reset(&compose);
    finish();
    return true;
  case TAM_KEYSYM_Tab:
  case TAM_KEYSYM_ISO_Left_Tab:
    template_move(sym == TAM_KEYSYM_ISO_Left_Tab ||
                          (mods & TAM_KEYMAP_MOD_SHIFT)
                      ? -1
                      : 1);
    break;
  case TAM_KEYSYM_Up:
    template_cycle(-1);
    break;
  case TAM_KEYSYM_Down:
    template_cycle(1);
    break;
  case TAM_KEYSYM_BackSpace:
    template_erase();
    break;
  default: {
    const char *text;
    size_t len;
    if (feed(sym, &text, &len)) {
      template_type(text, len);
    } else {
      /* Arrows and other keys without a character do nothing here. */
      uint32_t cp = tam_keysym_to_utf32(sym);
      char utf8[4];
      if (cp >= 0x20 && cp != 0x7f)
        template_type(utf8, (size_t)tam_utf8_encode(cp, utf8));
    }
    show();
    return true;
  }
  }
  tam_compose_text_reset(&compose);
  show();
  return true;
}

/* Handle a pressed key; true if the application must not get it. */
static bool press(tam_keysym_t sym) {
  if (template_active())
    return fill(sym);
  if (expand(sym))
    return true;
  const char *text;
  size_t len;
  bool taken = feed(sym, &text, &len);
  /* A user rule's text is not NUL-terminated. */
  static char result[COMMIT_MAX + 1];
  if (len > COMMIT_MAX) {
    fprintf(stderr, "tam-input: a %zu byte result is too long to send\n", len);
    len = 0;
  }
  if (len) {
    memcpy(result, text, len);
    result[len] = '\0';
  }
  track(sym, taken, result, len);
  send(len ? result : NULL);
  return taken;
}

static uint64_t hash(uint64_t h, const void *data, size_t n) {
  const unsigned char *p = data;
  while (n--)
    h = (h ^ *p++) * UINT64_C(1099511628211);
  return h;
}

static uint64_t file_signature(const char *path) {
  struct stat st;
  if (stat(path, &st))
    return 0;
  uint64_t h = hash(UINT64_C(14695981039346656037), path, strlen(path));
  h = hash(h, &st.st_ino, sizeof st.st_ino);
  h = hash(h, &st.st_size, sizeof st.st_size);
  return hash(h, &st.st_mtim, sizeof st.st_mtim);
}

static uint64_t directory_signature(const char *path) {
  DIR *dir = opendir(path);
  uint64_t sum = 0;
  if (!dir)
    return 0;
  for (struct dirent *e; (e = readdir(dir));) {
    size_t n = strlen(e->d_name);
    char file[PATH_MAX];
    if (n > 8 && !strcmp(e->d_name + n - 8, ".actions") &&
        snprintf(file, sizeof file, "%s/%s", path, e->d_name) <
            (int)sizeof file)
      sum += file_signature(file);
  }
  closedir(dir);
  return sum;
}

static void base_path(char *out, const char *value, const char *home,
                      const char *fallback, const char *tail) {
  if (value && *value)
    snprintf(out, PATH_MAX, "%s%s", value, tail);
  else if (home && *home)
    snprintf(out, PATH_MAX, "%s%s%s", home, fallback, tail);
  else
    out[0] = '\0';
}

/* Read the actions files again if any changed. A refused file is reported and
   the last good rules stay. */
static void load_actions(void) {
  char system[PATH_MAX + 32], local[PATH_MAX], file[PATH_MAX];
  const char *home = getenv("HOME"), *named = getenv("TAMLINUX_ACTIONS_FILE");
  snprintf(system, sizeof system, "%s/share/tamlinux/actions.d",
           action_prefix);
  base_path(local, getenv("XDG_DATA_HOME"), home, "/.local/share",
            "/tamlinux/actions.d");
  if (named && *named)
    snprintf(file, sizeof file, "%s", named);
  else
    base_path(file, getenv("XDG_CONFIG_HOME"), home, "/.config",
              "/tamlinux/actions");
  uint64_t parts[] = {directory_signature(system), directory_signature(local),
                      file_signature(file)};
  uint64_t now = hash(UINT64_C(14695981039346656037), parts, sizeof parts);
  if (now == signature)
    return;
  signature = now;
  tam_actions_t *set = NULL;
  struct tam_actions_compose next = {0};
  struct tam_action_diag_list diags = {0};
  if (tam_actions_load_dirs(system, *local ? local : NULL,
                            *file ? file : NULL, &set, &diags) == 0 &&
      tam_actions_compose_load(set, &next, &diags) == 0) {
    char sha[65];
    tam_actions_sha256_hex(set, sha);
    tam_actions_compose_free(&user);
    tam_actions_free(actions);
    actions = set;
    user = next;
    tam_compose_text_init(&compose, &user.rules);
    fprintf(stderr, "tam-input: actions %.12s loaded\n", sha);
  } else {
    for (size_t i = 0; i < diags.count; i++)
      if (diags.items[i].level == TAM_ACTION_DIAG_ERROR)
        fprintf(stderr, "tam-input: %s:%u: %s\n", diags.items[i].file,
                diags.items[i].line, diags.items[i].message);
    fputs("tam-input: actions refused, keeping the last good rules\n", stderr);
    tam_actions_free(set);
  }
  tam_action_diag_list_free(&diags);
}

/* Take the keymap the compositor sent. Only one that libtam writes is
   understood. */
static bool adopt_keymap(uint32_t format, int fd, uint32_t size) {
  struct tam_keymap next;
  if (format != 1 || !size || size > TAM_KEYMAP_XKB_V1_MAX_SIZE)
    return false;
  char *text = malloc(size);
  bool ok = text && pread(fd, text, size, 0) == (ssize_t)size &&
            tam_keymap_from_xkb_v1(&next, text, size, NULL) == TAM_KEYMAP_OK;
  free(text);
  if (!ok)
    return false;
  if (next.group_count != map.group_count || next.options != map.options ||
      memcmp(next.group_names, map.group_names, sizeof next.group_names) ||
      memcmp(next.group_layout_idx, map.group_layout_idx,
             sizeof next.group_layout_idx)) {
    map = next;
    tam_keymap_state_init(&state);
    clear_pending();
  }
  return true;
}

static void release_grab(void) {
  zwp_input_method_keyboard_grab_v2_release(grab);
  grab = NULL;
  drop();
  clear_pending();
  expand_forget();
  memset(consumed, 0, sizeof consumed);
}

static void keymap(void *data, struct zwp_input_method_keyboard_grab_v2 *g,
                   uint32_t format, int fd, uint32_t size) {
  if (g != grab) {
    close(fd);
    return;
  }
  if (adopt_keymap(format, fd, size)) {
    zwp_virtual_keyboard_v1_keymap(keyboard, format, fd, size);
    warned = false;
  } else {
    if (!warned)
      fputs("tam-input: unknown keyboard map, releasing input\n", stderr);
    warned = foreign = true;
    release_grab();
  }
  close(fd);
}
static void key(void *data, struct zwp_input_method_keyboard_grab_v2 *g,
                uint32_t event_serial, uint32_t time, uint32_t code,
                uint32_t down) {
  if (!active || g != grab || code >= KEY_CNT)
    return;
  if (down)
    consumed[code] = press(tam_keymap_state_key_sym(&state, &map, code));
  if (!consumed[code])
    zwp_virtual_keyboard_v1_key(keyboard, time, code, down);
  if (!down)
    consumed[code] = false;
}
static void modifiers(void *d, struct zwp_input_method_keyboard_grab_v2 *g,
                      uint32_t seq, uint32_t depressed, uint32_t latched,
                      uint32_t locked, uint32_t group) {
  if (g != grab)
    return;
  uint32_t before = state.group;
  tam_keymap_state_set_mask(&state, &map, depressed, latched, locked, group);
  if (state.group != before)
    clear_pending();
  zwp_virtual_keyboard_v1_modifiers(keyboard, depressed, latched, locked,
                                    group);
}
static void repeat(void *d, struct zwp_input_method_keyboard_grab_v2 *g,
                   int32_t rate, int32_t delay) {}
static const struct zwp_input_method_keyboard_grab_v2_listener keys = {
    keymap, key, modifiers, repeat};
static void activate(void *d, struct zwp_input_method_v2 *im) {
  active = true;
  sensitive = foreign = false;
  shown[0] = '\0';
  load_actions();
  template_close();
  tam_compose_text_reset(&compose);
  terminal = false;
  expand_forget();
}
static void deactivate(void *d, struct zwp_input_method_v2 *im) {
  /* The compositor drops the preedit with the context. */
  active = false;
  shown[0] = '\0';
  template_close();
  tam_compose_text_reset(&compose);
  expand_forget();
}
static void surrounding(void *d, struct zwp_input_method_v2 *im, const char *s,
                        uint32_t cursor, uint32_t anchor) {
  expand_surrounding(s, cursor, anchor);
}
static void cause(void *d, struct zwp_input_method_v2 *im, uint32_t reason) {}
static void content(void *d, struct zwp_input_method_v2 *im, uint32_t hint,
                    uint32_t purpose) {
  sensitive = (hint & (64U | 128U)) || purpose == 8 || purpose == 9;
  terminal = purpose == 13;
}
static void done(void *d, struct zwp_input_method_v2 *im) {
  ++serial;
  expand_done();
  if (sensitive)
    drop();
  if (active && !sensitive && !foreign && !grab) {
    grab = zwp_input_method_v2_grab_keyboard(im);
    zwp_input_method_keyboard_grab_v2_add_listener(grab, &keys, NULL);
  } else if ((!active || sensitive) && grab) {
    release_grab();
  }
}
static void unavailable(void *d, struct zwp_input_method_v2 *im) {
  fputs("tam-input: another input method owns the seat\n", stderr);
  exit(1);
}
static const struct zwp_input_method_v2_listener events = {
    activate, deactivate, surrounding, cause, content, done, unavailable};
static void global(void *d, struct wl_registry *r, uint32_t name,
                   const char *iface, uint32_t version) {
  if (!seat && !strcmp(iface, "wl_seat"))
    seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
  if (!strcmp(iface, zwp_input_method_manager_v2_interface.name))
    manager =
        wl_registry_bind(r, name, &zwp_input_method_manager_v2_interface, 1);
  if (!strcmp(iface, zwp_virtual_keyboard_manager_v1_interface.name))
    keyboard_manager = wl_registry_bind(
        r, name, &zwp_virtual_keyboard_manager_v1_interface, 1);
}
static void removed(void *d, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener registry_events = {global, removed};
/* Feed one symbol: it must be taken and give exactly `want`. */
static bool typed(tam_keysym_t sym, const char *want) {
  const char *text;
  size_t len;
  return feed(sym, &text, &len) && len == strlen(want) &&
         (!len || !memcmp(text, want, len));
}
static bool passed(tam_keysym_t sym) {
  const char *text;
  size_t len;
  return !feed(sym, &text, &len) && !len;
}
static bool shows(const char *want) {
  char pending[64];
  pending_text(pending, sizeof pending);
  return !strcmp(pending, want);
}
static bool adopt_text(const char *text) {
  FILE *file = tmpfile();
  size_t size = strlen(text) + 1;
  bool ok = file && fwrite(text, 1, size, file) == size && !fflush(file) &&
            adopt_keymap(1, fileno(file), (uint32_t)size);
  if (file)
    fclose(file);
  return ok;
}
static bool adopt_spec(const struct tam_keymap_spec *spec) {
  static char text[TAM_KEYMAP_XKB_V1_MAX_SIZE];
  struct tam_keymap next;
  size_t len;
  return tam_keymap_compile(&next, spec, NULL) == TAM_KEYMAP_OK &&
         tam_keymap_to_xkb_v1(&next, text, sizeof text, &len, NULL) ==
             TAM_KEYMAP_OK &&
         adopt_text(text);
}
static int test_changes(void) {
  const tam_keysym_t multi = TAM_KEYSYM_Multi_key;
  struct tam_keymap_spec two = {"us,de", "",
                                "compose:menu,grp:alt_shift_toggle"};
  tam_keymap_state_set_mask(&state, &map, 0, 0, 0, 0);
  tam_compose_text_reset(&compose);
  if (!typed(multi, "") || !shows("·") || !typed('\'', "") || !shows("·'") ||
      !typed('e', "é") || !shows(""))
    return 20;
  if (!typed(TAM_KEYSYM_dead_acute, "") || !shows("´") ||
      !typed(TAM_KEYSYM_Escape, "") || !shows(""))
    return 21;
  /* A new keymap drops the sequence; the same one again does not. */
  if (!typed(multi, "") || !adopt_spec(&two) || !shows(""))
    return 22;
  if (!typed(multi, "") || !adopt_spec(&two) || !shows("·"))
    return 23;
  /* A keymap libtam did not write is refused and changes nothing. */
  if (adopt_text("xkb_keymap { };") || map.group_count != 2)
    return 24;
  return 0;
}
static int test_user_rules(void) {
  char path[] = "/tmp/tam-input-test-XXXXXX";
  int fd = mkstemp(path);
  static const char rules[] =
      "version 1\n\naction t-arrow\n  title Arrow\n  context compose\n"
      "  compose minus minus greater\n  text ->\nend\n";
  if (fd < 0 || write(fd, rules, sizeof rules - 1) != sizeof rules - 1)
    return 30;
  setenv("TAMLINUX_ACTIONS_FILE", path, 1);
  setenv("XDG_DATA_HOME", "/nonexistent", 1);
  snprintf(action_prefix, sizeof action_prefix, "/nonexistent");
  load_actions();
  const tam_keysym_t multi = TAM_KEYSYM_Multi_key;
  int status = 0;
  if (!typed(multi, "") || !typed('-', "") || !typed('-', "") ||
      !typed('>', "->") || !passed('x'))
    status = 31;
  /* A broken edit keeps the rules that worked. */
  if (!status && (write(fd, "action\n", 7) != 7))
    status = 32;
  load_actions();
  if (!status && (!typed(multi, "") || !typed('-', "") || !typed('-', "") ||
                  !typed('>', "->")))
    status = 33;
  close(fd);
  unlink(path);
  return status;
}
/* The editor reports `text` with the cursor at its end. */
static void editor(const char *text) {
  uint32_t n = (uint32_t)strlen(text);
  surrounding(NULL, NULL, text, n, n);
  expand_done();
}
/* Type ASCII into an editor already holding `held`, reporting each key. */
static void write_keys(const char *held, const char *keys) {
  char text[128];
  size_t n = (size_t)snprintf(text, sizeof text, "%s", held);
  activate(NULL, NULL);
  editor(text);
  for (; *keys; keys++) {
    press((tam_keysym_t)(unsigned char)*keys);
    text[n++] = *keys;
    text[n] = '\0';
    editor(text);
  }
}
static bool gives(uint32_t remove, const char *text) {
  expansion.remove = 0;
  return press(' ') && expansion.remove == remove &&
         !strcmp(expansion.text, text);
}
static bool stays(void) { return !press(' '); }
static int test_tokens(void) {
  char path[] = "/tmp/tam-input-test-XXXXXX";
  int fd = mkstemp(path);
  static const char rules[] =
      "version 1\n\n"
      "action t-sig\n  title Sig\n  context editor\n  token :sig\n"
      "  text Kind regards, Sam\nend\n\n"
      "action t-two\n  title Two\n  context editor\n  token :two\n"
      "  text <<END\none\ntwo\nEND\nend\n";
  if (fd < 0 || write(fd, rules, sizeof rules - 1) != sizeof rules - 1)
    return 40;
  close(fd);
  setenv("TAMLINUX_ACTIONS_FILE", path, 1);
  load_actions();
  tam_keymap_state_set_mask(&state, &map, 0, 0, 0, 0);
  const char *sig = "Kind regards, Sam ";
  write_keys("", ":sig");
  if (!gives(4, sig) || !stays())
    return 41;
  write_keys("Bye. ", ":sig");
  if (!gives(4, sig))
    return 42;
  /* Inside a word, and typed before this editor was active. */
  write_keys("a", ":sig");
  if (!stays())
    return 43;
  write_keys(":sig", "");
  if (!stays())
    return 44;
  /* The editor lags one key behind, or has moved on without this one. */
  write_keys("", ":si");
  press('g');
  if (!stays())
    return 45;
  write_keys("", ":sig");
  press('x');
  if (!stays())
    return 46;
  /* A password field, a selection and no surrounding text. */
  write_keys("", ":sig");
  content(NULL, NULL, 0, 8);
  if (!stays())
    return 47;
  content(NULL, NULL, 0, 0);
  write_keys("", ":sig");
  surrounding(NULL, NULL, ":sig", 4, 0);
  expand_done();
  if (!stays())
    return 48;
  activate(NULL, NULL);
  for (const char *c = ":sig"; *c; c++)
    press((tam_keysym_t)*c);
  if (!stays())
    return 49;
  /* The cursor moves to older text, and back to where typing was. */
  write_keys("", ":si");
  editor("old ");
  editor(":sig");
  if (!stays())
    return 50;
  write_keys("", ":sig");
  press(TAM_KEYSYM_Left);
  if (!stays())
    return 51;
  /* A corrected typo still counts; Shift+Space does not expand. */
  write_keys("", ":sx");
  press(TAM_KEYSYM_BackSpace);
  editor(":s");
  press('i');
  editor(":si");
  press('g');
  editor(":sig");
  tam_keymap_state_set_mask(&state, &map, TAM_KEYMAP_MOD_SHIFT, 0, 0, 0);
  if (!stays())
    return 52;
  write_keys("", ":sig");
  tam_keymap_state_set_mask(&state, &map, 0, 0, 0, 0);
  if (!gives(4, sig))
    return 53;
  write_keys("", ":two");
  if (!gives(4, "one\ntwo "))
    return 54;
  write_keys("", ":two");
  content(NULL, NULL, 0, 13);
  if (!stays())
    return 55;
  unlink(path);
  return 0;
}
static bool previews(const char *want, size_t want_begin, size_t want_end) {
  char text[EXPAND_TEXT_MAX + 1], pending[64];
  size_t begin, end;
  pending_text(pending, sizeof pending);
  template_render(text, pending, &begin, &end);
  return template_active() && !strcmp(text, want) && begin == want_begin &&
         end == want_end;
}
static void strokes(const char *ascii) {
  for (; *ascii; ascii++)
    press((tam_keysym_t)(unsigned char)*ascii);
}
/* Type the token and Space, which opens the template. */
static bool opens(const char *token) {
  write_keys("", token);
  return press(' ') && template_active();
}
static int test_templates(void) {
  char path[] = "/tmp/tam-input-test-XXXXXX";
  int fd = mkstemp(path);
  static const char rules[] =
      "version 1\n\n"
      "action t-f\n  title F\n  context editor\n  token :f\n"
      "  template ${2|Tue,Wed|}: ${1:name}, ${1}.\nend\n\n"
      "action t-end\n  title End\n  context editor\n  token :end\n"
      "  template (${0})\nend\n\n"
      "action t-m\n  title M\n  context editor\n  token :m\n"
      "  template <<END\n${1:a}\nb\nEND\nend\n";
  if (fd < 0 || write(fd, rules, sizeof rules - 1) != sizeof rules - 1)
    return 60;
  close(fd);
  setenv("TAMLINUX_ACTIONS_FILE", path, 1);
  load_actions();
  tam_keymap_state_set_mask(&state, &map, 0, 0, 0, 0);
  /* Defaults and mirrors; the first field by number is selected. */
  if (!opens(":f") || !previews("Tue: name, name.", 5, 9))
    return 61;
  strokes("Al");
  if (!previews("Tue: Al, Al.", 7, 7))
    return 62;
  press(TAM_KEYSYM_BackSpace);
  press(TAM_KEYSYM_Multi_key);
  strokes("'");
  if (!previews("Tue: A·', A.", 9, 9))
    return 63;
  strokes("e");
  if (!previews("Tue: Aé, Aé.", 8, 8))
    return 64;
  /* Choices cycle both ways; Tab and Shift+Tab wrap. */
  press(TAM_KEYSYM_Tab);
  press(TAM_KEYSYM_Down);
  if (!previews("Wed: Aé, Aé.", 0, 3))
    return 65;
  press(TAM_KEYSYM_Down);
  press(TAM_KEYSYM_Up);
  if (!previews("Wed: Aé, Aé.", 0, 3))
    return 66;
  press(TAM_KEYSYM_Tab);
  if (!previews("Wed: Aé, Aé.", 8, 8))
    return 67;
  press(TAM_KEYSYM_ISO_Left_Tab);
  press(TAM_KEYSYM_Left);
  if (!previews("Wed: Aé, Aé.", 0, 3))
    return 68;
  if (!press(TAM_KEYSYM_Return) || template_active() || expansion.remove != 2 ||
      strcmp(expansion.text, "Wed: Aé, Aé."))
    return 69;
  /* Backspace on an untouched default empties it. */
  if (!opens(":f"))
    return 70;
  press(TAM_KEYSYM_BackSpace);
  if (!previews("Tue: , .", 5, 5))
    return 71;
  /* Escape, lost focus, a password field and a chord insert nothing. */
  expansion.text[0] = '\0';
  if (!press(TAM_KEYSYM_Escape) || template_active())
    return 72;
  if (!opens(":f"))
    return 73;
  deactivate(NULL, NULL);
  if (template_active())
    return 74;
  if (!opens(":f"))
    return 75;
  content(NULL, NULL, 0, 8);
  done(NULL, NULL);
  if (template_active())
    return 76;
  content(NULL, NULL, 0, 0);
  if (!opens(":f"))
    return 77;
  tam_keymap_state_set_mask(&state, &map, TAM_KEYMAP_MOD_CTRL, 0, 0, 0);
  if (press('s') || template_active())
    return 78;
  tam_keymap_state_set_mask(&state, &map, 0, 0, 0, 0);
  if (!opens(":f"))
    return 79;
  editor("elsewhere");
  if (!press(TAM_KEYSYM_Return) || template_active() || expansion.text[0])
    return 80;
  /* Fields stop growing at the protocol's limit. */
  if (!opens(":f"))
    return 81;
  for (int i = 0; i < 3000; i++)
    press('x');
  char text[EXPAND_TEXT_MAX + 1];
  size_t begin, end, n = template_render(text, "", &begin, &end);
  if (n > EXPAND_TEXT_MAX || n < EXPAND_TEXT_MAX - 1)
    return 82;
  press(TAM_KEYSYM_Escape);
  /* Only an inner cursor: inserted at once, with the usual space. */
  write_keys("", ":end");
  if (!gives(4, "() ") || template_active())
    return 83;
  write_keys("", ":m");
  content(NULL, NULL, 0, 13);
  if (!stays() || template_active())
    return 84;
  unlink(path);
  return 0;
}
static bool test_compose_spec(const struct tam_keymap_spec *spec) {
  if (tam_keymap_compile(&map, spec, NULL) != TAM_KEYMAP_OK)
    return false;
  tam_keymap_state_init(&state);
  tam_compose_text_init(&compose, NULL);
  if (tam_keymap_state_key_sym(&state, &map, KEY_COMPOSE) !=
      TAM_KEYSYM_Multi_key)
    return false;
  if (tam_keymap_state_key_sym(&state, &map, KEY_CAPSLOCK) ==
      TAM_KEYSYM_Multi_key)
    return false;
  static const struct {
    const char *want;
    tam_keysym_t first;
    tam_keysym_t second;
  } cases[] = {
      {"é", '\'', 'e'}, {"ß", '/', 's'}, {"ẞ", '/', 'S'},
      {"ü", '"', 'u'},  {"Ü", '"', 'U'},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    tam_compose_text_reset(&compose);
    if (!typed(tam_keymap_state_key_sym(&state, &map, KEY_COMPOSE), "") ||
        !typed(cases[i].first, "") || !typed(cases[i].second, cases[i].want))
      return false;
  }
  return true;
}
static int test(void) {
  if (!passed('x') ||
      !typed(tam_keymap_state_key_sym(&state, &map, KEY_COMPOSE), "") ||
      !typed('\'', "") || !typed('e', "é"))
    return 1;
  if (!typed(TAM_KEYSYM_dead_tilde, "") || !typed('n', "ñ"))
    return 2;
  if (!typed(TAM_KEYSYM_dead_acute, "") || !typed(TAM_KEYSYM_Escape, "") ||
      !passed('a'))
    return 3;
  tam_keymap_state_set_mask(&state, &map, TAM_KEYMAP_MOD_CTRL, 0, 0, 0);
  if (!passed(TAM_KEYSYM_Multi_key))
    return 4;
  static const struct tam_keymap_spec specs[] = {
      {"us", "", "compose:menu"},
      {"us,de", "", "compose:menu,grp:alt_shift_toggle"},
      {"us,de", "", "compose:menu,shift:both_capslock_cancel,grp:alt_shift_toggle"},
  };
  for (size_t i = 0; i < sizeof(specs) / sizeof(specs[0]); i++) {
    if (!test_compose_spec(&specs[i]))
      return 6 + (int)i;
  }
  int status = test_changes();
  if (!status)
    status = test_user_rules();
  if (!status)
    status = test_tokens();
  if (!status)
    status = test_templates();
  if (status)
    return status;
  puts("Compose, dead keys, preedit, keymap changes, user rules, tokens and templates passed");
  return 0;
}
int main(int argc, char **argv) {
  bool testing = argc == 2 && !strcmp(argv[1], "--self-test");
  if (!testing && argc != 1 && argc != 4)
    return 2;
  struct tam_keymap_spec spec = {"us", "",
                                 "compose:menu"};
  if (argc == 4)
    spec = (struct tam_keymap_spec){argv[1], argv[2], argv[3]};
  if (tam_keymap_compile(&map, &spec, NULL) != TAM_KEYMAP_OK)
    return 5;
  tam_keymap_state_init(&state);
  tam_compose_text_init(&compose, NULL);
  if (testing)
    return test();
  /* Installed actions sit beside this program: <prefix>/bin/tam-input. */
  ssize_t n = readlink("/proc/self/exe", action_prefix,
                       sizeof action_prefix - 1);
  action_prefix[n > 0 ? n : 0] = '\0';
  for (int i = 0; i < 2; i++) {
    char *slash = strrchr(action_prefix, '/');
    if (slash)
      *slash = '\0';
  }
  load_actions();
  struct wl_display *display = wl_display_connect(NULL);
  if (!display)
    return 1;
  struct wl_registry *registry = wl_display_get_registry(display);
  wl_registry_add_listener(registry, &registry_events, NULL);
  if (wl_display_roundtrip(display) < 0 || !seat || !manager ||
      !keyboard_manager) {
    fputs("tam-input: compositor input protocols unavailable\n", stderr);
    return 1;
  }
  method = zwp_input_method_manager_v2_get_input_method(manager, seat);
  zwp_input_method_v2_add_listener(method, &events, NULL);
  keyboard = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(
      keyboard_manager, seat);
  while (wl_display_dispatch(display) >= 0) {
  }
  wl_display_disconnect(display);
  return 0;
}
