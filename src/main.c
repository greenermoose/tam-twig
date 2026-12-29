/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "app-launch.h"
#include "launch-notice.h"
#include "applet.h"
#include "bar-widgets.h"
#include "clock-widget.h"
#include "keyboard-widget.h"
#include "keyboard-board.h"
#include "network-widget.h"
#include "bluetooth-widget.h"
#include "audio-widget.h"
#include "display-widget.h"
#include "clipboard-history.h"
#include "components-panel.h"
#include "clipboard-panel.h"
#include "disk-speedtest-panel.h"
#include "dock-data.h"
#include "dock-util.h"
#include "go-menu.h"
#include "power-widget.h"
#include "tray-widget.h"
#include "menu-control.h"
#include "menu-model.h"
#include "menu-prompt.h"
#include "menu-runtime.h"
#include "notify-panel.h"
#include "notify-server.h"
#include "notify-toast.h"
#include "osd.h"
#include "system-panel.h"
#include "version-widget.h"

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

static bool is_applet(enum panel_kind kind)
{
	return kind >= PANEL_APPLET && kind < PANEL_KIND_COUNT;
}

struct panel_control {
	atom_widget *widget;
	enum panel_kind kind;
};

enum { ATTENTION_COUNT = 4 };
/* What shows before fred.agents (or at the start of the right group) only
 * while something needs attention, unless the bar has the item itself. */
static const struct {
	const char *id;
	enum panel_kind kind;
} attention[ATTENTION_COUNT] = {
	{ NOTIFY_ID, PANEL_NOTIFY },
	{ POWER_ID, PANEL_POWER },
	{ AUDIO_ID, PANEL_AUDIO },
	{ NETWORK_ID, PANEL_NETWORK },
};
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
static struct dock docks[MAX_OUTPUTS];
static struct dock desktop_menu;
static struct {
	int x, y;
	int top, bottom;
	atom_widget *above, *below, *left, *right;
	atom_widget *shields[MAX_OUTPUTS];
	struct atom_output_info outputs[MAX_OUTPUTS];
	size_t count;
} desktop_go;
static tam_jtree *layout, *settings, *menu_data;
static struct menu_model *catalog;
static bool bottom, exclusive = true, hidden;
static const char *edge_override, *output_selection;
static char *layout_path, *settings_path, *hidden_path;
static struct stat layout_stamp, settings_stamp;
static struct dock *open_menu;
/* The dock whose applet has a panel open or asked for. The applet owns the
 * panel's window, so open_menu is NULL then. */
static struct dock *applet_dock;
static char open_panel_id[64];

static tam_jtree *member(tam_jtree *obj, const char *name)
{
	tam_jtree *value = NULL;
	tam_jtree_object_get_ex(obj, name, &value);
	return value;
}

static const char *string(tam_jtree *obj, const char *name)
{
	tam_jtree *value = member(obj, name);
	return tam_jtree_is_type(value, TAM_JTREE_STRING) ?
		tam_jtree_get_string(value) : "";
}

static bool same_file(const struct stat *a, const struct stat *b)
{
	return a->st_dev == b->st_dev && a->st_ino == b->st_ino &&
		a->st_size == b->st_size &&
		a->st_mtim.tv_sec == b->st_mtim.tv_sec &&
		a->st_mtim.tv_nsec == b->st_mtim.tv_nsec &&
		a->st_ctim.tv_sec == b->st_ctim.tv_sec &&
		a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

/* Open without blocking on special files and bound bytes even on a growing file. */
static tam_jtree *load_object(const char *path, struct stat *stamp)
{
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	struct stat info;
	char *bytes = NULL;
	tam_jtree *obj = NULL;
	if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size > FILE_LIMIT)
		goto out;
	if (stamp && same_file(stamp, &info))
		goto out;
	bytes = malloc(FILE_LIMIT + 1);
	if (!bytes)
		goto out;
	size_t len = 0;
	while (len < FILE_LIMIT + 1) {
		ssize_t n = read(fd, bytes + len, FILE_LIMIT + 1 - len);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			goto out;
		if (n == 0)
			break;
		len += (size_t)n;
	}
	if (len > FILE_LIMIT)
		goto out;
	if (stamp) {
		struct stat after;
		if (fstat(fd, &after) != 0 || !same_file(&info, &after))
			goto out;
		*stamp = info;
	}
	if (memchr(bytes, 0, len))
		goto out;
	bytes[len] = 0;
	obj = tam_jtree_parse_n(bytes, len, 0);
	if (!tam_jtree_is_type(obj, TAM_JTREE_OBJECT)) {
		tam_jtree_put(obj);
		obj = NULL;
	}
out:
	free(bytes);
	close(fd);
	return obj;
}

static void update_bar_widgets(void *unused)
{
	(void)unused;
	bar_widgets_update();
}

static void refresh_desktop_selector(void)
{
	bar_widgets_refresh(false);
}

static void select_item(struct dock *dock, int item);

static void menu_destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	struct dock *dock = data;
	go_menu_closed(dock);
	if (dock == &desktop_menu) {
		for (size_t i = 0; i < desktop_go.count; i++)
			atom_del(desktop_go.shields[i]);
		memset(&desktop_go, 0, sizeof(desktop_go));
	}
	menu_prompt_finish(dock->prompt, NULL);
	g_clear_pointer(&dock->prompt, menu_prompt_free);
	dock->menu = dock->menu_parent = dock->menu_body = dock->menu_scroller = NULL;
	dock->menu_height = 0;
	dock->from_system = false;
	dock->menu_search = NULL;
	g_clear_pointer(&dock->menu_route, g_free);
	open_menu = NULL;
	open_panel_id[0] = '\0';
	select_item(dock, PANEL_NONE);
	disk_speedtest_stop();
	clipboard_panel_close();
	dock->frozen = false;
	dock->menu_ephemeral = false;
	dock->popup_inside = false;
	dock->hover_anchor = NULL;
	dock->hover_panel = PANEL_NONE;
	atom_loop_defer(atom_main_loop(), update_bar_widgets, NULL);
}

/* A workshop's trial build shows other rows; see dock-designs.h. */
#ifdef DOCK_DESIGNS
static const struct design *design_now(void);
static void design_status_changed(void);
static void design_show(struct dock *dock);
static int design_width(void);
#define PICK_SYSTEM_ITEM(item, dock) \
	(design_now() ? design_now()->pick : pick_system_item)(item, dock)
#else
#define design_status_changed() ((void)0)
#define PICK_SYSTEM_ITEM pick_system_item
#define design_row(dock, width) ((atom_widget *)NULL)
#endif

/* The dock with a popup or an applet's panel open. */
static struct dock *popup_dock(void)
{
	return open_menu ? open_menu : applet_dock;
}

static bool panel_is_open(const char *id)
{
	return popup_dock() && strcmp(open_panel_id, id) == 0;
}

/* An applet's panel is closed, or is about to be. */
static void applet_panel_gone(void)
{
	struct dock *dock = applet_dock;
	applet_dock = NULL;
	open_panel_id[0] = '\0';
	select_item(dock, PANEL_NONE);
	dock->frozen = false;
	dock->menu_ephemeral = false;
	dock->popup_inside = false;
	dock->hover_anchor = NULL;
	dock->hover_panel = PANEL_NONE;
	atom_loop_defer(atom_main_loop(), update_bar_widgets, NULL);
}

static void close_menu(void)
{
	if (open_menu)
		atom_del(open_menu->menu);
	if (applet_dock) {
		applet_close();
		applet_panel_gone();
	}
}

static void close_action(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	close_menu();
}

static void desktop_launch(atom_widget *widget, void *data)
{
	if (!app_launch(data, g_getenv("TAM_PANE_SOCKET") != NULL))
		g_printerr("tam-dock: launch: cannot start %s\n", (const char *)data);
	if (open_menu && atom_window(widget) == open_menu->menu)
		close_menu();
}

static atom_widget *add_app(atom_widget *parent, const char *id, const char *label)
{
	if (!g_str_has_suffix(id, ".desktop") || strchr(id, '/') || id[0] == '-')
		return NULL;
	atom_widget *button = atom_button_add(parent, label);
	if (!button)
		return NULL;
	atom_on(button, ATOM_CLICKED, desktop_launch, (void *)id);
	return button;
}

static void set_menu_route(struct dock *dock, const char *route);

static void spawn_menu_action(void *data)
{
	char *action = data, name[64];
	struct launch_notice notice = {0};
	const char *argv[] = {"/usr/bin/systemd-run", "--user", "--scope",
		"--quiet", "--collect", "--slice=app-graphical.slice", "--",
		"/bin/bash", "-lc", action, NULL};
	/* OpenRC and runit have no user manager to hold a scope: run the shell. */
	const char *const *run = argv;
	const char *init = g_getenv("TAM_SESSION_INIT");
	if (g_strcmp0(init, "openrc") == 0 || g_strcmp0(init, "runit") == 0)
		while (strcmp(*run, "/bin/bash") != 0)
			run++;
	/* Its frame opens now; the shell and tam-app come first otherwise. */
	if (launch_notice_name(action, name, sizeof(name)))
		launch_notice_send(&notice, name, NULL, NULL);
	tam_proc_opts_t opts = {.env = notice.id[0] ? notice.env : NULL};
	if (tam_spawn_detached_opts(run, &opts) != 0) {
		perror("tam-dock: menu action");
		launch_notice_end(&notice);
	}
	g_free(action);
}

/* A capture starts when the compositor says that the menu is off the screen
 * and has let go of the pointer and the keyboard. Everything else starts at
 * once. An entry of the user's own says "capture": true. */
static void run_menu_action(const char *action, bool capture)
{
	char *copy = g_strdup(action);
	capture = capture || g_str_has_prefix(action, "tam-capture-");
	close_menu();
	if (!capture || atom_display_sync(spawn_menu_action, copy) != 0)
		spawn_menu_action(copy);
}

static tam_jtree *go_menu_catalog(void)
{
	return menu_data;
}

static void menu_results_changed(void)
{
	struct dock *dock = open_menu;
	if (!dock || !dock->menu_search)
		return;
	go_menu_rebuild(dock, atom_entry_text_get(dock->menu_search));
	atom_focus(dock->menu_search);
}

static void search_changed(atom_widget *entry, void *data)
{
	go_menu_rebuild(data, atom_entry_text_get(entry));
}

static void fit_popup(struct dock *dock, int preferred_width);

static void set_menu_route(struct dock *dock, const char *route)
{
	if (!*route || (!member(menu_data, route) && strcmp(route, "start") &&
	    strcmp(route, "quicklaunch") && strcmp(route, "apps")))
		route = "root";
	struct go_menu_target target = {
		.owner = dock,
		.window = dock->menu,
		.parent = dock->menu_parent,
		.body = &dock->menu_body,
		.search = &dock->menu_search,
		.scroller = &dock->menu_scroller,
		.route = &dock->menu_route,
	};
	go_menu_open(&target, route);
	/* A popup opened for Go grows down to show a long section, and never
	 * shrinks: its rail stays where it is. On a bar at the bottom it would grow
	 * up and move the rail, so there it opens at full height. The gear's popup
	 * is narrower and is fitted to hold Go. */
	if (dock->menu_parent != dock->menu)
		return;
	if (dock->menu_width != GO_MENU_WIDTH)
		fit_popup(dock, GO_MENU_WIDTH);
	else if (!bottom)
		atom_layer_popup_grow_height(dock->menu);
}

static void refresh_catalog(void)
{
	if (!menu_model_refresh(catalog))
		return;
	menu_data = menu_model_rows(catalog);
	menu_runtime_catalog(menu_data);
	if (!open_menu || !open_menu->menu_search)
		return;
	if (member(menu_data, open_menu->menu_route)) {
		menu_results_changed();
	} else {
		g_autofree char *query = g_strdup(atom_entry_text_get(open_menu->menu_search));
		set_menu_route(open_menu, "root");
		if (open_menu && *query) {
			atom_entry_text_set(open_menu->menu_search, query);
			menu_results_changed();
		}
	}
}

/* A resize can remove the old popup before the periodic output refresh.
 * Snapshot the current mode for the popup opened next. */
static void note_menu_output(struct dock *dock)
{
	struct atom_output_info outputs[MAX_OUTPUTS];
	size_t count = atom_outputs(outputs, MAX_OUTPUTS);
	dock->menu_output = dock->output;
	for (size_t i = 0; i < count; i++)
		if (outputs[i].id == dock->output.id) {
			dock->menu_output = outputs[i];
			break;
		}
}

static bool register_menu(struct dock *dock)
{
	if (!dock->menu)
		return false;
	if (atom_on(dock->menu, ATOM_DESTROY, menu_destroyed, dock) != 0) {
		atom_del(dock->menu);
		dock->menu = NULL;
		return false;
	}
	note_menu_output(dock);
	open_menu = dock;
	dock->frozen = true;
	dock->menu_parent = dock->menu;
	menu_runtime_evaluate();
	if (atom_win_key(dock->menu, 0, ATOM_KEY_ESC, close_action, NULL) != 0) {
		close_menu();
		return false;
	}
	return true;
}

static void bar_widget_hover(atom_widget *window, atom_widget *hover, void *data);
static void popup_hover(atom_widget *window, bool inside, void *data);
static void popup_pinned(atom_widget *hit, int x, int y, void *data);
static bool popup_key_filter(atom_widget *window, uint32_t code,
	unsigned mods, const char *keysym, bool pressed, void *data);
static bool hover_close_fire(void *data);

static bool open_popup_sized(struct dock *dock, atom_widget *anchor,
	const struct atom_rect *rect, int width, bool ephemeral)
{
	close_menu();
	dock->menu_x = rect->x;
	dock->menu_width = width;
	/* The toolkit limits the height to the display's. */
	int go_height = bottom ? MAX(GO_MENU_HEIGHT, MAX(dock->output.width, dock->output.height)) :
		GO_MENU_HEIGHT;
	dock->menu = atom_layer_popup_add(anchor, rect, width,
		width == GO_MENU_WIDTH ? go_height : MENU_HEIGHT);
	if (!register_menu(dock))
		return false;
	if (ephemeral) {
		dock->menu_ephemeral = true;
		dock->popup_inside = false;
		atom_win_hover_set(dock->menu, popup_hover, dock);
		atom_win_click_set(dock->menu, popup_pinned, dock);
		atom_win_key_filter_set(dock->menu, popup_key_filter, dock);
	}
	return true;
}

static void fit_popup(struct dock *dock, int preferred_width)
{
	if (!dock || !dock->menu)
		return;
	if (dock->menu_parent == dock->menu)
		atom_layer_popup_fit(dock->menu, preferred_width);
}

static bool open_popup(struct dock *dock, atom_widget *anchor,
	const struct atom_rect *rect, bool ephemeral)
{
	return open_popup_sized(dock, anchor, rect, MENU_WIDTH, ephemeral);
}

static bool overlay_press(atom_widget *hit, int x, int y, void *data)
{
	(void)x;
	(void)y;
	struct dock *dock = data;
	for (atom_widget *node = hit; node; node = atom_parent(node))
		if (node == dock->menu_parent)
			return false;
	close_menu();
	return true;
}

static struct dock *find_dock(const char *output)
{
	struct dock *dock = NULL;
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		if (docks[i].window && (!*output || strcmp(docks[i].output.name, output) == 0)) {
			dock = &docks[i];
			break;
		}
	}
	return dock;
}

