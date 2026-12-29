/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef KB_PRIVATE_H
#define KB_PRIVATE_H
#define _GNU_SOURCE
#include "keyboard-board.h"
#include "dock-util.h"

#include <ctype.h>
#include <glib.h>
#include <tam_jtree.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tam.h>

enum {
	KB_UNIT = 38,
	KB_GUTTER = 3,
	KB_LED_POLL_MS = 500,
	KB_IPC_LIMIT = 262144,
	KB_MAX_BINDS = 512,
	KB_MAX_CELLS = 200,
	KB_MAX_ACTIONS = 4
};

struct kb_device {
	char name[128];
	char short_name[128];
	char bus[8];
	char bus_label[24];
	char vendor[16];
	char product[16];
	char handlers[128];
	int key_count;
	int event_idx;
	bool has_leds;
};

struct kb_cell {
	char id[32];
	char label[24];
	char secondary[24];
	char led[24];
	int code; /* Linux evdev keycode, or -1 for firmware-local/LED */
	int extra_codes[KB_MAX_ACTIONS];
	int extra_count;
	double x, y, w, h;
	bool is_led;
	bool is_dead;
};

struct kb_bind {
	char mods[64];
	char key[48];
	char chord[128];
	char action[128];
	char desc[160];
	int evdev; /* -1 if non-key or unmapped */
	bool on_board;
};

struct kb_board {
	char layout_id[64];
	char layout_name[128];
	char match_kind[32];
	bool exact;
	double width_units;
	double height_units;
	struct kb_cell cells[KB_MAX_CELLS];
	size_t cell_count;
};

struct kb_panel_view {
	atom_widget *root;
	atom_widget *win;
	atom_widget *canvas;
	atom_widget *status_label;
	atom_widget *search_entry;
	atom_widget *capture_toggle;
	atom_widget *capture_hint;
	atom_widget *results_host;
	atom_widget *results_box;
	atom_widget *orphan_btn;
	atom_widget *orphan_host;
	atom_widget *orphan_box;
	void (*close_cb)(void);
	int led_timer;
	bool caps_on;
	bool num_on;
	bool capture_on;
	bool orphans_open;
	bool held[512];
	int hover_idx;
	int selected_idx;
	int pressed_code;
	unsigned pressed_mods;
	char pressed_chord[128];
	bool has_pressed_chord;
	double last_unit;
	char query[128];
};

struct kb_state {
	struct kb_device cur_dev;
	bool has_dev;
	struct kb_board cur_board;
	struct kb_bind binds[KB_MAX_BINDS];
	size_t bind_count;
	bool binds_loaded;
	tam_exec_proc_t *binds_job;
	struct kb_panel_view *open_panel;
	char *cached_tooltip;
};

extern struct kb_state kb;

/* keyboard-board.c */
bool kb_cell_is_bound(const struct kb_cell *c);
void kb_format_pressed_chord(unsigned mods, int code, const char *keysym,
	char *out, size_t out_size);
const struct kb_bind *kb_find_exact_bind(unsigned mods, int code);
bool kb_bind_matches_query(const struct kb_bind *b, const char *q);
bool kb_cell_is_marked(const struct kb_cell *c, const char *q);
char *kb_cell_tooltip_text(const struct kb_cell *c);
void kb_set_capture_mode(bool on);
bool kb_key_filter(atom_widget *win, uint32_t code, unsigned mods,
	const char *keysym, bool pressed, void *data);

/* keyboard-layout.c */
bool kb_parse_proc_devices(const char *text, struct kb_device *best);
void kb_detect_device(void);
bool kb_read_led(int event_idx, const char *led_name);
char *kb_find_layouts_dir(void);
bool kb_load_board_json(const char *path, struct kb_board *board, bool exact, const char *match_kind);
bool kb_resolve_board_from_dir(const char *dir, const char *sys_vendor,
	const char *sys_sku, struct kb_board *board);
bool kb_resolve_and_load_board(struct kb_board *board);
bool kb_cell_has_code(const struct kb_cell *c, int code);
void kb_parse_binds_text(const char *text);

#endif
