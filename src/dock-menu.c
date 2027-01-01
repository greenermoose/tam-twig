/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dock-private.h"
#include "about-panel.h"
#include "app-launch.h"
#include "launch-notice.h"
#include "clipboard-history.h"
#include "clipboard-panel.h"
#include "disk-speedtest-panel.h"
#include "go-menu.h"
#include "menu-control.h"
#include "menu-prompt.h"
#include "menu-runtime.h"

static void update_bar_widgets(void *unused)
{
	(void)unused;
	bar_widgets_update();
}

void refresh_desktop_selector(void)
{
	bar_widgets_refresh(false);
}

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
	hover_reset(dock);
	atom_loop_defer(atom_main_loop(), update_bar_widgets, NULL);
}

/* The dock with a popup or an applet's panel open. */
struct dock *popup_dock(void)
{
	return open_menu ? open_menu : applet_dock;
}

bool panel_is_open(const char *id)
{
	return popup_dock() && strcmp(open_panel_id, id) == 0;
}

/* An applet's panel is closed, or is about to be. */
void applet_panel_gone(void)
{
	struct dock *dock = applet_dock;
	applet_dock = NULL;
	open_panel_id[0] = '\0';
	select_item(dock, PANEL_NONE);
	dock->frozen = false;
	hover_reset(dock);
	atom_loop_defer(atom_main_loop(), update_bar_widgets, NULL);
}

void close_menu(void)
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

void desktop_launch(atom_widget *widget, void *data)
{
	if (!app_launch(data, g_getenv("TAM_PANE_SOCKET") != NULL))
		g_printerr("tam-dock: launch: cannot start %s\n", (const char *)data);
	if (open_menu && atom_window(widget) == open_menu->menu)
		close_menu();
}

atom_widget *add_app(atom_widget *parent, const char *id, const char *label)
{
	if (!g_str_has_suffix(id, ".desktop") || strchr(id, '/') || id[0] == '-')
		return NULL;
	atom_widget *button = atom_button_add(parent, label);
	if (!button)
		return NULL;
	atom_on(button, ATOM_CLICKED, desktop_launch, (void *)id);
	return button;
}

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
void run_menu_action(const char *action, bool capture)
{
	char *copy = g_strdup(action);
	capture = capture || g_str_has_prefix(action, "tam-capture-");
	close_menu();
	if (!capture || atom_display_sync(spawn_menu_action, copy) != 0)
		spawn_menu_action(copy);
}

static bool start_program_item(tam_jtree *item)
{
	const char *program = string(item, "program");
	if (!program || !*program)
		return false;
	bool in_session = g_getenv("TAM_PANE_SOCKET") != NULL;
	unsigned tag = 0;
	tam_jtree *ws = member(item, "workspace");
	if (tam_jtree_is_type(ws, TAM_JTREE_INT)) {
		int64_t val = tam_jtree_get_int64(ws);
		if (val >= 1 && val <= 9)
			tag = (unsigned)val;
	}
	int follow = -1;
	tam_jtree *fw = member(member(menu_data, "quicklaunch"), "followWorkspace");
	if (tam_jtree_is_type(fw, TAM_JTREE_BOOL))
		follow = tam_jtree_get_boolean(fw) ? 1 : 0;
	struct launch_notice notice = {0};
	if (in_session) {
		g_autofree char *base = g_path_get_basename(program);
		const char *label = string(item, "label");
		launch_notice_send_tagged(&notice, base, NULL,
			label && *label ? label : NULL, tag, follow);
	}
	g_autoptr(GPtrArray) argv = g_ptr_array_new_with_free_func(g_free);
	if (in_session) {
		g_ptr_array_add(argv, g_strdup("tam-app"));
		g_ptr_array_add(argv, g_strdup("--"));
	}
	g_ptr_array_add(argv, g_strdup(program));
	tam_jtree *flags = member(item, "flags");
	if (tam_jtree_is_type(flags, TAM_JTREE_ARRAY)) {
		size_t n = tam_jtree_array_length(flags);
		for (size_t i = 0; i < n; i++) {
			tam_jtree *arg = tam_jtree_array_get_idx(flags, i);
			if (tam_jtree_is_type(arg, TAM_JTREE_STRING))
				g_ptr_array_add(argv, g_strdup(tam_jtree_get_string(arg)));
		}
	}
	g_ptr_array_add(argv, NULL);
	g_autoptr(GPtrArray) env = g_ptr_array_new_with_free_func(g_free);
	tam_jtree *vars = member(item, "env");
	if (tam_jtree_is_type(vars, TAM_JTREE_OBJECT)) {
		tam_jtree_object_foreach(vars, key, val) {
			if (tam_jtree_is_type(val, TAM_JTREE_STRING))
				g_ptr_array_add(env, g_strdup_printf("%s=%s", key, tam_jtree_get_string(val)));
		}
	}
	if (notice.id[0]) {
		for (size_t i = 0; notice.env[i]; i++)
			g_ptr_array_add(env, g_strdup(notice.env[i]));
	}
	g_ptr_array_add(env, NULL);
	tam_proc_opts_t opts = {
		.env = env->len > 1 ? (const char *const *)env->pdata : NULL,
	};
	bool ok = tam_spawn_detached_opts((const char *const *)argv->pdata, &opts) == 0;
	if (!ok) {
		perror("tam-dock: launch program");
		launch_notice_end(&notice);
	}
	return ok;
}