static bool open_overlay(struct dock *dock)
{
	dock->menu = atom_layer_add("org.tamlinux.dock.menu", dock->output.id,
		ATOM_LAYER_OVERLAY, ATOM_ANCHOR_TOP | ATOM_ANCHOR_BOTTOM |
		ATOM_ANCHOR_LEFT | ATOM_ANCHOR_RIGHT, 0, 0);
	if (!register_menu(dock))
		return false;
	if (atom_layer_alpha_enable(dock->menu) != 0) {
		close_menu();
		return false;
	}
	atom_style(dock->menu, "dock-menu-overlay");
	atom_layer_exclusive_zone_set(dock->menu, -1);
	atom_layer_keyboard_set(dock->menu, true);
	atom_win_press_set(dock->menu, overlay_press, dock);

	return true;
}

static void desktop_surface_closed(atom_widget *widget, void *data)
{
	(void)widget;
	(void)data;
	if (open_menu == &desktop_menu)
		close_menu();
}

static bool desktop_press(atom_widget *hit, int x, int y,
	enum atom_pointer_button button, void *data)
{
	(void)button;
	return overlay_press(hit, x, y, data);
}

static atom_widget *desktop_box(atom_widget *parent, enum atom_orient orientation)
{
	atom_widget *box = atom_box_add(parent, orientation);
	atom_box_padding_set(box, 0);
	atom_box_spacing_set(box, 0);
	atom_style(box, "dock-prompt-layout");
	return box;
}

/* Go's height outside a popup: what its longest section so far needs. */
static int catalog_height(struct dock *dock, int width, int available, int scale)
{
	int height = atom_widget_content_height(dock->menu_body,
		atom_widget_px(dock->menu, width));
	int logical_height = (int)(((int64_t)height * 1200 + scale - 1) / scale);
	dock->menu_height = MAX(dock->menu_height, MAX(GO_MENU_HEIGHT, logical_height));
	return MIN(dock->menu_height, available);
}

static void prepare_catalog_overlay(atom_widget *win, int inner_width, void *data)
{
	struct dock *dock = data;
	struct atom_rect geometry = atom_geometry(win);
	int padding = (geometry.w - inner_width) / 2;
	int scale = atom_widget_px(win, 1200);
	if (scale <= 0 || inner_width <= 0)
		return;
	int width = (int)((int64_t)inner_width * 1200 / scale);
	int available = MAX(0, (int)((int64_t)(geometry.h - 2 * padding) * 1200 / scale));
	int menu_width = MIN(GO_MENU_WIDTH, width);
	/* From the bottom edge it would grow up, and move the rail. */
	int height = bottom ? available : catalog_height(dock, menu_width, available, scale);
	atom_min_size(dock->menu_parent, menu_width, height);
}

static void prepare_desktop_go(atom_widget *win, int inner_width, void *data)
{
	(void)data;
	int scaled = atom_widget_px(win, 1200);
	if (scaled <= 0)
		return;
	int width = (int)(((long)inner_width * 1200 + scaled / 2) / scaled);
	int height = (int)(((long)atom_geometry(win).h * 1200 + scaled / 2) / scaled);
	int top = MIN(desktop_go.top, MAX(0, height - 1));
	int end = MAX(top + 1, height - desktop_go.bottom);
	int menu_width = MIN(GO_MENU_WIDTH, width);
	int x = CLAMP(desktop_go.x, 0, width - menu_width);
	/* Its corner stays where it opened; it grows down from there. */
	int y = CLAMP(desktop_go.y, top, end - MIN(GO_MENU_HEIGHT, end - top));
	int menu_height = catalog_height(&desktop_menu, menu_width, end - y, scaled);
	atom_min_size(desktop_go.left, x, 0);
	atom_min_size(desktop_go.right, width - x - menu_width, 0);
	atom_min_size(desktop_go.above, 0, y);
	atom_min_size(desktop_go.below, 0, height - y - menu_height);
}

static bool desktop_go_layout(atom_widget *win)
{
	atom_widget *col = desktop_box(win, ATOM_VERTICAL);
	desktop_go.above = desktop_box(col, ATOM_VERTICAL);
	atom_widget *row = desktop_box(col, ATOM_HORIZONTAL);
	desktop_go.below = desktop_box(col, ATOM_VERTICAL);
	desktop_go.left = desktop_box(row, ATOM_VERTICAL);
	atom_widget *card = atom_box_add(row, ATOM_VERTICAL);
	desktop_go.right = desktop_box(row, ATOM_VERTICAL);
	if (!col || !row || !card || !desktop_go.above || !desktop_go.below ||
	    !desktop_go.left || !desktop_go.right)
		return false;
	atom_style(card, "card");
	atom_box_padding_set(card, 0);
	atom_expand(col, 1, 1);
	atom_expand(row, 1, 1);
	atom_expand(card, 1, 1);
	desktop_menu.menu_parent = card;
	atom_win_prepare_layout_set(win, prepare_desktop_go, NULL);
	return true;
}

static atom_widget *desktop_surface(uint32_t output, bool keyboard)
{
	unsigned anchors = ATOM_ANCHOR_TOP | ATOM_ANCHOR_BOTTOM |
		ATOM_ANCHOR_LEFT | ATOM_ANCHOR_RIGHT;
	atom_widget *win = atom_layer_add(keyboard ? "org.tamlinux.dock.go" :
		"org.tamlinux.dock.go-dismiss", output, ATOM_LAYER_OVERLAY, anchors, 0, 0);
	if (!win)
		return NULL;
	if (atom_layer_alpha_enable(win) != 0 ||
	    atom_on(win, ATOM_CLOSE, desktop_surface_closed, NULL) != 0) {
		atom_del(win);
		return NULL;
	}
	atom_style(win, "dock-desktop-go");
	atom_layer_exclusive_zone_set(win, -1);
	atom_layer_keyboard_set(win, keyboard);
	atom_win_button_press_set(win, desktop_press, &desktop_menu);
	return win;
}

static void desktop_go_click(const char *output, int x, int y)
{
	if (!output) {
		desktop_surface_closed(NULL, NULL);
		return;
	}
	if (popup_dock()) {
		close_menu();
		return;
	}
	struct atom_output_info outputs[MAX_OUTPUTS];
	size_t count = atom_outputs(outputs, MAX_OUTPUTS);
	size_t clicked = 0;
	while (clicked < count && strcmp(output, outputs[clicked].name))
		clicked++;
	if (clicked == count)
		return;
	refresh_catalog();
	desktop_menu.output = outputs[clicked];
	desktop_menu.menu = desktop_surface(outputs[clicked].id, true);
	if (!register_menu(&desktop_menu))
		return;
	desktop_go.x = x;
	desktop_go.y = y;
	if (find_dock(output)) {
		desktop_go.top = bottom ? 0 : BAR_HEIGHT;
		desktop_go.bottom = bottom ? BAR_HEIGHT : 0;
	}
	desktop_go.count = count;
	memcpy(desktop_go.outputs, outputs, count * sizeof(outputs[0]));
	for (size_t i = 0; i < count; i++) {
		if (i == clicked)
			continue;
		desktop_go.shields[i] = desktop_surface(outputs[i].id, false);
		if (!desktop_go.shields[i]) {
			close_menu();
			return;
		}
	}
	if (!desktop_go_layout(desktop_menu.menu)) {
		close_menu();
		return;
	}
	set_menu_route(&desktop_menu, "root");
}

static bool open_menu_route_mode(const char *input, const char *focused,
	const char *pointer, bool allow_toggle)
{
	if (popup_dock()) {
		close_menu();
		if (allow_toggle)
			return true;
	}
	refresh_catalog();
	bool pointer_mode = input && strcmp(input, "pointer") == 0;
	const char *route = menu_resolve(menu_data, pointer_mode ? "root" : input);
	const char *target = string(member(menu_data, route), "target");
	const char *action = string(member(menu_data, route), "action");
	if (*action) {
		run_menu_action(action, tam_jtree_get_boolean(
			member(member(menu_data, route), "capture")));
		return true;
	}
	if (*target)
		route = target;
	const char *output = (pointer_mode || !strcmp(route, "start")) ? pointer : focused;
	struct dock *dock = find_dock(output);
	if (!dock || !open_overlay(dock))
		return false;
	atom_widget *card = atom_box_add(dock->menu, ATOM_VERTICAL);
	if (!card) {
		close_menu();
		return false;
	}
	atom_style(card, "card");
	atom_box_padding_set(card, 0);
	atom_min_size(card, GO_MENU_WIDTH, 0);
	atom_expand(card, 1, 1);
	atom_align(card, ATOM_CENTER, bottom ? ATOM_END : ATOM_START);
	dock->menu_parent = card;
	atom_win_prepare_layout_set(dock->menu, prepare_catalog_overlay, dock);
	set_menu_route(dock, route);
	select_item(dock, PANEL_GO);
	return open_menu == dock;
}

static bool handle_menu_cmd(const char *verb, const char *route,
	const char *focused, const char *pointer, char *reply, size_t reply_size)
{
	if (!verb)
		return false;
	if (strcmp(verb, "ping") == 0) {
		g_strlcpy(reply, "ok", reply_size);
		return true;
	}
	if (strcmp(verb, "refresh") == 0) {
		refresh_catalog();
		g_strlcpy(reply, "ok", reply_size);
		return true;
	}
	if (strcmp(verb, "status") == 0) {
		refresh_catalog();
		size_t rows = menu_data && tam_jtree_is_type(menu_data, TAM_JTREE_OBJECT) ?
			(size_t)tam_jtree_object_length(menu_data) : 0;
		snprintf(reply, reply_size, "rows=%zu owner=tam-dock", rows);
		return true;
	}
	if (strcmp(verb, "toggle") == 0) {
		bool ok = open_menu_route_mode(route, focused, pointer, true);
		if (ok)
			g_strlcpy(reply, "ok", reply_size);
		return ok;
	}
	if (strcmp(verb, "summon") == 0) {
		bool ok = open_menu_route_mode(route, focused, pointer, false);
		if (ok)
			g_strlcpy(reply, "ok", reply_size);
		return ok;
	}
	return false;
}

static bool open_prompt_menu(tam_jtree *payload, const char *focused)
{
	struct dock *dock = find_dock(focused);
	if (!dock)
		return false;
	struct menu_prompt *prompt = menu_prompt_new(payload, open_menu ? open_menu->prompt : NULL);
	if (!prompt)
		return false;
	close_menu();
	if (!open_overlay(dock)) {
		menu_prompt_free(prompt);
		return false;
	}
	dock->prompt = prompt;
	if (!menu_prompt_show(prompt, dock->menu, &dock->menu_parent, bottom, OVERLAY_INSET)) {
		close_menu();
		return false;
	}
	return true;
}

static GDesktopAppInfo *pin_info(const char *id);

static bool popup_key_filter(atom_widget *window, uint32_t code,
	unsigned mods, const char *keysym, bool pressed, void *data);

static const char recording_route[] = "trigger.capture.screenrecord";

static void show_recording(atom_widget *widget, void *data)
{
	(void)widget;
	struct dock *dock = data;
	if (open_menu == dock && member(menu_data, recording_route))
		set_menu_route(dock, recording_route);
}

static int version_notes_width(const struct dock *dock)
{
	const struct atom_output_info *out = dock && dock->menu_output.width > 0 ?
		&dock->menu_output : (dock ? &dock->output : NULL);
	int avail_w = 0, avail_h = 0;
	if (out && out->width > 0 && out->height > 0) {
		int sc = out->scale > 0 ? out->scale : 1;
		avail_w = out->width / sc;
		avail_h = MAX(200, out->height / sc - BAR_HEIGHT - 24);
	}
	return version_notes_preferred_width(avail_w, avail_h);
}

static void show_bar_notes(atom_widget *button, void *data)
{
	(void)data;
	g_autofree char *notes = version_widget_notes();
	atom_tooltip_show(button, notes);
}

static tam_jtree *clock_entry(void);
static void update_clock(void);
static void refresh_settings(void);

/* Read the settings again as they are on disk now, so another widget's edit
 * is retained. False when they cannot be replaced safely. The caller releases
 * *latest, which is NULL when there is no file yet. */
static bool latest_settings(tam_jtree **latest)
{
	*latest = NULL;
	if (!settings_path)
		return false;
	struct stat stamp = {0}, current;
	*latest = load_object(settings_path, &stamp);
	if (!*latest && lstat(settings_path, &current) < 0 && errno == ENOENT) {
		g_autofree char *dir = g_path_get_dirname(settings_path);
		return tam_fs_mkdir_p(dir, 0700);
	}
	tam_jtree *version = member(*latest, "version");
	return tam_jtree_is_type(version, TAM_JTREE_INT) && tam_jtree_get_int(version) == 1 &&
		tam_jtree_is_type(member(*latest, "entries"), TAM_JTREE_OBJECT) &&
		stat(settings_path, &current) == 0 && same_file(&stamp, &current);
}

/* Replace these keys of the widget's entry. values is borrowed. */
static bool save_settings(const char *id, tam_jtree *values)
{
	tam_jtree *latest;
	bool saved = latest_settings(&latest) &&
		dock_save_settings(settings_path, latest, id, values);
	tam_jtree_put(latest);
	if (saved)
		refresh_settings();
	return saved;
}

/* Write fred.clock settings. values is borrowed; NULL cycles the format. */
static bool save_clock_settings(tam_jtree *values)
{
	bool saved;
	if (values) {
		saved = save_settings("fred.clock", values);
	} else {
		tam_jtree *latest;
		saved = latest_settings(&latest) && clock_save_format(settings_path, latest,
			clock_next_format(member(member(latest, "entries"), "fred.clock")));
		tam_jtree_put(latest);
		if (saved)
			refresh_settings();
	}
	if (saved)
		update_clock();
	return saved;
}

static bool cycle_clock(void)
{
	return save_clock_settings(NULL);
}

static atom_widget *replace_popup_body(struct dock *dock)
{
	atom_del(dock->menu_body);
	atom_widget *host = dock->menu_parent ? dock->menu_parent : dock->menu;
	atom_widget *col = atom_box_add(host, ATOM_VERTICAL);
	dock->menu_body = col;
	atom_box_padding_set(col, 8);
	atom_box_spacing_set(col, 4);
	return col;
}

static void show_timezone_page(struct dock *dock)
{
	atom_widget *col = replace_popup_body(dock);
	if (col)
		atom_expand(col, 1, 1);
	atom_widget *page = col ? atom_box_add(col, ATOM_VERTICAL) : NULL;
	if (page)
		atom_expand(page, 1, 1);
	if (!page || !clock_timezone(page))
		close_menu();
	else
		fit_popup(dock, MENU_WIDTH);
}

/* Ask an applet for its panel with its left edge at x, or centered below 0.
 * from_system gives it a way back to the gear's page. */
static bool open_applet(struct dock *dock, enum applet applet, int x,
	bool ephemeral, bool from_system)
{
	close_menu();
	const struct applet_place place = {
		.output = dock->output.name,
		.bottom = bottom,
		.x = x,
		.bar = BAR_HEIGHT,
		.gap = exclusive ? 0 : BAR_HEIGHT,
		.hover = ephemeral,
		.back = from_system,
	};
	if (!applet_open(applet, &place))
		return false;
	applet_dock = dock;
	note_menu_output(dock);
	dock->frozen = true;
	dock->menu_ephemeral = ephemeral;
	dock->popup_inside = false;
	select_item(dock, from_system ? PANEL_SYSTEM :
		applet == APPLET_CALENDAR ? PANEL_CLOCK : PANEL_APPLET + applet);
	return true;
}

