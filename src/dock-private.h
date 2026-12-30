/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_PRIVATE_H
#define DOCK_PRIVATE_H
#define _POSIX_C_SOURCE 200809L
#include "applet.h"
#include "bar-widgets.h"
#include "dock-data.h"
#include "dock-util.h"
#include "menu-model.h"
#include "system-panel.h"

#include <atom/atom.h>
#include <gio/gdesktopappinfo.h>
#include <tam_jtree.h>
#include <tam.h>
/* tam_link, the connection to the applets, came with libtam 0.51.0. */
#if TAM_VERSION_MAJOR == 0 && TAM_VERSION_MINOR < 51
#error "tam-dock needs libtam 0.51.0 or later"
#endif

#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { BAR_HEIGHT = 34, MENU_WIDTH = 400, MENU_HEIGHT = 500, OVERLAY_INSET = 34,
	MAX_OUTPUTS = 24, FILE_LIMIT = 262144 };
enum { GROUP_LIMIT = 32, CONTROL_LIMIT = 3 * GROUP_LIMIT };

enum { HOVER_OPEN_MS = 250, EPHEMERAL_GRACE_MS = 120 };

enum panel_kind {
	PANEL_NONE,
	PANEL_GO,
	PANEL_CLOCK,
	PANEL_NETWORK,
	PANEL_BLUETOOTH,
	PANEL_AUDIO,
	PANEL_DISPLAY,
	PANEL_TRAY,
	PANEL_POWER,
	PANEL_VERSION,
	PANEL_NOTIFY,
	PANEL_KEYBOARD_BOARD,
	PANEL_SYSTEM,
	PANEL_APPLET, /* plus the enum applet */
	PANEL_KIND_COUNT = PANEL_APPLET + APPLET_COUNT,
};

static inline bool is_applet(enum panel_kind kind)
{
	return kind >= PANEL_APPLET && kind < PANEL_KIND_COUNT;
}

struct panel_control {
	atom_widget *widget;
	enum panel_kind kind;
};

enum { ATTENTION_COUNT = 4 };
/* The layout's items, Go, the gear and its neighbors. A workshop's rows have
 * their own. */
enum { PANEL_CONTROL_LIMIT = CONTROL_LIMIT + ATTENTION_COUNT + 60 };

/* The bar item that owns the open panel: a panel_kind, or this one, which has
 * no panel kind of its own. */
enum { SELECT_RECORDING = PANEL_KIND_COUNT };

struct dock {
	struct menu_prompt *prompt;
	bool frozen;
	/* Hover-open: hovering a panel widget opens its panel as an
	 * ephemeral popup with focus. A click or keypress inside pins it
	 * (menu_ephemeral clears); moving out closes it after a grace
	 * that bridges the gap between the bar and the popup. */
	bool menu_ephemeral, popup_inside;
	int hover_open_timer, hover_close_timer;
	atom_widget *hover_anchor;
	enum panel_kind hover_panel;
	int selected;                 /* PANEL_NONE while nothing is open */
	atom_widget *recording_button; /* for SELECT_RECORDING */
	bool marked_system;           /* the gear stands in for the selected item */
	bool from_system;             /* the open panel has a way back to the gear's page */
	enum system_item picked;      /* where the keyboard goes on the way back */
	struct atom_output_info output, menu_output;
	atom_widget *window, *row, *menu, *gap_left, *gap_right, *center;
	atom_widget *shown; /* row, or a workshop's */
	atom_widget *system, *attention[ATTENTION_COUNT];
	bool attention_added;
	atom_widget *bar_anchor, *clock_anchor;
	bool anchor_shown;
	const char *controls[CONTROL_LIMIT];
	atom_widget *control_widgets[CONTROL_LIMIT];
	bool control_displaced[CONTROL_LIMIT]; /* the bar has no room for it */
	size_t control_count, anchor_index;
	struct panel_control panels[PANEL_CONTROL_LIMIT];
	size_t panel_count;
	atom_widget *menu_parent, *menu_body, *menu_scroller;
	int menu_height, menu_x, menu_width; /* where and how wide the last popup was asked for */
	char *menu_route;
	atom_widget *menu_search;
};

extern const char *const bar_groups[3];
extern struct dock docks[MAX_OUTPUTS];
extern struct dock desktop_menu;
struct desktop_overlay {
	int x, y;
	int top, bottom;
	atom_widget *above, *below, *left, *right;
	atom_widget *shields[MAX_OUTPUTS];
	struct atom_output_info outputs[MAX_OUTPUTS];
	size_t count;
};
extern struct desktop_overlay desktop_go;
extern tam_jtree *layout, *settings, *menu_data;
extern struct menu_model *catalog;
extern bool bottom, exclusive, hidden;
extern const char *edge_override, *output_selection;
extern char *layout_path, *settings_path, *hidden_path;
extern struct stat layout_stamp, settings_stamp;
extern struct dock *open_menu;
/* The dock whose applet has a panel open or asked for. The applet owns the
 * panel's window, so open_menu is NULL then. */
extern struct dock *applet_dock;
extern char open_panel_id[64];

/* A workshop's trial build shows other rows; see dock-designs.h. */
#ifdef DOCK_DESIGNS
struct design {
	const char *name;
	size_t rows;
	/* Fill a row. level 0 is the widest. */
	bool (*fill)(struct dock *dock, atom_widget *row, size_t level);
	/* System's panel, inside dock->menu_parent. pick does what choosing an
	 * item in it does. */
	void (*show)(struct dock *dock);
	void (*pick)(enum system_item item, void *dock);
	int width, height; /* of the panel; height 0 fits its page */
};
const struct design *design_now(void);
void design_show(struct dock *dock);
int design_width(void);
#define PICK_SYSTEM_ITEM(item, dock) \
	(design_now() ? design_now()->pick : pick_system_item)(item, dock)
