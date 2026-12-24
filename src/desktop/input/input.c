// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L
#include "input-method-unstable-v2.h"
#include "virtual-keyboard-unstable-v1.h"
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tam_keymap.h>
#include <tam_uni.h>
#include <unistd.h>

static struct tam_keymap map;
static struct tam_keymap_state state;
static struct tam_compose compose;
static struct wl_seat *seat;
static struct zwp_input_method_manager_v2 *manager;
static struct zwp_virtual_keyboard_manager_v1 *keyboard_manager;
static struct zwp_virtual_keyboard_v1 *keyboard;
static struct zwp_input_method_v2 *method;
static struct zwp_input_method_keyboard_grab_v2 *grab;
static uint32_t serial;
static bool active, sensitive, consumed[KEY_CNT];

static bool feed(tam_keysym_t sym, uint32_t *cp) {
  *cp = 0;
  if (tam_keymap_state_effective_mods(&state) &
      (TAM_KEYMAP_MOD_CTRL | TAM_KEYMAP_MOD_MOD1 | TAM_KEYMAP_MOD_MOD4)) {
    tam_compose_reset(&compose);
    return false;
  }
  if (sym == TAM_KEYSYM_Shift_L || sym == TAM_KEYSYM_Shift_R ||
      sym == TAM_KEYSYM_ISO_Level3_Shift)
    return false;
  if (tam_compose_active(&compose) &&
      (sym == TAM_KEYSYM_Escape || sym == TAM_KEYSYM_BackSpace)) {
    tam_compose_reset(&compose);
    return true;
  }
  if (sym == TAM_KEYSYM_NO_SYMBOL) {
    tam_compose_reset(&compose);
    return false;
  }
  /* A key without a character, such as an arrow, cancels the sequence and
     goes to the application, as does any key that no rule accepts. */
  enum tam_compose_status status = tam_compose_feed(&compose, sym, cp);
  return status == TAM_COMPOSE_PENDING || status == TAM_COMPOSE_COMPLETED;
}
static void keymap(void *data, struct zwp_input_method_keyboard_grab_v2 *g,
                   uint32_t format, int fd, uint32_t size) {
  size_t len;
  if (format != 1 ||
      tam_keymap_to_xkb_v1(&map, NULL, 0, &len, NULL) != TAM_KEYMAP_OK ||
      len + 1 != size)
    goto mismatch;
  char *expected = malloc(size), *actual = malloc(size);
  if (!expected || !actual ||
      tam_keymap_to_xkb_v1(&map, expected, size, &len, NULL) != TAM_KEYMAP_OK ||
      pread(fd, actual, size, 0) != (ssize_t)size ||
      memcmp(actual, expected, size))
    goto mismatch;
  free(expected);
  free(actual);
  zwp_virtual_keyboard_v1_keymap(keyboard, format, fd, size);
  close(fd);
  return;
mismatch:
  fputs("tam-input: keyboard map changed, releasing input\n", stderr);
  exit(1);
}
static void key(void *data, struct zwp_input_method_keyboard_grab_v2 *g,
                uint32_t event_serial, uint32_t time, uint32_t code,
                uint32_t down) {
  if (!active || g != grab || code >= KEY_CNT)
    return;
  if (down) {
    uint32_t cp;
    consumed[code] = feed(tam_keymap_state_key_sym(&state, &map, code), &cp);
    if (cp) {
      char text[5] = {0};
      tam_utf8_encode(cp, text);
      zwp_input_method_v2_commit_string(method, text);
      zwp_input_method_v2_commit(method, serial);
    }
  }
  if (!consumed[code])
    zwp_virtual_keyboard_v1_key(keyboard, time, code, down);
  if (!down)
    consumed[code] = false;
}
static void modifiers(void *d, struct zwp_input_method_keyboard_grab_v2 *g,
                      uint32_t seq, uint32_t depressed, uint32_t latched,
                      uint32_t locked, uint32_t group) {
  tam_keymap_state_set_mask(&state, &map, depressed, latched, locked, group);
  zwp_virtual_keyboard_v1_modifiers(keyboard, depressed, latched, locked,
                                    group);
}
static void repeat(void *d, struct zwp_input_method_keyboard_grab_v2 *g,
                   int32_t rate, int32_t delay) {}