/* The clock's panel is the calendar applet's. */
static bool open_calendar(struct dock *dock, int x, bool ephemeral)
{
	clock_refresh_on_open();
	return open_applet(dock, APPLET_CALENDAR, x, ephemeral, false);
}

/* Opened by name, a panel is a card in an overlay. That does not follow its
 * content the way a popup does. */
static void size_card(struct dock *dock, int width, int height)
{
	if (dock->menu_parent != dock->menu)
		atom_min_size(dock->menu_parent, width, height);
}

/* All of a scrolled page, or as much as the display has room for. */
static void fit_card(struct dock *dock, atom_widget *page, int width)
{
	const long px = MAX(1, atom_widget_px(dock->window, 1000));
	const long room = dock->menu_output.height * 1000L / px - BAR_HEIGHT;
	const long need = atom_widget_content_height(page, (int)((width - 16) * px / 1000)) *
		1000L / px + 17;
	size_card(dock, width, (int)MIN(need, room));
}

static void show_system(struct dock *dock);

static void back_to_system(atom_widget *button, void *data)
{
	(void)button;
	show_system(data);
}

/* A new page in the open panel. from_system puts the way back on top. */
static atom_widget *panel_page(struct dock *dock, bool from_system)
{
	atom_widget *col = replace_popup_body(dock);
	if (!col)
		return NULL;
	atom_expand(col, 1, 1);
	dock->from_system = from_system;
	if (from_system) {
		atom_widget *back = dock_button_add(col, "Back to System", back_to_system, dock);
		size_card(dock, MENU_WIDTH, MENU_HEIGHT);
		atom_focus(back);
	}
	return col;
}

static void arrange_displays(atom_widget *button, void *data)
{
	(void)button;
	struct dock *dock = data;
	open_applet(dock, APPLET_MONITOR, dock->menu_x, false, dock->from_system);
}

static bool fill_panel(struct dock *dock, atom_widget *col, enum panel_kind kind)
{
	switch (kind) {
	case PANEL_NETWORK: return network_panel(col, close_menu);
	case PANEL_BLUETOOTH: return bluetooth_panel(col, close_menu);
	case PANEL_AUDIO: return audio_panel(col, close_menu);
	case PANEL_DISPLAY:
		return (!applets_installed() ||
			dock_button_add(col, "Arrange displays", arrange_displays, dock)) &&
			display_panel(col, close_menu);
	case PANEL_TRAY: return tray_panel(col, close_menu);
	case PANEL_POWER: return power_panel(col, close_menu);
	case PANEL_NOTIFY: return notify_panel(col, close_menu);
	case PANEL_KEYBOARD_BOARD: return keyboard_board_panel(col, dock->menu, close_menu);
	default: return false;
	}
}

static void show_panel(struct dock *dock, enum panel_kind kind, bool from_system)
{
	atom_widget *col = panel_page(dock, from_system);
	if (!col || !fill_panel(dock, col, kind))
		close_menu();
	else
		fit_popup(dock, kind == PANEL_KEYBOARD_BOARD ? 0 : MENU_WIDTH);
}

static void show_tray_menu(struct dock *dock, size_t index)
{
	atom_widget *col = panel_page(dock, dock->from_system);
	if (!col || !tray_menu_panel(col, close_menu, index))
		close_menu();
	else
		fit_popup(dock, MENU_WIDTH);
}

static bool tray_open_popup(void *data, atom_widget *anchor, int x)
{
	struct dock *dock = data;
	struct atom_rect rect = {x, 0, 1, BAR_HEIGHT};
	if (!open_popup(dock, anchor, &rect, false))
		return false;
	select_item(dock, PANEL_TRAY);
	return true;
}

static void tray_ui_show(void *data)
{
	struct dock *dock = data;
	show_panel(dock, PANEL_TRAY, dock->from_system);
}

static void tray_ui_menu(void *data, size_t index)
{
	show_tray_menu(data, index);
}

static void show_keys(atom_widget *button, void *data)
{
	(void)button;
	show_panel(data, PANEL_KEYBOARD_BOARD, true);
}

static bool keyboard_page(struct dock *dock, atom_widget *col)
{
	atom_style(atom_label_add(col, "Keyboard"), "title");
	if (!keyboard_layout_visible())
		atom_style(atom_label_add(col, "One layout is set up."), "muted");
	return keyboard_layout_add(col, true) &&
		dock_button_add(col, "Show the keys and their shortcuts", show_keys, dock);
}

/* The panel of an item on the gear's page, unless an applet draws it. */
static bool fill_system_item(struct dock *dock, atom_widget *col, enum system_item item)
{
	static const enum panel_kind kinds[SYSTEM_ITEMS] = {
		[SYSTEM_NETWORK] = PANEL_NETWORK, [SYSTEM_BLUETOOTH] = PANEL_BLUETOOTH,
		[SYSTEM_SOUND] = PANEL_AUDIO, [SYSTEM_DISPLAY] = PANEL_DISPLAY,
		[SYSTEM_NOTIFY] = PANEL_NOTIFY, [SYSTEM_TRAY] = PANEL_TRAY,
		[SYSTEM_POWER] = PANEL_POWER,
	};
	return item == SYSTEM_KEYBOARD ? keyboard_page(dock, col) :
		fill_panel(dock, col, kinds[item]);
}

static void pick_system_item(enum system_item item, void *data)
{
	struct dock *dock = data;
	dock->picked = item;
	const int applet = system_item_applet(item);
	if (applet >= 0) {
		open_applet(dock, applet, dock->menu_x, false, true);
		return;
	}
	atom_widget *col = panel_page(dock, true);
	if (!col || !fill_system_item(dock, col, item))
		close_menu();
	else
		fit_popup(dock, MENU_WIDTH);
}

static int system_width(const struct dock *dock);
static void show_version_notes_panel(struct dock *dock, bool from_system);

static void calendar_from_system(atom_widget *button, void *data)
{
	(void)button;
	struct dock *dock = data;
	clock_refresh_on_open();
	open_applet(dock, APPLET_CALENDAR, dock->menu_x, false, true);
}

static void version_from_system(atom_widget *button, void *data)
{
	(void)button;
	show_version_notes_panel(data, true);
}

static bool left_the_bar(const struct dock *dock, const char *id)
{
	for (size_t i = 0; i < dock->control_count; i++)
		if (dock->control_displaced[i] && !strcmp(dock->controls[i], id))
			return true;
	return false;
}

static void watch_display(void);

/* The gear's page. It has every control, and whatever the bar has no room
 * for. */
static void show_system(struct dock *dock)
{
#ifdef DOCK_DESIGNS
	if (design_now()) {
		design_show(dock);
		return;
	}
#endif
	/* The keyboard's page has a filter of its own. */
	if (dock->menu)
		atom_win_key_filter_set(dock->menu, popup_key_filter, dock);
	atom_widget *col = panel_page(dock, false);
	bool extra[SYSTEM_ITEMS] = {0};
	for (size_t i = SYSTEM_WEATHER; i < SYSTEM_ITEMS; i++)
		extra[i] = left_the_bar(dock, applet_id(system_item_applet(i)));
	size_card(dock, system_width(dock), 0);
	/* Taller than a small display, it scrolls; the keyboard goes along. */
	atom_widget *scroller = col ? atom_scroller_add(col) : NULL;
	atom_widget *page = scroller ? atom_box_add(scroller, ATOM_VERTICAL) : NULL;
	atom_expand(scroller, 1, 1);
	atom_box_padding_set(page, 0);
	atom_box_spacing_set(page, 4);
	if (!page || !system_panel(page, system_width(dock), extra, dock->picked, pick_system_item, dock)) {
		close_menu();
		return;
	}
	for (size_t i = 0; i < dock->control_count; i++) {
		const char *id = dock->controls[i];
		if (dock->control_displaced[i] && !strcmp(id, "fred.clock"))
			system_panel_button(clock_label(), "Calendar", calendar_from_system, dock);
		if (dock->control_displaced[i] && !strcmp(id, "fred.tamversion"))
			system_panel_button("Tamlinux version", "Version", version_from_system, dock);
		GDesktopAppInfo *app = dock->control_displaced[i] ? pin_info(id) : NULL;
		if (!app)
			continue;
		const char *name = g_app_info_get_display_name(G_APP_INFO(app));
		system_panel_button(name, name, desktop_launch, (void *)(id + 4));
		g_object_unref(app);
	}
	/* Recording, reminder, night light, silence and stay awake. */
	atom_widget *line = atom_box_add(page, ATOM_HORIZONTAL);
	atom_style(line, "card");
	atom_box_padding_set(line, 4);
	bar_widgets_add(line, "tamlinux.indicators", "", NULL, show_recording, dock);
	bar_widgets_refresh(true);
	watch_display();
	fit_popup(dock, system_width(dock));
	fit_card(dock, page, system_width(dock));
}

static atom_widget *register_panel(struct dock *dock, atom_widget *widget,
	enum panel_kind kind)
{
	if (dock->panel_count == PANEL_CONTROL_LIMIT) {
		atom_del(widget);
		return NULL;
	}
	dock->panels[dock->panel_count++] = (struct panel_control){widget, kind};
	return widget;
}

static atom_widget *keyboard_explorer_add(struct dock *dock, atom_widget *parent)
{
	atom_widget *button = atom_button_add(parent, "\xf3\xb0\x8c\x8c"); /* 󰌌 */
	if (button) {
		atom_style(button, "flat");
		atom_tooltip_set(button, keyboard_board_tooltip());
		return register_panel(dock, button, PANEL_KEYBOARD_BOARD);
	}
	return button;
}

static bool control_wanted(struct dock *dock, size_t index)
{
	const char *id = dock->controls[index];
	if (!strcmp(id, BLUETOOTH_ID))
		return bluetooth_visible();
	if (!strcmp(id, KEYBOARD_LAYOUT_ID))
		return keyboard_layout_visible();
	if (!strcmp(id, TRAY_ID))
		return tray_visible();
	if (!strcmp(id, POWER_ID))
		return power_visible();
	int applet = applet_find(id);
	return applet < 0 || applet_visible(applet);
}

/* Popups grow rightward from the anchor's left edge, so start the anchor
 * half a popup left of the widget's center. The compositor slides it back
 * on screen near an output edge. Coordinates are logical pixels. */
static const struct atom_rect *centered_under(atom_widget *widget, int fallback_x)
{
	static struct atom_rect rect;
	struct atom_rect area = atom_geometry(widget);
	int per_thousand = atom_widget_px(widget, 1000);
	int center = per_thousand > 0 && area.w > 0 ?
		(int)(((long)area.x + area.w / 2) * 1000 / per_thousand) : fallback_x;
	rect = (struct atom_rect){ MAX(center - MENU_WIDTH / 2, 0), 0, 1, BAR_HEIGHT };
	return &rect;
}

static struct panel_control hit_panel_widget(const struct dock *dock, atom_widget *hit)
{
	for (atom_widget *node = hit; node != NULL; node = atom_parent(node))
		for (size_t i = 0; i < dock->panel_count; i++)
			if (node == dock->panels[i].widget)
				return dock->panels[i];
	return (struct panel_control){0};
}

/* Open the panel for a matched widget, sharing the click layout. Hover
 * callers pass ephemeral with a centered anchor; clicks pass through the
 * press position. Tray opens only from hover: clicks stay with the tray's
 * own icon handling. */
static bool bar_open_panel(struct dock *dock, struct panel_control panel,
	const struct atom_rect *rect, bool ephemeral, bool middle);

/* A click or keypress inside an ephemeral popup pins it: later mouse-out
 * no longer closes it, and Esc or an outside click does. */
static void popup_pinned(atom_widget *hit, int x, int y, void *data)
{
	(void)hit;
	(void)x;
	(void)y;
	struct dock *dock = data;
	dock->menu_ephemeral = false;
}

/* Any non-Escape keypress with focus pins an ephemeral popup; Escape
 * keeps its dismiss binding. The event always passes through. */
static bool popup_key_filter(atom_widget *window, uint32_t code,
	unsigned mods, const char *keysym, bool pressed, void *data)
{
	(void)window;
	(void)mods;
	(void)keysym;
	struct dock *dock = data;
	if (pressed && dock->menu_ephemeral && code != ATOM_KEY_ESC)
		dock->menu_ephemeral = false;
	return false;
}

static void hover_cancel_close(struct dock *dock)
{
	if (dock->hover_close_timer) {
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_close_timer);
		dock->hover_close_timer = 0;
	}
}

static void hover_arm_close(struct dock *dock)
{
	if (popup_dock() != dock || !dock->menu_ephemeral)
		return;
	hover_cancel_close(dock);
	dock->hover_close_timer = atom_loop_timer(atom_main_loop(),
		EPHEMERAL_GRACE_MS, hover_close_fire, dock);
	if (!dock->hover_close_timer)
		hover_close_fire(dock);
}

static bool hover_close_fire(void *data)
{
	struct dock *dock = data;
	dock->hover_close_timer = 0;
	if (popup_dock() == dock && dock->menu_ephemeral &&
	    !dock->popup_inside && dock->hover_anchor == NULL)
		close_menu();
	return false;
}

static void panel_hovered(struct dock *dock, bool inside)
{
	dock->popup_inside = inside;
	if (inside)
		hover_cancel_close(dock);
	else
		hover_arm_close(dock);
}

static void popup_hover(atom_widget *window, bool inside, void *data)
{
	struct dock *dock = data;
	if (dock->menu == window)
		panel_hovered(dock, inside);
}

static int bar_width(const struct dock *dock)
{
	return (int)((long)atom_geometry(dock->window).w * 1000 /
		MAX(1, atom_widget_px(dock->window, 1000)));
}

static int system_width(const struct dock *dock)
{
#ifdef DOCK_DESIGNS
	if (design_now())
		return design_width();
#endif
	return MIN(SYSTEM_WIDTH, bar_width(dock));
}

/* The gear's page as an overlay at the end of the bar. A popup needs input of
 * the dock's own: a key has none, and a click on an applet's Back button is
 * the applet's. */
static bool open_system_overlay(struct dock *dock)
{
	close_menu();
	if (!open_overlay(dock))
		return false;
	atom_widget *card = atom_box_add(dock->menu, ATOM_VERTICAL);
	if (!card) {
		close_menu();
		return false;
	}
	atom_style(card, "card");
	atom_box_padding_set(card, 0);
	atom_expand(card, 1, 1);
	atom_align(card, ATOM_END, bottom ? ATOM_END : ATOM_START);
	dock->menu_parent = card;
	/* An applet's panel opened from here goes to the same end. */
	dock->menu_x = bar_width(dock);
	return true;
}

static void applet_panel_changed(enum applet applet, enum applet_panel state)
{
	(void)applet;
	struct dock *dock = applet_dock;
	if (!dock)
		return;
	switch (state) {
	case APPLET_OPEN:
		break;
	case APPLET_CLOSED:
		applet_panel_gone();
		break;
	case APPLET_ENTERED:
	case APPLET_LEFT:
		panel_hovered(dock, state == APPLET_ENTERED);
		break;
	case APPLET_PINNED:
		dock->menu_ephemeral = false;
		break;
	case APPLET_BACK: {
		applet_panel_gone();
		const struct atom_rect anchor = {dock->menu_x, 0, 1, BAR_HEIGHT};
		if (!open_popup_sized(dock, dock->window, &anchor, system_width(dock), false) &&
		    !open_system_overlay(dock))
			break;
		select_item(dock, PANEL_SYSTEM);
		show_system(dock);
		break;
	}
	}
}