#else
#define design_status_changed() ((void)0)
#define PICK_SYSTEM_ITEM pick_system_item
#define design_row(dock, width) ((atom_widget *)NULL)
#endif

/* main.c */
tam_jtree *member(tam_jtree *obj, const char *name);
const char *string(tam_jtree *obj, const char *name);
bool same_file(const struct stat *a, const struct stat *b);
tam_jtree *load_object(const char *path, struct stat *stamp);
bool valid_layout(tam_jtree *doc);
void refresh_settings(void);
void watch_display(void);
bool refresh_outputs(void *unused);

/* dock-menu.c */
void refresh_desktop_selector(void);
struct dock *popup_dock(void);
bool panel_is_open(const char *id);
void applet_panel_gone(void);
void close_menu(void);
void desktop_launch(atom_widget *widget, void *data);
atom_widget *add_app(atom_widget *parent, const char *id, const char *label);
void run_menu_action(const char *action, bool capture);
void go_menu_run_program(tam_jtree *item);
tam_jtree *go_menu_catalog(void);
unsigned go_menu_catalog_revision(void);
const char *go_menu_save_shortcut(unsigned revision, const struct menu_shortcut_edit *edit);
const char *go_menu_move_shortcut(unsigned revision, const char *id, int delta);
const char *go_menu_set_follow_workspace(unsigned revision, bool follow);
void menu_results_changed(void);
void search_changed(atom_widget *entry, void *data);
void set_menu_route(struct dock *dock, const char *route);
void refresh_catalog(void);
void note_menu_output(struct dock *dock);
bool open_popup_sized(struct dock *dock, atom_widget *anchor,
	const struct atom_rect *rect, int width, bool ephemeral);
void fit_popup(struct dock *dock, int preferred_width);
bool open_popup(struct dock *dock, atom_widget *anchor,
	const struct atom_rect *rect, bool ephemeral);
struct dock *find_dock(const char *output);
bool open_overlay(struct dock *dock);
void desktop_surface_closed(atom_widget *widget, void *data);
void desktop_go_click(const char *output, int x, int y);
bool handle_menu_cmd(const char *verb, const char *route,
	const char *focused, const char *pointer, char *reply, size_t reply_size);
bool open_prompt_menu(tam_jtree *payload, const char *focused);

/* dock-panels.c */
void show_recording(atom_widget *widget, void *data);
int version_notes_width(const struct dock *dock);
void show_bar_notes(atom_widget *button, void *data);
bool save_settings(const char *id, tam_jtree *values);
bool save_clock_settings(tam_jtree *values);
bool open_applet(struct dock *dock, enum applet applet, int x,
	bool ephemeral, bool from_system);
bool open_calendar(struct dock *dock, int x, bool ephemeral);
void size_card(struct dock *dock, int width, int height);
atom_widget *panel_page(struct dock *dock, bool from_system);
atom_widget *panel_page_header(atom_widget *col, struct dock *dock,
	bool from_system, const char *title);
void back_to_system_cb(atom_widget *button, void *data);
void show_panel(struct dock *dock, enum panel_kind kind, bool from_system);
bool tray_open_popup(void *data, atom_widget *anchor, int x);
void tray_ui_show(void *data);
void tray_ui_menu(void *data, size_t index);
bool fill_system_item(struct dock *dock, atom_widget *col, enum system_item item);
void pick_system_item(enum system_item item, void *data);
void show_system(struct dock *dock);
atom_widget *register_panel(struct dock *dock, atom_widget *widget,
	enum panel_kind kind);
atom_widget *keyboard_explorer_add(struct dock *dock, atom_widget *parent);
bool control_wanted(struct dock *dock, size_t index);
void popup_pinned(atom_widget *hit, int x, int y, void *data);
bool popup_key_filter(atom_widget *window, uint32_t code,
	unsigned mods, const char *keysym, bool pressed, void *data);
bool hover_close_fire(void *data);
void popup_hover(atom_widget *window, bool inside, void *data);
bool open_system_overlay(struct dock *dock);
void applet_panel_changed(enum applet applet, enum applet_panel state);
void bar_widget_hover(atom_widget *window, atom_widget *hover, void *data);
bool bar_press(atom_widget *hit, int x, int y,
	enum atom_pointer_button button, void *data);

/* dock-bar.c */
GDesktopAppInfo *pin_info(const char *id);
atom_widget *add_control(struct dock *dock, atom_widget *row, const char *id);
tam_jtree *clock_entry(void);
void update_clock(void);
bool control_on_bar(const struct dock *dock, const char *id);
bool item_shown(struct dock *dock, atom_widget *widget);
bool in_shown_row(const struct dock *dock, atom_widget *widget);
void select_item(struct dock *dock, int item);
void applet_item_changed(enum applet applet);
void network_changed(void);
void bluetooth_changed(void);
void audio_changed(void);
void display_changed(void);
void tray_changed(void);
void power_changed(void);
void notify_changed(void);
void dock_closed(atom_widget *widget, void *data);
atom_widget *add_go(struct dock *dock, atom_widget *row);
atom_widget *edge_add(struct dock *dock, atom_widget *row);
atom_widget *gap_add(atom_widget *row);
bool add_dock(struct dock *dock);

/* dock-control.c */
void show_version_notes_panel(struct dock *dock, bool from_system);
bool handle_shell_cmd(const char *focused, int argc,
	const char *const *argv, char *reply, size_t reply_size);

#endif