void go_menu_run_program(tam_jtree *item)
{
	start_program_item(item);
	close_menu();
}

tam_jtree *go_menu_catalog(void)
{
	return menu_data;
}

unsigned go_menu_catalog_revision(void)
{
	return menu_model_revision(catalog);
}

const char *go_menu_save_shortcut(unsigned revision, const struct menu_shortcut_edit *edit)
{
	const char *error = menu_model_save_shortcut(catalog, revision, edit);
	if (!error)
		refresh_catalog();
	return error;
}

const char *go_menu_move_shortcut(unsigned revision, const char *id, int delta)
{
	const char *error = menu_model_move_shortcut(catalog, revision, id, delta);
	if (!error)
		refresh_catalog();
	return error;
}

const char *go_menu_set_follow_workspace(unsigned revision, bool follow)
{
	const char *error = menu_model_set_follow_workspace(catalog, revision, follow);
	if (!error)
		refresh_catalog();
	return error;
}

void menu_results_changed(void)
{
	struct dock *dock = open_menu;
	if (!dock)
		return;
	if (dock->menu_search) {
		go_menu_rebuild(dock, atom_entry_text_get(dock->menu_search));
		if (!go_menu_editing())
			atom_focus(dock->menu_search);
	}
	about_panel_refresh();
}

void search_changed(atom_widget *entry, void *data)
{
	go_menu_rebuild(data, atom_entry_text_get(entry));
}

void set_menu_route(struct dock *dock, const char *route)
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

void refresh_catalog(void)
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
void note_menu_output(struct dock *dock)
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

/* The Guide for the dock's menus, panels and Go: self-drawn over the window
 * that has the keys. g reaches it only where nothing takes typed letters. */
static void show_guide(void *data)
{
	static const tam_tui_action_t rows[] = {
		{"move", "Move through entries", {"Up", "Down"}, 0},
		{"use", "Run the entry or use the control", {"Enter", "Space"}, 0},
		{"next", "Next or previous control", {"Tab", "Shift+Tab"}, 0},
		{"close", "Go back or close", {"Escape"}, 0},
		{"go", "Open or close Go", {"Meta+Space"}, 0},
		{"apps", "Open or close Apps", {"Ctrl+F12"}, 0},
	};
	atom_guide_open(data, &(tam_guide_t){
		.program = "tam-dock", .version = DOCK_VERSION,
		.context = "Dock, panels and Go",
		.intro = "Choose an entry with the keyboard or the mouse. In Go, "
			"type to search. Escape backs out.",
		.extra = rows, .count = sizeof rows / sizeof rows[0] });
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
	atom_guide_bind(dock->menu, show_guide, dock->menu);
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

bool open_popup_sized(struct dock *dock, atom_widget *anchor,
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

void fit_popup(struct dock *dock, int preferred_width)
{
	if (!dock || !dock->menu)
		return;
	if (dock->menu_parent == dock->menu)
		atom_layer_popup_fit(dock->menu, preferred_width);
}

bool open_popup(struct dock *dock, atom_widget *anchor,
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

struct dock *find_dock(const char *output)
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

bool open_overlay(struct dock *dock)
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

void desktop_surface_closed(atom_widget *widget, void *data)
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
	if (keyboard)
		atom_guide_bind(win, show_guide, win);
	atom_win_button_press_set(win, desktop_press, &desktop_menu);
	return win;
}

void desktop_go_click(const char *output, int x, int y)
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
	tam_jtree *entry = member(menu_data, route);
	const char *target = string(entry, "target");
	const char *action = string(entry, "action");
	const char *desktop = string(entry, "desktop");
	const char *program = string(entry, "program");
	if (*program)
		return start_program_item(entry);
	if (*desktop)
		return app_launch(desktop, g_getenv("TAM_PANE_SOCKET") != NULL);
	if (*action) {
		run_menu_action(action, tam_jtree_get_boolean(
			member(entry, "capture")));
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

bool handle_menu_cmd(const char *verb, const char *route,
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

bool open_prompt_menu(tam_jtree *payload, const char *focused)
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