static bool hover_open_fire(void *data);

static void bar_widget_hover(atom_widget *window, atom_widget *hover, void *data)
{
	struct dock *dock = data;
	if (dock->window != window)
		return;
	struct panel_control panel = hit_panel_widget(dock, hover);
	atom_widget *owner = panel.widget;
	if (owner == NULL) {
		if (dock->hover_open_timer) {
			atom_loop_timer_cancel(atom_main_loop(),
				dock->hover_open_timer);
			dock->hover_open_timer = 0;
		}
		dock->hover_anchor = NULL;
		dock->hover_panel = PANEL_NONE;
		hover_arm_close(dock);
		return;
	}
	if (popup_dock() == dock && !dock->menu_ephemeral)
		return;
	if (popup_dock() == dock && dock->menu_ephemeral) {
		if (dock->hover_panel == panel.kind) {
			hover_cancel_close(dock);
			dock->hover_anchor = owner;
			return;
		}
		close_menu();
	}
	dock->hover_anchor = owner;
	dock->hover_panel = panel.kind;
	hover_cancel_close(dock);
	if (dock->hover_open_timer)
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_open_timer);
	dock->hover_open_timer = atom_loop_timer(atom_main_loop(),
		HOVER_OPEN_MS, hover_open_fire, dock);
	if (!dock->hover_open_timer)
		hover_open_fire(dock);
}

static bool hover_open_fire(void *data)
{
	struct dock *dock = data;
	dock->hover_open_timer = 0;
	if (popup_dock() != NULL || dock->hover_anchor == NULL)
		return false;
	struct panel_control panel = hit_panel_widget(dock, dock->hover_anchor);
	atom_widget *anchor = panel.widget;
	if (anchor == NULL || anchor != dock->hover_anchor)
		return false;
	/* Center like a click at the widget middle so the panel covers it. */
	struct atom_rect rect = *centered_under(anchor, 0);
	if (!bar_open_panel(dock, panel, &rect, true, false) ||
	    popup_dock() != dock) {
		dock->hover_anchor = NULL;
		dock->hover_panel = PANEL_NONE;
		return false;
	}
	dock->hover_panel = panel.kind;
	dock->hover_anchor = anchor;
	return false;
}

/* Shared panel opener for clicks and hover. middle selects the clock
 * timezone view; hover always passes false. */
static bool open_panel_of(struct dock *dock, struct panel_control panel,
	const struct atom_rect *rect, bool ephemeral, bool middle)
{
	if (is_applet(panel.kind)) {
		open_applet(dock, panel.kind - PANEL_APPLET, rect->x, ephemeral, false);
		return true;
	}
	switch (panel.kind) {
	case PANEL_GO: {
		struct atom_rect area = atom_geometry(panel.widget);
		int scale = atom_widget_px(panel.widget, 1200);
		int x = scale ? (int)((long)area.x * 1200 / scale) : rect->x;
		struct atom_rect anchor = {x, 0, 1, BAR_HEIGHT};
		if (open_popup_sized(dock, panel.widget, &anchor, GO_MENU_WIDTH, ephemeral))
			set_menu_route(dock, "root");
		return true;
	}
	case PANEL_CLOCK:
		if (!middle)
			open_calendar(dock, centered_under(panel.widget, rect->x)->x, ephemeral);
		else if (open_popup(dock, dock->window, centered_under(panel.widget, rect->x),
		    ephemeral))
			show_timezone_page(dock);
		return true;
	case PANEL_TRAY:
	case PANEL_NETWORK:
	case PANEL_BLUETOOTH:
	case PANEL_AUDIO:
	case PANEL_DISPLAY:
	case PANEL_NOTIFY:
	case PANEL_POWER:
	case PANEL_KEYBOARD_BOARD:
		if (open_popup(dock, dock->window, rect, ephemeral))
			show_panel(dock, panel.kind, false);
		return true;
	case PANEL_VERSION:
		if (!middle &&
		    open_popup_sized(dock, dock->window, rect,
		    version_notes_width(dock), ephemeral))
			show_version_notes_panel(dock, false);
		return true;
	case PANEL_SYSTEM:
		if (open_popup_sized(dock, dock->window, rect, system_width(dock), ephemeral)) {
			dock->picked = SYSTEM_NETWORK;
			show_system(dock);
		}
		return true;
	case PANEL_NONE:
	case PANEL_APPLET:
	case PANEL_KIND_COUNT:
		return false;
	}
	return false;
}

static bool bar_open_panel(struct dock *dock, struct panel_control panel,
	const struct atom_rect *rect, bool ephemeral, bool middle)
{
	const bool opened = open_panel_of(dock, panel, rect, ephemeral, middle);
	/* open_applet has selected the applets' own items. */
	if (opened && !is_applet(panel.kind))
		select_item(dock, panel.kind);
	return opened;
}

/* Middle/right gestures run before the shared panel pass so a press never
 * opens a panel it was meant to act on. Left (and right where it opened
 * before) falls through to bar_open_panel with the press position. */
static bool bar_press(atom_widget *hit, int x, int y,
	enum atom_pointer_button button, void *data)
{
	(void)y;
	struct dock *dock = data;
	/* A press wins over a pending hover-open: it opens permanent. */
	if (dock->hover_open_timer) {
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_open_timer);
		dock->hover_open_timer = 0;
	}
	dock->hover_anchor = NULL;
	dock->hover_panel = PANEL_NONE;
	struct atom_rect anchor = {x, 0, 1, BAR_HEIGHT};
	struct panel_control panel = hit_panel_widget(dock, hit);
	if (panel.widget)
		hit = panel.widget;
	if (is_applet(panel.kind)) {
		/* The monitor's right click is Night Light, which the dock has. */
		if (button == ATOM_POINTER_RIGHT &&
		    panel.kind - PANEL_APPLET == APPLET_MONITOR) {
			display_toggle_nightlight();
			return true;
		}
		/* System information has no right click of its own: it opens. */
		if (button == ATOM_POINTER_LEFT || (button == ATOM_POINTER_RIGHT &&
		    panel.kind - PANEL_APPLET == APPLET_SYSINFO))
			return bar_open_panel(dock, panel, &anchor, false, false);
		applet_click(panel.kind - PANEL_APPLET, button == ATOM_POINTER_MIDDLE);
		return true;
	}
	switch (panel.kind) {
	case PANEL_GO:
		return button == ATOM_POINTER_LEFT &&
			bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_CLOCK:
		if (button == ATOM_POINTER_RIGHT) {
			if (!cycle_clock() && dock->window)
				atom_tooltip_show(hit, "Could not save clock format");
			return true;
		}
		return bar_open_panel(dock, panel, &anchor, false,
			button == ATOM_POINTER_MIDDLE);
	case PANEL_NETWORK:
		if (button == ATOM_POINTER_MIDDLE) {
			network_refresh();
			return true;
		}
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_BLUETOOTH:
		if (button == ATOM_POINTER_RIGHT) {
			bluetooth_toggle_power();
			return true;
		}
		if (button == ATOM_POINTER_MIDDLE) {
			bluetooth_refresh();
			return true;
		}
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_AUDIO:
		if (button == ATOM_POINTER_RIGHT) {
			audio_toggle_mute();
			return true;
		}
		if (button == ATOM_POINTER_MIDDLE) {
			audio_refresh();
			return true;
		}
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_DISPLAY:
		if (button == ATOM_POINTER_RIGHT) {
			display_toggle_nightlight();
			return true;
		}
		if (button == ATOM_POINTER_MIDDLE) {
			display_refresh();
			return true;
		}
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_NOTIFY:
		if (button == ATOM_POINTER_RIGHT) {
			notify_silence(!notify_silenced());
			return true;
		}
		if (button == ATOM_POINTER_MIDDLE)
			return true;
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_POWER:
		if (button == ATOM_POINTER_RIGHT) {
			power_toggle_percentage();
			return true;
		}
		if (button == ATOM_POINTER_MIDDLE) {
			power_refresh();
			return true;
		}
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_KEYBOARD_BOARD:
		if (button == ATOM_POINTER_MIDDLE)
			return true;
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_VERSION:
		if (button == ATOM_POINTER_MIDDLE)
			return false;
		return bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_SYSTEM:
		return button == ATOM_POINTER_MIDDLE ||
			bar_open_panel(dock, panel, &anchor, false, false);
	case PANEL_NONE:
	case PANEL_TRAY:
	case PANEL_APPLET:
	case PANEL_KIND_COUNT:
		break;
	}
	if (button == ATOM_POINTER_MIDDLE)
		return false;
	if (bar_widgets_recording_idle(hit)) {
		if (member(menu_data, recording_route) &&
		    open_popup_sized(dock, hit, &anchor, GO_MENU_WIDTH, false)) {
			set_menu_route(dock, recording_route);
			dock->recording_button = hit;
			select_item(dock, SELECT_RECORDING);
		}
		return true;
	}
	if (hit != dock->window && hit != dock->shown &&
	    hit != dock->gap_left && hit != dock->gap_right && hit != dock->center &&
	    atom_data_get(hit) != dock)
		return false;
	if (open_popup_sized(dock, dock->window, &anchor, GO_MENU_WIDTH, false)) {
		set_menu_route(dock, "");
		select_item(dock, PANEL_GO);
	}
	return true;
}

static const char *entry_id(tam_jtree *entry)
{
	return tam_jtree_is_type(entry, TAM_JTREE_STRING) ?
		tam_jtree_get_string(entry) : string(entry, "id");
}

static GDesktopAppInfo *pin_info(const char *id)
{
	if (strncmp(id, "app:", 4) != 0 || !g_str_has_suffix(id, ".desktop") ||
	    strchr(id, '/') || id[4] == '-')
		return NULL;
	return g_desktop_app_info_new(id + 4);
}

/* The gear, the last item of the bar. */
static atom_widget *add_system(struct dock *dock, atom_widget *row);

static const char *item_style(bool selected, bool alert);

static void applet_icon_sync(atom_widget *canvas, enum applet applet)
{
	const struct atom_theme *t = atom_theme_get();
	const char *label = applet_label(applet);
	const int font_pt = atom_theme_metric(t, "button", "flat", NULL, "font");
	const int pad_x = atom_theme_metric(t, "button", "flat", NULL, "pad-x");
	const int pad_y = atom_theme_metric(t, "button", "flat", NULL, "pad-y");
	const int border = atom_theme_core_metric(t, "border");
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, font_pt);
	const int scale = MAX(1, atom_widget_px(canvas, 1200));
	int tw_log = font_pt;
	int th_log = font_pt;
	if (font && *label) {
		const int tw = atom_text_width(font, label, strlen(label));
		tw_log = (int)(((long)tw * 1200 + scale - 1) / scale);
		th_log = (int)(((long)font->line_h * 1200 + scale - 1) / scale);
	}
	atom_min_size(canvas, tw_log + 2 * pad_x + 2 * border,
		th_log + 2 * pad_y + 2 * border);
	atom_canvas_redraw(canvas);
}

static void applet_icon_draw(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	const size_t packed = GPOINTER_TO_SIZE(data);
	const struct dock *dock = &docks[packed / APPLET_COUNT];
	const enum applet applet = (enum applet)(packed % APPLET_COUNT);
	const bool selected = dock->selected == (int)(PANEL_APPLET + applet);
	const bool alert = applet_alert(applet);
	const char *style = item_style(selected, alert);
	const struct atom_theme *t = atom_theme_get();
	if (selected) {
		const int radius = atom_widget_px(canvas,
			atom_theme_metric(t, "button", style, NULL, "radius"));
		const int border = MAX(1, atom_widget_px(canvas,
			atom_theme_core_metric(t, "border")));
		atom_draw_rrect(s, area, radius,
			atom_theme_color(t, "button", style, NULL, "bg"));
		atom_draw_rrect_border(s, area, radius, border,
			atom_theme_color(t, "button", style, NULL, "border"));
	}
	const char *label = applet_label(applet);
	const int font_pt = atom_theme_metric(t, "button", style, NULL, "font");
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, font_pt);
	if (!font || !*label)
		return;
	const int border = atom_widget_px(canvas,
		atom_theme_core_metric(t, "border"));
	const int pad = atom_widget_px(canvas,
		atom_theme_metric(t, "button", style, NULL, "pad-x")) + border;
	const int avail = area.w - 2 * pad;
	const size_t len = strlen(label);
	const int tw = atom_text_width(font, label, len);
	const int x = area.x + pad + (tw < avail ? (avail - tw) / 2 : 0);
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	atom_color fg = 0;
	const char *color = applet_color(applet);
	if (!*color || !atom_color_parse(color, &fg))
		fg = atom_theme_color(t, "button", style, NULL, "fg");
	atom_text_draw_fit(s, font, x, y, label, len, MAX(1, avail), fg);
}

static atom_widget *applet_icon_add(struct dock *dock, atom_widget *row,
	enum applet applet)
{
	const size_t packed = (size_t)(dock - docks) * APPLET_COUNT + (size_t)applet;
	atom_widget *canvas = atom_canvas_add(row, applet_icon_draw,
		GSIZE_TO_POINTER(packed));
	if (canvas)
		applet_icon_sync(canvas, applet);
	return canvas;
}

static atom_widget *add_control(struct dock *dock, atom_widget *row, const char *id)
{
	if (!strcmp(id, SYSTEM_ID))
		return dock->system ? NULL : add_system(dock, row);
	if (!strcmp(id, KEYBOARD_LAYOUT_ID))
		return keyboard_layout_add(row, false);
	if (!strcmp(id, KEYBOARD_EXPLORER_ID))
		return keyboard_explorer_add(dock, row);
	if (!strcmp(id, "fred.tamversion")) {
		atom_widget *version = version_widget_add(row, show_bar_notes,
			NULL, false);
		return version ? register_panel(dock, version, PANEL_VERSION) : NULL;
	}
	if (strcmp(id, "fred.clock") == 0) {
		atom_widget *clock = atom_button_add(row, clock_label());
		if (clock) {
			atom_style(clock, "flat");
			return register_panel(dock, clock, PANEL_CLOCK);
		}
		return clock;
	}
	int applet = applet_find(id);
	if (applet >= 0) {
		if (applet == APPLET_AGENTS) {
			atom_widget *item = applet_icon_add(dock, row, applet);
			if (item) {
				atom_visible_set(item, applet_visible(applet));
				return register_panel(dock, item, PANEL_APPLET + applet);
			}
			return item;
		}
		atom_widget *item = atom_button_add(row, applet_label(applet));
		if (item) {
			atom_style(item, applet_alert(applet) ? "danger" : "flat");
			atom_visible_set(item, applet_visible(applet));
			return register_panel(dock, item, PANEL_APPLET + applet);
		}
		return item;
	}
	if (!strcmp(id, NETWORK_ID)) {
		atom_widget *network = atom_button_add(row, network_label());
		if (network) {
			atom_style(network, "flat");
			return register_panel(dock, network, PANEL_NETWORK);
		}
		return network;
	}
	if (!strcmp(id, BLUETOOTH_ID)) {
		atom_widget *bluetooth = atom_button_add(row, bluetooth_label());
		if (bluetooth) {
			atom_style(bluetooth, "flat");
			atom_visible_set(bluetooth, bluetooth_visible());
			return register_panel(dock, bluetooth, PANEL_BLUETOOTH);
		}
		return bluetooth;
	}
	if (!strcmp(id, AUDIO_ID)) {
		atom_widget *audio = atom_button_add(row, audio_label());
		if (audio) {
			atom_style(audio, "flat");
			return register_panel(dock, audio, PANEL_AUDIO);
		}
		return audio;
	}
	if (!strcmp(id, DISPLAY_ID)) {
		atom_widget *display = atom_button_add(row, display_label());
		if (display) {
			atom_style(display, "flat");
			return register_panel(dock, display, PANEL_DISPLAY);
		}
		return display;
	}
	if (!strcmp(id, NOTIFY_ID)) {
		atom_widget *notify = atom_button_add(row, notify_label());
		if (notify) {
			atom_style(notify, "flat");
			return register_panel(dock, notify, PANEL_NOTIFY);
		}
		return notify;
	}
	if (!strcmp(id, POWER_ID)) {
		atom_widget *power = atom_button_add(row, power_label());
		if (power) {
			atom_style(power, "flat");
			atom_visible_set(power, power_visible());
			return register_panel(dock, power, PANEL_POWER);
		}
		return power;
	}
	if (!strcmp(id, TRAY_ID)) {
		struct tray_actions actions = {
			.dock = dock,
			.popup = tray_open_popup,
			.show_panel = tray_ui_show,
			.show_menu = tray_ui_menu,
		};
		atom_widget *tray = tray_bar_add(row, &actions);
		if (tray) {
			atom_visible_set(tray, tray_visible());
			return register_panel(dock, tray, PANEL_TRAY);
		}
		return tray;
	}
	if (bar_widgets_supported(id)) {
		atom_widget *group = bar_widgets_add(row, id, dock->output.name,
			&dock->frozen, show_recording, dock);
		if (group)
			atom_data_set(group, dock);
		return group;
	}
	GDesktopAppInfo *app = pin_info(id);
	if (!app)
		return NULL;
	atom_widget *pin = add_app(row, id + 4, g_app_info_get_display_name(G_APP_INFO(app)));
	g_object_unref(app);
	return pin;
}