static const struct zwp_input_method_keyboard_grab_v2_listener keys = {
    keymap, key, modifiers, repeat};
static void activate(void *d, struct zwp_input_method_v2 *im) {
  active = true;
  sensitive = false;
  tam_compose_reset(&compose);
}
static void deactivate(void *d, struct zwp_input_method_v2 *im) {
  active = false;
  tam_compose_reset(&compose);
}
static void surrounding(void *d, struct zwp_input_method_v2 *im, const char *s,
                        uint32_t cursor, uint32_t anchor) {}
static void cause(void *d, struct zwp_input_method_v2 *im, uint32_t reason) {}
static void content(void *d, struct zwp_input_method_v2 *im, uint32_t hint,
                    uint32_t purpose) {
  sensitive = (hint & (64U | 128U)) || purpose == 8 || purpose == 9;
}
static void done(void *d, struct zwp_input_method_v2 *im) {
  ++serial;
  if (active && !sensitive && !grab) {
    grab = zwp_input_method_v2_grab_keyboard(im);
    zwp_input_method_keyboard_grab_v2_add_listener(grab, &keys, NULL);
  } else if ((!active || sensitive) && grab) {
    zwp_input_method_keyboard_grab_v2_release(grab);
    grab = NULL;
    tam_compose_reset(&compose);
    memset(consumed, 0, sizeof consumed);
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
static bool test_compose_spec(const struct tam_keymap_spec *spec) {
  if (tam_keymap_compile(&map, spec, NULL) != TAM_KEYMAP_OK)
    return false;
  tam_keymap_state_init(&state);
  tam_compose_init(&compose);
  if (tam_keymap_state_key_sym(&state, &map, KEY_COMPOSE) !=
      TAM_KEYSYM_Multi_key)
    return false;
  if (tam_keymap_state_key_sym(&state, &map, KEY_CAPSLOCK) ==
      TAM_KEYSYM_Multi_key)
    return false;
  static const struct {
    uint32_t cp;
    tam_keysym_t first;
    tam_keysym_t second;
  } cases[] = {
      {0x00e9, '\'', 'e'},
      {0x00df, '/', 's'},
      {0x1e9e, '/', 'S'},
      {0x00fc, '"', 'u'},
      {0x00dc, '"', 'U'},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    uint32_t cp = 0;
    tam_compose_reset(&compose);
    if (!feed(tam_keymap_state_key_sym(&state, &map, KEY_COMPOSE), &cp) || cp ||
        !feed(cases[i].first, &cp) || cp || !feed(cases[i].second, &cp) ||
        cp != cases[i].cp)
      return false;
  }
  return true;
}
static int test(void) {
  uint32_t cp;
  if (feed('x', &cp) ||
      !feed(tam_keymap_state_key_sym(&state, &map, KEY_COMPOSE), &cp) ||
      !feed('\'', &cp) || !feed('e', &cp) || cp != 0xe9)
    return 1;
  if (!feed(TAM_KEYSYM_dead_tilde, &cp) || !feed('n', &cp) || cp != 0xf1)
    return 2;
  if (!feed(TAM_KEYSYM_dead_acute, &cp) || !feed(TAM_KEYSYM_Escape, &cp) ||
      feed('a', &cp))
    return 3;
  tam_keymap_state_set_mask(&state, &map, TAM_KEYMAP_MOD_CTRL, 0, 0, 0);
  if (feed(TAM_KEYSYM_Multi_key, &cp))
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
  puts("Compose, dead keys, cancellation and shortcut passthrough passed");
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
  tam_compose_init(&compose);
  if (testing)
    return test();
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
