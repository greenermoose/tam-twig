/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GO_PRIVATE_H
#define GO_PRIVATE_H
/* Panes Go menu for tam-dock: sections on the left rail, everything in the
 * selected section under headings on the right, and ranked search across
 * programs and actions. */

#include "go-menu.h"

#include "app-launch.h"
#include "dock-util.h"
#include "menu-model.h"
#include "menu-runtime.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib.h>
#include <stdlib.h>
#include <string.h>

enum go_kind {
	GO_HEADING,
	GO_LINE,
	GO_FACT, /* a line of About: to read, not to pick */
	GO_NOTE,
	GO_BACK,
	GO_ROUTE,
	GO_PROGRAM,
	GO_ACTION,
	GO_COMMAND,
	GO_CANCEL,
	GO_CONFIRM,
};

enum {
	GO_ROW_H = 34,
	GO_HEADING_H = 28,
	GO_LINE_H = 9,
	GO_FACT_H = 28,
	GO_NOTE_H = 28,
	GO_RAIL_W = 176,
	GO_REPEAT_DELAY = 300,
	GO_REPEAT_MS = 40,
};

#define GO_UNSET SIZE_MAX

struct go_row {
	enum go_kind kind;
	char *id; /* menu id, desktop id, or a provider's command */
	char *label, *where, *glyph, *icon;
	char *key, *value;
	bool checked, continuation;
	int score;
};

struct go_app {
	char *id, *label, *icon, *words, *command;
	bool twin; /* another visible program shares this exact display name */
	const char *category;
};

extern struct go_menu_host go_host;
struct go_state {
	struct go_menu_target target;
	bool open;
	atom_widget *col, *close_btn, *list, *side, *side_scroller, *right, *help;
	GPtrArray *rows, *side_rows, *apps;
	size_t selected, hover, side_hover;
	int read; /* how far the keys scrolled rows that cannot be picked */
	int about_key_w;
	bool on_side, busy;
	char *section, *confirm, *query;
	uint32_t repeat_key;
	int repeat_timer;
	/* The pointer on the rail: where it is, and where it last was on the
	 * row of the section that is shown. */
	bool pointed;
	int x, y, from_x, from_y;
	size_t from;
};
extern struct go_state go;

/* go-catalog.c */
tam_jtree *go_catalog_rows(void);
tam_jtree *go_member(tam_jtree *obj, const char *name);
const char *go_jstr(tam_jtree *obj, const char *name);
void go_row_free(void *data);
struct go_row *go_add(GPtrArray *rows, enum go_kind kind, const char *id,
	const char *label, const char *where);
struct go_row *go_at(GPtrArray *rows, size_t i);
bool go_can_pick(const struct go_row *row);
int go_row_height(const struct go_row *row);
bool go_shown(const char *id);
bool go_quicklaunch_shown(const char *id);
char *go_quicklaunch_hidden_reason(const char *id);
const struct go_app *go_app_by_id(const char *id);
bool go_needs_answer(const char *id);
char *go_path(const char *id);
struct go_row *go_add_menu(GPtrArray *rows, const char *id, const char *where);
void go_load_apps(void);
void go_add_provider(GPtrArray *rows, const char *route);
void go_add_flat(GPtrArray *rows, const char *route, const char *heading, int depth);
void go_add_children(GPtrArray *rows, const char *route);
void go_add_found(GPtrArray *rows, const char *query);

#endif