static void add_attention(struct dock *dock, atom_widget *row)
{
	if (dock->attention_added)
		return;
	dock->attention_added = true;
	for (size_t i = 0; i < ATTENTION_COUNT; i++) {
		dock->attention[i] = add_control(dock, row, attention[i].id);
		if (dock->attention[i])
			atom_visible_set(dock->attention[i], false);
	}
}

static atom_widget *add_system(struct dock *dock, atom_widget *row)
{
	atom_widget *gear = atom_button_add(row, "\xef\x80\x93");
	if (!gear)
		return NULL;
	atom_style(gear, "flat");
	atom_tooltip_set(gear, "Settings and controls");
	dock->system = register_panel(dock, gear, PANEL_SYSTEM);
	return dock->system;
}

static const char *const groups[] = { "left", "center", "right" };

static bool group_has(size_t group, const char *wanted)
{
	tam_jtree *sections = member(layout, "layout");
	tam_jtree *entries = member(sections, groups[group]);
	if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
		return false;
	size_t n = tam_jtree_array_length(entries);
	for (size_t i = 0; i < n && i < GROUP_LIMIT; i++)
		if (!strcmp(entry_id(tam_jtree_array_get_idx(entries, i)), wanted))
			return true;
	return false;
}

static atom_widget *add_group(struct dock *dock, atom_widget *row, size_t group)
{
	tam_jtree *sections = member(layout, "layout");
	tam_jtree *entries = member(sections, groups[group]);
	if (!sections && group == 1) {
		atom_widget *clock = add_control(dock, row, "fred.clock");
		if (clock) {
			dock->anchor_index = dock->control_count;
			dock->controls[dock->control_count] = "fred.clock";
			dock->control_widgets[dock->control_count] = clock;
			dock->control_displaced[dock->control_count] = false;
			dock->control_count++;
		}
		return clock;
	}
	if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
		return NULL;
	atom_widget *configured = NULL, *clock = NULL;
	size_t configured_index = SIZE_MAX, clock_index = SIZE_MAX;
	const char *wanted = string(layout, "centerAnchor");
	size_t n = tam_jtree_array_length(entries);
	for (size_t i = 0; i < n && i < GROUP_LIMIT; i++) {
		const char *id = entry_id(tam_jtree_array_get_idx(entries, i));
		if (group == 2 && !strcmp(id, "fred.agents"))
			add_attention(dock, row);
		atom_widget *control = add_control(dock, row, id);
		if (!control)
			continue;
		size_t index = dock->control_count;
		dock->controls[index] = id;
		dock->control_widgets[index] = control;
		dock->control_displaced[index] = false;
		dock->control_count++;
		if (!configured && strcmp(id, wanted) == 0 && strcmp(id, "tamlinux.indicators") != 0) {
			configured = control;
			configured_index = index;
		}
		if (!clock && strcmp(id, "fred.clock") == 0) {
			clock = control;
			clock_index = index;
		}
	}
	if (group == 1) {
		dock->clock_anchor = clock;
		dock->anchor_index = configured ? configured_index : clock_index;
	}
	return configured ? configured : clock;
}

static tam_jtree *clock_entry(void)
{
	return member(member(settings, "entries"), "fred.clock");
}

static bool clock_enabled(void)
{
	if (hidden)
		return false;
	tam_jtree *sections = member(layout, "layout");
	if (!sections)
		return true;
	for (size_t i = 0; i < G_N_ELEMENTS(groups); i++) {
		tam_jtree *entries = member(sections, groups[i]);
		if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
			continue;
		size_t count = MIN(tam_jtree_array_length(entries), GROUP_LIMIT);
		for (size_t j = 0; j < count; j++)
			if (!strcmp(entry_id(tam_jtree_array_get_idx(entries, j)), "fred.clock"))
				return true;
	}
	return false;
}

static void update_clock(void)
{
	if (!clock_update(clock_entry(), clock_enabled()))
		return;
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		for (size_t j = 0; j < dock->panel_count; j++) {
			if (dock->panels[j].kind != PANEL_CLOCK)
				continue;
			atom_widget *widget = dock->panels[j].widget;
			atom_button_text_set(widget, clock_label());
		}
	}
}

static bool control_on_bar(const struct dock *dock, const char *id)
{
	for (size_t i = 0; i < dock->control_count; i++)
		if (!strcmp(dock->controls[i], id))
			return !dock->control_displaced[i];
	return false;
}

static bool attention_wanted(const struct dock *dock, size_t index)
{
	const enum panel_kind kind = attention[index].kind;
	if (control_on_bar(dock, attention[index].id))
		return false;
	/* Its open panel keeps it: reading the notifications clears them. */
	return dock->selected == (int)kind ||
		(kind == PANEL_NOTIFY ? notify_unseen() > 0 :
		kind == PANEL_POWER ? power_low() :
		kind == PANEL_AUDIO ? audio_muted() : network_down());
}

static void update_attention(struct dock *dock)
{
	for (size_t i = 0; i < ATTENTION_COUNT; i++)
		if (dock->attention[i])
			atom_visible_set(dock->attention[i], attention_wanted(dock, i));
}

/* Whether the bar shows this widget of a panel now. */
static bool item_shown(struct dock *dock, atom_widget *widget)
{
	for (size_t i = 0; i < ATTENTION_COUNT; i++)
		if (dock->attention[i] == widget)
			return attention_wanted(dock, i);
	for (size_t i = 0; i < dock->control_count; i++)
		if (dock->control_widgets[i] == widget)
			return control_wanted(dock, i) && !dock->control_displaced[i];
	return true;
}

static const char *item_style(bool selected, bool alert)
{
	if (selected)
		return alert ? "dock-selected-danger" : "dock-selected";
	return alert ? "danger" : "flat";
}

static bool in_shown_row(const struct dock *dock, atom_widget *widget)
{
	while (widget && widget != dock->shown)
		widget = atom_parent(widget);
	return widget != NULL;
}

/* Draw the dock's bar items for dock->selected. The gear stands in for an
 * item that the bar does not show. */
static void mark_selected(struct dock *dock)
{
	bool shown = dock->selected == PANEL_NONE || dock->selected == SELECT_RECORDING;
	for (size_t j = 0; j < dock->panel_count && !shown; j++)
		shown = dock->selected == (int)dock->panels[j].kind &&
			in_shown_row(dock, dock->panels[j].widget) &&
			item_shown(dock, dock->panels[j].widget);
	dock->marked_system = !shown;
	for (size_t j = 0; j < dock->panel_count; j++) {
		const enum panel_kind kind = dock->panels[j].kind;
		const bool on = dock->selected == (int)kind ||
			(kind == PANEL_SYSTEM && dock->marked_system);
		if (kind == PANEL_TRAY)
			tray_bar_select(dock->panels[j].widget, on);
		else if (kind == PANEL_APPLET + APPLET_AGENTS)
			atom_canvas_redraw(dock->panels[j].widget);
		else
			atom_style(dock->panels[j].widget, item_style(on,
				is_applet(kind) && applet_alert(kind - PANEL_APPLET)));
	}
}

/* Selecting needs this dock's panel to be open; PANEL_NONE always applies. */
static void select_item(struct dock *dock, int item)
{
	if (item != PANEL_NONE && popup_dock() != dock)
		return;
	const int before = dock->selected;
	dock->selected = item;
	if (before == item || !dock->window)
		return;
	update_attention(dock);
	mark_selected(dock);
	design_status_changed();
	if (before == SELECT_RECORDING || item == SELECT_RECORDING)
		bar_widgets_recording_select(dock->recording_button,
			item == SELECT_RECORDING);
}

/* A panel's items follow its state. label is NULL when they draw themselves. */
static void items_changed(enum panel_kind kind, const char *label)
{
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		for (size_t j = 0; j < dock->panel_count; j++) {
			if (dock->panels[j].kind != kind)
				continue;
			atom_widget *widget = dock->panels[j].widget;
			atom_visible_set(widget, item_shown(dock, widget));
			if (kind == PANEL_APPLET + APPLET_AGENTS)
				applet_icon_sync(widget, APPLET_AGENTS);
			else if (label)
				atom_button_text_set(widget, label);
			else
				tray_bar_sync(widget);
			if (is_applet(kind) && kind != PANEL_APPLET + APPLET_AGENTS)
				atom_style(widget, item_style(dock->selected == (int)kind,
					applet_alert(kind - PANEL_APPLET)));
		}
	}
	system_panel_changed();
	design_status_changed();
}

static void applet_item_changed(enum applet applet)
{
	items_changed(PANEL_APPLET + applet, applet_label(applet));
}

static void network_changed(void) { items_changed(PANEL_NETWORK, network_label()); }
static void bluetooth_changed(void) { items_changed(PANEL_BLUETOOTH, bluetooth_label()); }
static void audio_changed(void) { items_changed(PANEL_AUDIO, audio_label()); }
static void display_changed(void) { items_changed(PANEL_DISPLAY, display_label()); }
static void tray_changed(void) { items_changed(PANEL_TRAY, NULL); }
static void power_changed(void) { items_changed(PANEL_POWER, power_label()); }

static void notify_changed(void)
{
	static bool silenced;
	items_changed(PANEL_NOTIFY, notify_label());
	notify_panel_refresh();
	if (silenced != notify_silenced()) {
		silenced = notify_silenced();
		bar_widgets_refresh(true);
	}
}

/* Persist the power percentage toggle. */
bool power_request_save(void)
{
	tam_jtree *values = power_settings_values();
	bool saved = save_settings(POWER_ID, values);
	tam_jtree_put(values);
	return saved;
}

/* Persist tray pin/hide changes. */
bool tray_request_save(void)
{
	tam_jtree *values = tray_settings_values();
	bool saved = save_settings(TRAY_ID, values);
	tam_jtree_put(values);
	return saved;
}

static void dock_closed(atom_widget *widget, void *data)
{
	struct dock *dock = data;
	if (popup_dock() == dock)
		close_menu();
	if (dock->hover_open_timer)
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_open_timer);
	dock->hover_open_timer = 0;
	if (dock->hover_close_timer)
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_close_timer);
	dock->hover_close_timer = 0;
	dock->menu_ephemeral = false;
	dock->popup_inside = false;
	dock->hover_anchor = NULL;
	dock->hover_panel = PANEL_NONE;
	dock->selected = PANEL_NONE;
	dock->recording_button = NULL;
	dock->panel_count = 0;
	dock->control_count = 0;
	dock->system = NULL;
	memset(dock->attention, 0, sizeof(dock->attention));
	dock->attention_added = false;
	memset(dock->control_displaced, 0, sizeof(dock->control_displaced));
	dock->window = NULL;
	atom_del(widget);
}

static atom_widget *add_go(struct dock *dock, atom_widget *row)
{
	atom_widget *go = atom_button_add(row, "Go");
	if (go)
		atom_style(go, "flat");
	return go ? register_panel(dock, go, PANEL_GO) : NULL;
}

/* The bar window has no padding, so its rows fill the bar's height and
 * the controls center vertically. A small end piece keeps the old inset
 * from the screen edges; with the row spacing it makes 10 pixels. */
static atom_widget *edge_add(struct dock *dock, atom_widget *row)
{
	atom_widget *edge = atom_box_add(row, ATOM_HORIZONTAL);
	if (edge) {
		atom_box_padding_set(edge, 0);
		atom_min_size(edge, 2, 0);
		atom_data_set(edge, dock);
	}
	return edge;
}

static atom_widget *gap_add(atom_widget *row)
{
	atom_widget *gap = atom_box_add(row, ATOM_HORIZONTAL);
	atom_box_padding_set(gap, 0);
	atom_expand(gap, 1, 1);
	return gap;
}

/* A center group without a rendered anchor is centered as a unit. */
static bool has_center_anchor(void)
{
	tam_jtree *sections = member(layout, "layout");
	if (!sections)
		return true;
	tam_jtree *entries = member(sections, "center");
	if (!tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
		return false;
	const char *wanted = string(layout, "centerAnchor");
	for (size_t i = 0; i < tam_jtree_array_length(entries) && i < GROUP_LIMIT; i++) {
		const char *id = entry_id(tam_jtree_array_get_idx(entries, i));
		if (strcmp(id, "fred.clock") == 0)
			return true;
		if (strcmp(id, wanted) == 0) {
			if (!strcmp(id, "fred.workspaces") || !strcmp(id, "fred.tamversion") ||
			    applet_find(id) >= 0 ||
			    !strcmp(id, NETWORK_ID) || !strcmp(id, BLUETOOTH_ID) ||
			    !strcmp(id, AUDIO_ID) || !strcmp(id, DISPLAY_ID) ||
			    !strcmp(id, TRAY_ID) || !strcmp(id, POWER_ID) ||
			    !strcmp(id, NOTIFY_ID) ||
			    !strcmp(id, KEYBOARD_LAYOUT_ID) || !strcmp(id, KEYBOARD_EXPLORER_ID) ||
			    !strcmp(id, SYSTEM_ID))
				return true;
			GDesktopAppInfo *app = pin_info(id);
			if (app) {
				g_object_unref(app);
				return true;
			}
		}
	}
	return false;
}

/* Test hook: with TAMLINUX_DOCK_ROW_LOG set, record what each bar had no room
 * for as "output width", then "full" or the IDs in the order they left. */
static void log_bar_row(struct dock *dock, int width, const char *left)
{
	const char *path = getenv("TAMLINUX_DOCK_ROW_LOG");
	FILE *log = path && *path ? fopen(path, "a") : NULL;
	if (!log)
		return;
	fprintf(log, "%s %d %s\n", dock->output.name, width, *left ? left : "full");
	fclose(log);
}

/* What a narrow display does without, first to last. The gear's page always
 * has the first group, so nothing is lost with them. Programs pinned to the
 * bar leave before the weather. The version and the clock go only where the
 * gear would have no room otherwise, on a display under about 640. Go, the
 * workspaces and the gear never leave. */
static const char *const leaving[] = {
	"fred.sysinfo", "fred.monitor", KEYBOARD_EXPLORER_ID, KEYBOARD_LAYOUT_ID, DISPLAY_ID,
	BLUETOOTH_ID, TRAY_ID, AUDIO_ID, NETWORK_ID, NOTIFY_ID, POWER_ID,
	"fred.tides", "fred.agents", "app:", "fred.weather", "tamlinux.indicators",
	"fred.tamversion", "fred.clock",
};

static void set_displaced(struct dock *dock, size_t index, bool displaced)
{
	atom_widget *widget = dock->control_widgets[index];
	dock->control_displaced[index] = displaced;
	if (!strcmp(dock->controls[index], "tamlinux.indicators"))
		bar_widgets_room(widget, !displaced);
	else if (strcmp(dock->controls[index], "fred.workspaces") != 0)
		atom_visible_set(widget, control_wanted(dock, index) && !displaced);
}

/* The next item to leave, or SIZE_MAX. Of two pinned programs the last goes. */
static size_t next_to_leave(const struct dock *dock)
{
	for (size_t i = 0; i < G_N_ELEMENTS(leaving); i++)
		for (size_t j = dock->control_count; j-- > 0;)
			if (!dock->control_displaced[j] &&
			    (!strcmp(leaving[i], "app:") ? !strncmp(dock->controls[j], "app:", 4) :
			     !strcmp(leaving[i], dock->controls[j])))
				return j;
	return SIZE_MAX;
}

static void fit_items(struct dock *dock, int width)
{
	bool before[CONTROL_LIMIT];
	memcpy(before, dock->control_displaced, sizeof(before));
	for (size_t i = 0; i < dock->control_count; i++)
		set_displaced(dock, i, false);
	update_attention(dock);
	g_autoptr(GString) left = g_string_new(NULL);
	while (!atom_box_fits(dock->row, width, false)) {
		const size_t next = next_to_leave(dock);
		if (next == SIZE_MAX)
			break;
		set_displaced(dock, next, true);
		/* Muted sound still has to show once its own item is gone. */
		update_attention(dock);
		g_string_append_printf(left, "%s%s", left->len ? "," : "", dock->controls[next]);
	}
	log_bar_row(dock, width, left->str);
	if (memcmp(before, dock->control_displaced, dock->control_count * sizeof(*before)) != 0)
		mark_selected(dock);
}

#ifdef DOCK_DESIGNS
#include "dock-designs.h"
#endif

static void prepare_bar(atom_widget *window, int width, void *data)
{
	(void)window;
	struct dock *dock = data;
	atom_widget *row = design_row(dock, width);
	if (!row) {
		row = dock->row;
		fit_items(dock, width);
		/* Without the center's own anchor, center on the clock. */
		const size_t index = dock->anchor_index;
		const bool shown = index == SIZE_MAX ||
			(control_wanted(dock, index) && !dock->control_displaced[index]);
		if (dock->anchor_shown != shown) {
			dock->anchor_shown = shown;
			atom_box_center_on(row, shown ? dock->bar_anchor : dock->clock_anchor,
				dock->gap_left, dock->gap_right);
		}
	}
	if (row == dock->shown)
		return;
	if (popup_dock() == dock)
		close_menu();
	atom_visible_set(dock->shown, false);
	atom_visible_set(row, true);
	dock->shown = row;
}


static bool add_dock(struct dock *dock)
{
	unsigned edge = bottom ? ATOM_ANCHOR_BOTTOM : ATOM_ANCHOR_TOP;
	dock->window = atom_layer_add("org.tamlinux.dock", dock->output.id,
		ATOM_LAYER_TOP, edge, 0, BAR_HEIGHT);
	if (!dock->window)
		return false;
	atom_layer_exclusive_zone_set(dock->window, exclusive ? BAR_HEIGHT : 0);
	atom_style(dock->window, "dock-bar");
	atom_on(dock->window, ATOM_CLOSE, dock_closed, dock);
	atom_win_button_press_set(dock->window, bar_press, dock);
	atom_win_widget_hover_set(dock->window, bar_widget_hover, dock);
	dock->anchor_index = SIZE_MAX;
	dock->row = atom_box_add(dock->window, ATOM_HORIZONTAL);
	if (!dock->row) {
		dock_closed(dock->window, dock);
		return false;
	}
	atom_box_spacing_set(dock->row, 8);
	edge_add(dock, dock->row);
	add_go(dock, dock->row);
	add_group(dock, dock->row, 0);
	dock->gap_left = gap_add(dock->row);
	dock->center = dock->clock_anchor = NULL;
	atom_widget *anchor;
	if (has_center_anchor()) {
		anchor = add_group(dock, dock->row, 1);
	} else {
		dock->center = atom_box_add(dock->row, ATOM_HORIZONTAL);
		atom_box_padding_set(dock->center, 0);
		atom_box_spacing_set(dock->center, 8);
		size_t before_center = dock->control_count;
		if (dock->center)
			add_group(dock, dock->center, 1);
		anchor = dock->control_count != before_center ? dock->center : NULL;
	}
	dock->gap_right = gap_add(dock->row);
	if (!group_has(2, "fred.agents"))
		add_attention(dock, dock->row);
	add_group(dock, dock->row, 2);
	/* The gear is always there. A layout that names it chooses the place. */
	if (!dock->system)
		add_system(dock, dock->row);
	edge_add(dock, dock->row);
	dock->bar_anchor = anchor;
	dock->anchor_shown = true;
	atom_box_center_on(dock->row, anchor, dock->gap_left, dock->gap_right);
	dock->shown = dock->row;
#ifdef DOCK_DESIGNS
	add_design_rows(dock);
#endif
	atom_win_prepare_layout_set(dock->window, prepare_bar, dock);
	return true;
}

static bool valid_layout(tam_jtree *doc)
{
	if (!doc)
		return false;
	tam_jtree *sections = NULL, *position = NULL, *anchor = NULL;
	bool has_sections = tam_jtree_object_get_ex(doc, "layout", &sections);
	bool has_position = tam_jtree_object_get_ex(doc, "position", &position);
	if (!(has_sections || has_position) ||
	    (has_sections && !tam_jtree_is_type(sections, TAM_JTREE_OBJECT)) ||
	    (has_position && position && !tam_jtree_is_type(position, TAM_JTREE_STRING)) ||
	    (tam_jtree_object_get_ex(doc, "centerAnchor", &anchor) &&
	     !tam_jtree_is_type(anchor, TAM_JTREE_STRING)))
		return false;
	for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); i++) {
		tam_jtree *entries = NULL;
		if (tam_jtree_object_get_ex(sections, groups[i], &entries) &&
		    !tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
			return false;
	}
	return true;
}

static void refresh_settings(void)
{
	tam_jtree *next = settings_path ? load_object(settings_path, &settings_stamp) : NULL;
	tam_jtree *version = member(next, "version");
	tam_jtree *entries = member(next, "entries");
	if (tam_jtree_is_type(version, TAM_JTREE_INT) && tam_jtree_get_int(version) == 1 &&
	    tam_jtree_is_type(entries, TAM_JTREE_OBJECT) && !tam_jtree_equal(settings, next)) {
		tam_jtree *indicator = member(entries, "tamlinux.indicators");
		tam_jtree *version_widget = member(entries, "fred.tamversion");
		tam_jtree *previous = member(settings, "entries");
		bool indicators_changed = !tam_jtree_equal(indicator,
			member(previous, "tamlinux.indicators"));
		bool version_changed = !tam_jtree_equal(version_widget,
			member(previous, "fred.tamversion"));
		if (indicators_changed || version_changed) {
			for (size_t i = 0; i < MAX_OUTPUTS; i++)
				if (docks[i].window)
					dock_closed(docks[i].window, &docks[i]);
			if (indicators_changed)
				bar_widgets_settings(indicator);
			if (version_changed)
				version_widget_settings(version_widget);
		}
		tam_jtree_put(settings);
		settings = next;
	} else {
		tam_jtree_put(next);
	}
}

static void send_applet_settings(void)
{
	tam_jtree *entries = member(settings, "entries");
	for (int i = 0; i < APPLET_COUNT; i++)
		applet_settings(i, member(entries, applet_id(i)));
}

/* The new layout differs from the current one only in its edge. */
static bool same_but_edge(tam_jtree *next)
{
	const char *text = tam_jtree_format(next, TAM_JTREE_COMPACT);
	tam_jtree *copy = text ? tam_jtree_parse_strict(text, strlen(text),
		TAM_JTREE_OBJECT) : NULL;
	if (!copy)
		return false;
	tam_jtree_object_del(copy, "position");
	tam_jtree *was = member(layout, "position");
	if (tam_jtree_is_type(was, TAM_JTREE_STRING))
		tam_jtree_object_add(copy, "position",
			tam_jtree_new_string(tam_jtree_get_string(was)));
	bool same = tam_jtree_equal(copy, layout);
	tam_jtree_put(copy);
	return same;
}

/* Move the open bars to the current edge. They keep their windows, so the
 * desktop makes room for them once instead of closing and reopening them. */
static void move_docks(void)
{
	desktop_surface_closed(NULL, NULL);
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		if (!dock->window)
			continue;
		if (popup_dock() == dock)
			close_menu();
		if (dock->hover_open_timer)
			atom_loop_timer_cancel(atom_main_loop(), dock->hover_open_timer);
		dock->hover_open_timer = 0;
		atom_layer_anchor_set(dock->window,
			bottom ? ATOM_ANCHOR_BOTTOM : ATOM_ANCHOR_TOP);
	}
}

static void refresh_layout(void)
{
	bool was_bottom = bottom;
	tam_jtree *next = layout_path ? load_object(layout_path, &layout_stamp) : NULL;
	if (valid_layout(next) && !tam_jtree_equal(next, layout)) {
		desktop_surface_closed(NULL, NULL);
		applets_forgive();
		bool keep = same_but_edge(next);
		for (size_t i = 0; i < MAX_OUTPUTS && !keep; i++)
			if (docks[i].window)
				dock_closed(docks[i].window, &docks[i]);
		tam_jtree_put(layout);
		layout = next;
	} else {
		tam_jtree_put(next);
	}
	bottom = strcmp(edge_override ? edge_override : string(layout, "position"),
		"bottom") == 0;
	if (bottom != was_bottom)
		move_docks();
	if (hidden_path) {
		struct stat flag;
		if (stat(hidden_path, &flag) == 0)
			hidden = true;
		else if (errno == ENOENT || errno == ENOTDIR)
			hidden = false;
	}
}

static bool selected_output(const struct atom_output_info *output, size_t index)
{
	if (!output_selection || !*output_selection || strcmp(output_selection, "all") == 0)
		return true;
	if (strcmp(output_selection, "first") == 0)
		return index == 0;
	return strcmp(output->name, output_selection) == 0;
}

/* Its state is only on the gear's page, so by default nothing asks for it
 * until that opens. */
static void watch_display(void)
{
	bool wanted = system_panel_open();
	for (size_t i = 0; i < MAX_OUTPUTS && !wanted; i++)
		wanted = docks[i].window && control_on_bar(&docks[i], DISPLAY_ID);
	display_update(member(member(settings, "entries"), DISPLAY_ID), wanted);
}

static bool refresh_outputs(void *unused)
{
	(void)unused;
	refresh_layout();
	refresh_settings();
	refresh_catalog();
	update_clock();
	struct atom_output_info outputs[MAX_OUTPUTS];
	size_t count = atom_outputs(outputs, MAX_OUTPUTS);
	if (open_menu == &desktop_menu) {
		bool changed = count != desktop_go.count ||
			(find_dock(desktop_menu.output.name) != NULL && hidden);
		for (size_t i = 0; !changed && i < count; i++) {
			const struct atom_output_info *prev = &desktop_go.outputs[i];
			changed = prev->id != outputs[i].id || prev->width != outputs[i].width ||
				prev->height != outputs[i].height || prev->scale != outputs[i].scale;
		}
		if (changed)
			close_menu();
	}
	if (hidden)
		count = 0;
	size_t selected = 0;
	for (size_t i = 0; i < count; i++)
		if (selected_output(&outputs[i], i))
			outputs[selected++] = outputs[i];
	count = selected;
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		if (!docks[i].window)
			continue;
		size_t found = 0;
		while (found < count && outputs[found].id != docks[i].output.id)
			found++;
		if (found < count) {
			if (popup_dock() == &docks[i] &&
			    (docks[i].menu_output.width != outputs[found].width ||
			     docks[i].menu_output.height != outputs[found].height ||
			     docks[i].menu_output.scale != outputs[found].scale))
				close_menu();
			docks[i].output = outputs[found];
		} else {
			dock_closed(docks[i].window, &docks[i]);
		}
	}
	for (size_t i = 0; i < count; i++) {
		struct dock *slot = NULL;
		for (size_t j = 0; j < MAX_OUTPUTS; j++) {
			if (docks[j].window && docks[j].output.id == outputs[i].id) {
				slot = NULL;
				break;
			}
			if (!docks[j].window && !slot)
				slot = &docks[j];
		}
		if (slot) {
			slot->output = outputs[i];
			add_dock(slot);
		}
	}
	bar_widgets_update();
	bar_widgets_refresh(false);
	keyboard_layout_update();
	version_widget_refresh();
	bool present[PANEL_KIND_COUNT] = {0};
	for (size_t i = 0; i < MAX_OUTPUTS; i++)
		for (size_t j = 0; j < docks[i].panel_count; j++)
			present[docks[i].panels[j].kind] = true;

	/* The gear has all of these, so they run wherever there is a bar. */
	tam_jtree *entries = member(settings, "entries");
	const bool gear = present[PANEL_SYSTEM];
	network_update(member(entries, NETWORK_ID), gear);
	bluetooth_update(member(entries, BLUETOOTH_ID), gear);
	audio_update(member(entries, AUDIO_ID), gear);
	tray_update(member(entries, TRAY_ID), layout, gear);
	power_update(member(entries, POWER_ID), gear);
	watch_display();
	send_applet_settings();
	applets_update(present + PANEL_APPLET);
	notify_toasts_sync();
	return true;
}

static const char *canonical_panel_id(const char *id)
{
	if (!id || !*id)
		return NULL;
	if (strcmp(id, "fred.clock") == 0 ||
	    strcmp(id, SYSTEM_ID) == 0 ||
	    applet_find(id) >= 0 ||
	    strcmp(id, "fred.tamversion") == 0 ||
	    strcmp(id, NETWORK_ID) == 0 ||
	    strcmp(id, BLUETOOTH_ID) == 0 ||
	    strcmp(id, AUDIO_ID) == 0 ||
	    strcmp(id, DISPLAY_ID) == 0 ||
	    strcmp(id, TRAY_ID) == 0 ||
	    strcmp(id, POWER_ID) == 0 ||
	    strcmp(id, NOTIFY_ID) == 0 ||
	    strcmp(id, KEYBOARD_EXPLORER_ID) == 0 ||
	    strcmp(id, DISK_SPEEDTEST_ID) == 0 ||
	    strcmp(id, CLIPBOARD_PANEL_ID) == 0)
		return id;
	return NULL;
}

static bool is_bar_panel_id(const char *id)
{
	if (!id)
		return false;
	if (strcmp(id, POWER_ID) == 0)
		return power_visible();
	if (strcmp(id, DISPLAY_ID) == 0)
		return display_visible();
	return strcmp(id, "fred.clock") == 0 ||
		applet_find(id) >= 0 ||
		strcmp(id, "fred.tamversion") == 0 ||
		strcmp(id, NETWORK_ID) == 0 ||
		strcmp(id, BLUETOOTH_ID) == 0 ||
		strcmp(id, AUDIO_ID) == 0 ||
		strcmp(id, NOTIFY_ID) == 0 ||
		strcmp(id, SYSTEM_ID) == 0 ||
		strcmp(id, KEYBOARD_EXPLORER_ID) == 0;
}

static void show_version_notes_panel(struct dock *dock, bool from_system)
{
	atom_widget *col = panel_page(dock, from_system);
	const int width = dock->menu_output.width / MAX(1, dock->menu_output.scale);
	if (col && width >= COMPONENTS_WIDTH + 16 &&
	    components_panel(col, dock->menu, version_installed(), MENU_HEIGHT - 20, close_menu)) {
		size_card(dock, COMPONENTS_WIDTH, MENU_HEIGHT);
		fit_popup(dock, COMPONENTS_WIDTH);
		return;
	}
	if (!col || !version_notes_panel(col)) {
		close_menu();
		return;
	}
	fit_popup(dock, version_notes_width(dock));
}

/* The bar item of a panel opened by name, or PANEL_NONE. */
static enum panel_kind named_panel_kind(const char *id)
{
	static const struct { const char *id; enum panel_kind kind; } kinds[] = {
		{ "fred.tamversion", PANEL_VERSION },
		{ NETWORK_ID, PANEL_NETWORK },
		{ BLUETOOTH_ID, PANEL_BLUETOOTH },
		{ AUDIO_ID, PANEL_AUDIO },
		{ DISPLAY_ID, PANEL_DISPLAY },
		{ TRAY_ID, PANEL_TRAY },
		{ POWER_ID, PANEL_POWER },
		{ NOTIFY_ID, PANEL_NOTIFY },
		{ KEYBOARD_EXPLORER_ID, PANEL_KEYBOARD_BOARD },
		{ SYSTEM_ID, PANEL_SYSTEM },
	};
	for (size_t i = 0; i < G_N_ELEMENTS(kinds); i++)
		if (!strcmp(id, kinds[i].id))
			return kinds[i].kind;
	return PANEL_NONE;
}

static bool open_panel_by_id(const char *focused, const char *raw_id)
{
	const char *id = canonical_panel_id(raw_id);
	if (!id)
		return false;
	struct dock *dock = find_dock(focused);
	if (!dock)
		return false;

	bool is_disk = strcmp(id, DISK_SPEEDTEST_ID) == 0;
	bool is_clipboard = strcmp(id, CLIPBOARD_PANEL_ID) == 0;
	char target_win[64] = "";
	char target_app[128] = "";
	if (is_clipboard)
		dock_compositor_focused_window(target_win, sizeof(target_win),
			target_app, sizeof(target_app));

	close_menu();
	int applet = applet_find(id);
	if (applet >= 0) {
		if (!open_applet(dock, applet, -1, false, false))
			return false;
		g_strlcpy(open_panel_id, id, sizeof(open_panel_id));
		return true;
	}
	if (strcmp(id, "fred.clock") == 0) {
		if (!open_calendar(dock, -1, false))
			return false;
		g_strlcpy(open_panel_id, id, sizeof(open_panel_id));
		return true;
	}
	if (strcmp(id, SYSTEM_ID) == 0) {
		if (!open_system_overlay(dock))
			return false;
		show_system(dock);
		if (open_menu != dock)
			return false;
		g_strlcpy(open_panel_id, id, sizeof(open_panel_id));
		select_item(dock, PANEL_SYSTEM);
		return true;
	}
	if (!open_overlay(dock))
		return false;
	atom_widget *card = atom_box_add(dock->menu, ATOM_VERTICAL);
	if (!card) {
		close_menu();
		return false;
	}
	atom_style(card, "card");
	atom_box_padding_set(card, 0);
	bool is_version = strcmp(id, "fred.tamversion") == 0;
	int avail_h = 500;
	if (dock->output.height > 0) {
		int sc = dock->output.scale > 0 ? dock->output.scale : 1;
		avail_h = MAX(200, dock->output.height / sc - BAR_HEIGHT - 24);
	}
	int card_w = is_disk ? 320 :
		(is_clipboard ? 640 :
		(is_version ? version_notes_width(dock) : MENU_WIDTH));
	int card_h = is_disk ? 0 :
		(is_clipboard ? MIN(520, avail_h) :
		500);
	atom_min_size(card, card_w, card_h);
	if (!is_disk)
		atom_expand(card, 1, 1);
	atom_align(card, ATOM_CENTER,
		(is_disk || is_clipboard) ? ATOM_CENTER : (bottom ? ATOM_END : ATOM_START));
	dock->menu_parent = card;

	if (is_disk) {
		if (!disk_speedtest_panel(card, close_menu)) {
			close_menu();
			return false;
		}
		g_strlcpy(open_panel_id, id, sizeof(open_panel_id));
		return open_menu == dock;
	}
	if (is_clipboard) {
		if (!clipboard_panel_show(card, dock->menu, close_menu, target_win, target_app)) {
			close_menu();
			return false;
		}
		g_strlcpy(open_panel_id, id, sizeof(open_panel_id));
		return open_menu == dock;
	}

	if (strcmp(id, "fred.tamversion") == 0)
		show_version_notes_panel(dock, false);
	else
		show_panel(dock, named_panel_kind(id), false);

	if (open_menu != dock)
		return false;
	g_strlcpy(open_panel_id, id, sizeof(open_panel_id));
	select_item(dock, named_panel_kind(id));
	return true;
}

static bool save_layout_field(const char *position_val, int transparent_val)
{
	if (!layout_path)
		return false;
	struct stat stamp = {0};
	tam_jtree *doc = load_object(layout_path, &stamp);
	if (!valid_layout(doc)) {
		tam_jtree_put(doc);
		if (layout) {
			const char *serialized = tam_jtree_format(layout, TAM_JTREE_COMPACT);
			doc = serialized ? tam_jtree_parse_strict(serialized, strlen(serialized),
				TAM_JTREE_OBJECT) : NULL;
		} else if (stat(layout_path, &stamp) < 0 && errno == ENOENT) {
			/* Nothing saved yet: start the file with the edge in use. */
			doc = tam_jtree_new_object();
			if (doc)
				tam_jtree_object_add(doc, "position",
					tam_jtree_new_string(bottom ? "bottom" : "top"));
		} else {
			return false;
		}
		if (!doc)
			return false;
	}
	if (position_val)
		tam_jtree_object_add(doc, "position", tam_jtree_new_string(position_val));
	if (transparent_val >= 0)
		tam_jtree_object_add(doc, "transparent",
			tam_jtree_new_boolean(transparent_val != 0));
	const char *json = tam_jtree_format(doc, TAM_JTREE_PRETTY_SPACED);
	g_autofree char *bytes = json ? g_strdup_printf("%s\n", json) : NULL;
	bool ok = false;
	if (bytes) {
		g_autofree char *dir = g_path_get_dirname(layout_path);
		if (tam_fs_mkdir_p(dir, 0700))
			ok = tam_fs_write_atomic(layout_path, bytes, strlen(bytes),
				TAM_FS_KEEP_MODE, 0600) >= 0;
	}
	tam_jtree_put(doc);
	if (ok) {
		memset(&layout_stamp, 0, sizeof(layout_stamp));
		refresh_outputs(NULL);
	}
	return ok;
}

static bool write_bar_flag(bool hide)
{
	if (hidden_path) {
		if (hide) {
			g_autofree char *dir = g_path_get_dirname(hidden_path);
			if (!tam_fs_mkdir_p(dir, 0700))
				return false;
			if (tam_fs_write_atomic(hidden_path, "", 0, 0, 0600) < 0)
				return false;
		} else if (unlink(hidden_path) < 0 && errno != ENOENT) {
			return false;
		}
	}
	hidden = hide;
	refresh_outputs(NULL);
	return true;
}

static const char *const kind_names[PANEL_APPLET] = {
	"none", "go", "clock", "network", "bluetooth", "audio", "display",
	"tray", "power", "version", "notifications", "keyboard", "system",
};

static const char *kind_name(enum panel_kind kind)
{
	return is_applet(kind) ? applet_id(kind - PANEL_APPLET) : kind_names[kind];
}

/* What each output's bar shows: the workspaces, then its items from the left
 * and the indicators. */
static void report_items(char *reply, size_t reply_size)
{
	reply[0] = '\0';
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		if (!dock->window)
			continue;
		const int width = atom_geometry(dock->window).w;
		const struct atom_rect tags = atom_geometry(bar_widgets_workspaces(dock->shown));
		g_autoptr(GString) out = g_string_new(*reply ? "; " : "");
		g_string_append(out, dock->output.name);
		if (tags.w > 0 && tags.x + tags.w <= width)
			g_string_append(out, " workspaces");
		for (size_t j = 0; dock->shown == dock->row && j < dock->control_count; j++)
			if (!strncmp(dock->controls[j], "app:", 4) && !dock->control_displaced[j])
				g_string_append_printf(out, " %s", dock->controls[j]);
		for (size_t j = 0; j < dock->panel_count; j++) {
			atom_widget *widget = dock->panels[j].widget;
			const struct atom_rect area = atom_geometry(widget);
			if (in_shown_row(dock, widget) && item_shown(dock, widget) &&
			    area.w > 0 && area.x >= 0 && area.x + area.w <= width)
				g_string_append_printf(out, " %s", kind_name(dock->panels[j].kind));
		}
		g_strlcat(reply, out->str, reply_size);
	}
}

/* What each output's bar marks as the owner of its open panel. */
static void report_selected(char *reply, size_t reply_size)
{
	reply[0] = '\0';
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		const struct dock *dock = &docks[i];
		if (!dock->window)
			continue;
		const int item = dock->selected;
		const char *name = item == SELECT_RECORDING ? "recording" :
			item != PANEL_NONE && dock->marked_system ? "system" : kind_name(item);
		const size_t used = strlen(reply);
		snprintf(reply + used, reply_size - used, "%s%s=%s", used ? " " : "",
			dock->output.name, name);
	}
}

/* Nothing is waiting to change the bars or an open panel. */
static bool dock_idle(void)
{
	for (size_t i = 0; i < MAX_OUTPUTS; i++)
		if (docks[i].hover_open_timer || docks[i].hover_close_timer)
			return false;
	return !menu_runtime_pending() && !bar_widgets_pending() && !applets_pending();
}

static bool handle_shell_cmd(const char *focused, int argc,
	const char *const *argv, char *reply, size_t reply_size)
{
	if (argc < 1 || !argv[0])
		return false;
	const char *method = argv[0];

	if (strcmp(method, "toggleBar") == 0 || strcmp(method, "setBar") == 0) {
		const char *mode = strcmp(method, "toggleBar") == 0 ? "toggle" :
			(argc >= 2 ? argv[1] : "");
		bool next = hidden;
		if (strcmp(mode, "toggle") == 0)
			next = !hidden;
		else if (strcmp(mode, "off") == 0)
			next = true;
		else if (strcmp(mode, "on") == 0)
			next = false;
		else {
			g_strlcpy(reply, "unknown", reply_size);
			return true;
		}
		if (!write_bar_flag(next))
			return false;
		g_strlcpy(reply, hidden ? "hidden" : "shown", reply_size);
		return true;
	}

	if (strcmp(method, "setBarPosition") == 0) {
		if (argc != 2 || (strcmp(argv[1], "top") != 0 && strcmp(argv[1], "bottom") != 0)) {
			g_strlcpy(reply, "unknown", reply_size);
			return true;
		}
		/* Saving reloads the layout, which moves the bars. */
		const char *started_with = edge_override;
		edge_override = NULL;
		if (!save_layout_field(argv[1], -1)) {
			edge_override = started_with;
			return false;
		}
		g_strlcpy(reply, argv[1], reply_size);
		return true;
	}

	if (strcmp(method, "toggleBarTransparency") == 0) {
		tam_jtree *cur = member(layout, "transparent");
		bool next = !(tam_jtree_is_type(cur, TAM_JTREE_BOOL) &&
			tam_jtree_get_boolean(cur));
		save_layout_field(NULL, next ? 1 : 0);
		g_strlcpy(reply, next ? "transparent" : "opaque", reply_size);
		return true;
	}

	/* Read the layout, settings and menu files now, without waiting for the
	 * next check. The reply means the bars already follow them. */
	if (strcmp(method, "reload") == 0) {
		applets_forgive();
		refresh_outputs(NULL);
		bar_widgets_refresh(true);
		g_strlcpy(reply, "ok", reply_size);
		return true;
	}

	if (strcmp(method, "selected") == 0) {
		report_selected(reply, reply_size);
		return true;
	}

	/* Nothing can press inside an invisible desktop, so tests ask:
	 * barItems, systemItems, systemPick NAME, systemBack, versionPick NUMBER. */
	if (strcmp(method, "barItems") == 0) {
		report_items(reply, reply_size);
		return true;
	}
	if (strcmp(method, "systemItems") == 0) {
		g_autoptr(GString) out = g_string_new(NULL);
		system_panel_report(out);
		g_strlcpy(reply, out->str, reply_size);
		return true;
	}
	if (strcmp(method, "systemPick") == 0 && argc == 2) {
		if (system_panel_open() && !system_panel_lists(argv[1])) {
			g_strlcpy(reply, "absent", reply_size);
			return true;
		}
		for (size_t i = 0; open_menu && i < SYSTEM_ITEMS; i++)
			if (!strcmp(argv[1], system_item_name(i))) {
				PICK_SYSTEM_ITEM(i, open_menu);
				break;
			}
		g_strlcpy(reply, applet_dock ? "applet" : !open_menu ? "closed" :
			open_menu->from_system ? "panel" : "page", reply_size);
		return true;
	}
	if (strcmp(method, "systemBack") == 0) {
		if (open_menu && open_menu->from_system)
			show_system(open_menu);
		g_strlcpy(reply, open_menu && !applet_dock ? "page" : "none", reply_size);
		return true;
	}
	if (strcmp(method, "versionPick") == 0 && argc == 2) {
		components_panel_point(strtoul(argv[1], NULL, 10), reply, reply_size);
		return true;
	}

	if (strcmp(method, "idle") == 0) {
		g_strlcpy(reply, dock_idle() ? "ok" : "busy", reply_size);
		return true;
	}

	if (strcmp(method, "refreshIndicators") == 0) {
		bar_widgets_refresh(true);
		size_t live = 0;
		for (size_t i = 0; i < MAX_OUTPUTS; i++)
			if (docks[i].window)
				live++;
		snprintf(reply, reply_size, "%zu", live);
		return true;
	}

	if (strcmp(method, "notifications") == 0)
		return notify_command(argc - 1, argv + 1, reply, reply_size);

	if (strcmp(method, "osd") == 0) {
		bool closing = argc == 2 && strcmp(argv[1], "close") == 0;
		if (closing)
			osd_close();
		g_strlcpy(reply, closing ? "ok" : argc == 2 && strcmp(argv[1], "state") == 0 ?
			(osd_open() ? "open" : "closed") : "unknown", reply_size);
		return true;
	}

	if (strcmp(method, "clipboardClear") == 0) {
		struct clipboard_store *store = clipboard_history_store();
		clipboard_store_clear(store);
		clipboard_store_save(store);
		clipboard_panel_refresh();
		g_strlcpy(reply, "ok", reply_size);
		return true;
	}

	if (strcmp(method, "clipboardStatus") == 0) {
		size_t count = clipboard_store_count(clipboard_history_store());
		bool is_open = panel_is_open(CLIPBOARD_PANEL_ID);
		snprintf(reply, reply_size, "%s %zu", is_open ? "open" : "closed", count);
		return true;
	}

	if (strcmp(method, "toggle") == 0 || strcmp(method, "summon") == 0 ||
	    strcmp(method, "hide") == 0) {
		if (argc != 2)
			return false;
		const char *id = canonical_panel_id(argv[1]);
		if (!id) {
			g_strlcpy(reply, "unknown", reply_size);
			return true;
		}
		if (strcmp(method, "hide") == 0) {
			if (panel_is_open(id))
				close_menu();
			g_strlcpy(reply, "ok", reply_size);
			return true;
		}
		if (strcmp(method, "toggle") == 0 && panel_is_open(id)) {
			close_menu();
			g_strlcpy(reply, "ok", reply_size);
			return true;
		}
		bool ok = open_panel_by_id(focused, id);
		g_strlcpy(reply, ok ? "ok" : "unknown", reply_size);
		return true;
	}

	if (strcmp(method, "call") == 0) {
		if (argc != 3)
			return false;
		const char *id = argv[1];
		const char *fn = argv[2];
		if (strcmp(id, POWER_ID) == 0 && strcmp(fn, "togglePercentage") == 0) {
			power_toggle_percentage();
			g_strlcpy(reply, "ok", reply_size);
			return true;
		}
		if (strcmp(id, NETWORK_ID) == 0 && strcmp(fn, "showQr") == 0) {
			if (!panel_is_open(NETWORK_ID))
				open_panel_by_id(focused, NETWORK_ID);
			network_show_qr();
			g_strlcpy(reply, "ok", reply_size);
			return true;
		}
		if (strcmp(id, NETWORK_ID) == 0 && strcmp(fn, "speedTest") == 0) {
			if (!panel_is_open(NETWORK_ID))
				open_panel_by_id(focused, NETWORK_ID);
			network_speed_test();
			g_strlcpy(reply, "ok", reply_size);
			return true;
		}
		int applet = applet_find(id);
		g_strlcpy(reply, applet >= 0 && applet_call(applet, fn) ? "ok" : "unknown",
			reply_size);
		return true;
	}

	if (strcmp(method, "togglePanelAt") == 0) {
		if (argc != 3)
			return false;
		const char *section = argv[1];
		if (strcmp(section, "left") != 0 && strcmp(section, "center") != 0 &&
		    strcmp(section, "right") != 0) {
			g_strlcpy(reply, "unknown", reply_size);
			return true;
		}
		char *end = NULL;
		long idx = strtol(argv[2], &end, 10);
		if (!end || *end || idx < 1 || idx > GROUP_LIMIT) {
			g_strlcpy(reply, "unknown", reply_size);
			return true;
		}
		tam_jtree *groups = member(layout, "layout");
		tam_jtree *list = member(groups, section);
		if (!tam_jtree_is_type(list, TAM_JTREE_ARRAY)) {
			g_strlcpy(reply, "unknown", reply_size);
			return true;
		}
		long seen = 0;
		const char *picked = NULL;
		size_t n = (size_t)tam_jtree_array_length(list);
		for (size_t i = 0; i < n; i++) {
			tam_jtree *item = tam_jtree_array_get_idx(list, i);
			const char *id = tam_jtree_is_type(item, TAM_JTREE_STRING) ?
				tam_jtree_get_string(item) : string(item, "id");
			if (!is_bar_panel_id(id))
				continue;
			seen++;
			if (seen == idx) {
				picked = canonical_panel_id(id);
				break;
			}
		}
		if (!picked) {
			g_strlcpy(reply, "unknown", reply_size);
			return true;
		}
		if (panel_is_open(picked))
			close_menu();
		else
			open_panel_by_id(focused, picked);
		g_strlcpy(reply, picked, reply_size);
		return true;
	}

	g_strlcpy(reply, "Function not found.", reply_size);
	return false;
}

static bool show_osd(tam_jtree *request, const char *focused)
{
	return osd_show(request, focused, bottom);
}

static bool applet_save(enum applet applet, tam_jtree *values)
{
	bool saved = applet == APPLET_CALENDAR ? save_clock_settings(values) :
		save_settings(applet_id(applet), values);
	send_applet_settings();
	return saved;
}

static void applet_wrote(enum applet applet)
{
	/* The calendar edited local.ics: fetch now instead of at the next tick. */
	if (applet == APPLET_CALENDAR)
		clock_refetch_agenda();
}

static const struct applet_events applet_events = {
	.changed = applet_wrote,
	.save = applet_save,
	.item = applet_item_changed,
	.panel = applet_panel_changed,
};

static int exit_signal_pipe[2] = { -1, -1 };

static void on_exit_signal_trap(int signo)
{
	(void)signo;
	int saved = errno;
	char byte = 1;
	if (exit_signal_pipe[1] >= 0) {
		ssize_t ignored = write(exit_signal_pipe[1], &byte, 1);
		(void)ignored;
	}
	errno = saved;
}

static void on_exit_signal_fd(int fd, unsigned events, void *data)
{
	(void)events;
	(void)data;
	char buf[32];
	while (read(fd, buf, sizeof(buf)) > 0)
		;
	atom_quit(0);
}

static void install_exit_signals(void)
{
	if (pipe(exit_signal_pipe) != 0) {
		exit_signal_pipe[0] = exit_signal_pipe[1] = -1;
		return;
	}
	for (int i = 0; i < 2; i++) {
		int flags = fcntl(exit_signal_pipe[i], F_GETFL);
		if (flags >= 0)
			fcntl(exit_signal_pipe[i], F_SETFL, flags | O_NONBLOCK);
		fcntl(exit_signal_pipe[i], F_SETFD, FD_CLOEXEC);
	}
	if (atom_loop_watch(atom_main_loop(), exit_signal_pipe[0], ATOM_FD_READ,
	    on_exit_signal_fd, NULL) != 0) {
		close(exit_signal_pipe[0]);
		close(exit_signal_pipe[1]);
		exit_signal_pipe[0] = exit_signal_pipe[1] = -1;
		return;
	}
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_exit_signal_trap;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
}

static void cleanup_exit_signals(void)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_DFL;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	if (exit_signal_pipe[0] >= 0) {
		atom_loop_unwatch(atom_main_loop(), exit_signal_pipe[0]);
		close(exit_signal_pipe[0]);
		exit_signal_pipe[0] = -1;
	}
	if (exit_signal_pipe[1] >= 0) {
		close(exit_signal_pipe[1]);
		exit_signal_pipe[1] = -1;
	}
}

int main(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "menu") == 0) {
		if (argc == 4 && strcmp(argv[2], "open") == 0)
			return dock_menu_send_prompt(argv[3]);
		if (argc == 3 && (strcmp(argv[2], "close") == 0 ||
		    strcmp(argv[2], "refresh") == 0 ||
		    strcmp(argv[2], "ping") == 0 ||
		    strcmp(argv[2], "status") == 0))
			return dock_menu_send_verb(argv[2], "");
		if ((argc == 3 || argc == 4) &&
		    (strcmp(argv[2], "toggle") == 0 || strcmp(argv[2], "summon") == 0)) {
			const char *route = argc == 4 ?
				(dock_menu_route_valid(argv[3]) ? argv[3] : NULL) : "root";
			if (!route) {
				fputs("usage: tam-dock menu toggle|summon [route] | open JSON | close | refresh | ping | status\n", stderr);
				return 2;
			}
			return dock_menu_send_verb(argv[2], route);
		}
		fputs("usage: tam-dock menu toggle|summon [route] | open JSON | close | refresh | ping | status\n", stderr);
		return 2;
	}
	if (argc > 1 && strcmp(argv[1], "shell") == 0)
		return dock_shell_send(argc - 2, argv + 2);
	if (argc > 1 && strcmp(argv[1], "osd") == 0) {
		if (argc == 4 && strcmp(argv[2], "show") == 0)
			return dock_osd_send(argv[3]);
		if (argc == 3 && (strcmp(argv[2], "close") == 0 || strcmp(argv[2], "state") == 0))
			return dock_shell_send(2, argv + 1);
		fputs("usage: tam-dock osd show JSON | close | state\n", stderr);
		return 2;
	}
	if (argc > 1 && strcmp(argv[1], "clipboard") == 0) {
		if (argc == 3 && (strcmp(argv[2], "toggle") == 0 ||
		    strcmp(argv[2], "summon") == 0 || strcmp(argv[2], "hide") == 0)) {
			char *args[] = { argv[2], (char *)CLIPBOARD_PANEL_ID };
			return dock_shell_send(2, args);
		}
		if (argc == 3 && strcmp(argv[2], "clear") == 0) {
			char *args[] = { (char *)"clipboardClear" };
			return dock_shell_send(1, args);
		}
		if (argc == 3 && strcmp(argv[2], "status") == 0) {
			char *args[] = { (char *)"clipboardStatus" };
			return dock_shell_send(1, args);
		}
		fputs("usage: tam-dock clipboard toggle|summon|hide|clear|status\n", stderr);
		return 2;
	}
	bool control = false;
	const char *menu_path = getenv("TAMLINUX_MENU_DEFAULT");
	if (!menu_path)
		menu_path = "/usr/lib/tamlinux/current/share/tamlinux/menu/default.jsonc";
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--version") == 0) {
			puts("tam-dock " DOCK_VERSION);
			return 0;
		}
		if (strcmp(argv[i], "--help") == 0) {
			puts("usage: tam-dock [--position top|bottom] [--menu FILE] [--menu-control]\n"
			     "       tam-dock menu toggle|summon [route] | open JSON | close | refresh | ping | status\n"
			     "       tam-dock osd show JSON | close | state\n"
			     "       tam-dock shell <method> [arg1 [arg2]]");
			return 0;
		}
		if (strcmp(argv[i], "--position") == 0 && i + 1 < argc)
			edge_override = argv[++i];
		else if (strcmp(argv[i], "--menu") == 0 && i + 1 < argc)
			menu_path = argv[++i];
		else if (strcmp(argv[i], "--menu-control") == 0)
			control = true;
		else
			return 2;
	}
	if (edge_override && strcmp(edge_override, "top") != 0 &&
	    strcmp(edge_override, "bottom") != 0) {
		fputs("tam-dock: position must be top or bottom\n", stderr);
		return 2;
	}
	const char *bar_layout = getenv("TAMLINUX_BAR_LAYOUT");
	layout_path = bar_layout && *bar_layout ? strdup(bar_layout) :
		tam_xdg_path(TAM_XDG_CONFIG, "shell", "layout.json", false);
	settings_path = tam_xdg_path(TAM_XDG_CONFIG, "shell", "settings.json", false);
	const char *home = getenv("HOME");
	if (home && *home)
		hidden_path = tam_path_join(home, ".local/state/tamlinux/toggles/bar-off");
	output_selection = getenv("TAMLINUX_OUTPUT");
	const char *reserve = getenv("TAMLINUX_BAR_EXCLUSIVE");
	exclusive = !reserve || strcmp(reserve, "1") == 0;
	const char *extension = getenv("TAMLINUX_MENU_EXTENSION");
	g_autofree char *default_extension = tam_xdg_path(TAM_XDG_CONFIG, "menu", "extension.jsonc", false);
	catalog = menu_model_new(menu_path, extension && *extension ? extension : default_extension);
	int status = 1;
	const char *display = g_getenv("WAYLAND_DISPLAY");
	if (!display || !*display)
		g_setenv("WAYLAND_DISPLAY", "wayland-0", true);
	if (atom_init() == 0) {
		atom_outputs(NULL, 0);
		if (!*atom_error() && (!control || dock_menu_listen(handle_menu_cmd, open_prompt_menu, show_osd, close_menu, handle_shell_cmd))) {
			struct atom_theme theme = *atom_theme_get();
			atom_theme_load_string(&theme, "[style]\n"
				"window.dock-bar.padding = 0\n"
				"button.dock-selected.bg = raised\n"
				"button.dock-selected.border = focus\n"
				"button.dock-selected-danger.bg = danger-bg\n"
				"button.dock-selected-danger.fg = danger\n"
				"button.dock-selected-danger.border = focus\n"
				"window.dock-desktop-go.bg = #00000000\n"
				"window.dock-desktop-go.padding = 0\n"
				"box.dock-prompt-layout.bg = #00000000\n");
			if (control)
				atom_theme_load_string(&theme, "[style]\n"
					"window.dock-menu-overlay.bg = #00000000\n"
					"window.dock-menu-overlay.padding = 34\n"
					"box.dock-prompt-layout.bg = #00000000\n");
			atom_theme_load_string(&theme, notify_toast_style);
			atom_theme_load_string(&theme, osd_style);
			atom_theme_set(&theme);
			static const struct go_menu_host go_host = {
				.catalog = go_menu_catalog,
				.run_action = run_menu_action,
				.close_menu = close_menu,
				.search_changed = search_changed,
				.popup_key_filter = popup_key_filter,
			};
			go_menu_init(&go_host);
			if (control)
				atom_loop_defer(atom_main_loop(), app_launch_first_list, NULL);
			menu_runtime_start(menu_results_changed);
			bar_widgets_start();
			version_widget_start();
			setlocale(LC_TIME, "");
			clock_start();
			applets_start(&applet_events);
			network_start(network_changed);
			bluetooth_start(bluetooth_changed);
			audio_start(audio_changed);
		display_start(display_changed);
		tray_start(tray_changed);
		power_start(power_changed);
		keyboard_board_start();
		disk_speedtest_start();
		clipboard_history_start(clipboard_panel_refresh);
			if (control)
				notify_start(&notify_toasts, notify_changed);
			atom_keep_running_set(true);
			install_exit_signals();
			refresh_outputs(NULL);
			dock_desktop_start(desktop_go_click, refresh_desktop_selector);
			atom_loop_timer(atom_main_loop(), 1000, refresh_outputs, NULL);
			status = atom_run();
			cleanup_exit_signals();
		} else {
			if (*atom_error())
				fprintf(stderr, "tam-dock: cannot connect to Wayland: %s\n", atom_error());
			else
				fputs("tam-dock: could not start menu control listener\n", stderr);
		}
		notify_stop();
		osd_close();
		dock_desktop_stop();
		dock_menu_stop();
		close_menu();
		menu_runtime_stop();
		clock_stop();
		keyboard_board_stop();
		applets_stop();
		network_stop();
		bluetooth_stop();
		audio_stop();
		display_stop();
		tray_stop();
		power_stop();
		disk_speedtest_stop();
		clipboard_panel_shutdown();
		clipboard_history_stop();
		keyboard_layout_stop();
		atom_shutdown();
		bar_widgets_stop();
		version_widget_stop();
	}
	menu_model_free(catalog);
	tam_jtree_put(layout);
	free(hidden_path);
	free(layout_path);
	free(settings_path);
	tam_jtree_put(settings);
	return status;
}
