/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dock-private.h"
#include "menu-runtime.h"
#include "app-launch.h"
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
#include "go-menu.h"
#include "power-widget.h"
#include "tray-widget.h"
#include "menu-control.h"
#include "notify-panel.h"
#include "notify-server.h"
#include "notify-toast.h"
#include "osd.h"
#include "version-widget.h"

struct dock docks[MAX_OUTPUTS];
struct dock desktop_menu;
struct desktop_overlay desktop_go;
tam_jtree *layout, *settings, *menu_data;
struct menu_model *catalog;
bool bottom, exclusive = true, hidden;
const char *edge_override, *output_selection;
char *layout_path, *settings_path, *hidden_path;
struct stat layout_stamp, settings_stamp;
struct dock *open_menu;
/* The dock whose applet has a panel open or asked for. The applet owns the
 * panel's window, so open_menu is NULL then. */
struct dock *applet_dock;
char open_panel_id[64];

tam_jtree *member(tam_jtree *obj, const char *name)
{
	tam_jtree *value = NULL;
	tam_jtree_object_get_ex(obj, name, &value);
	return value;
}

const char *string(tam_jtree *obj, const char *name)
{
	tam_jtree *value = member(obj, name);
	return tam_jtree_is_type(value, TAM_JTREE_STRING) ?
		tam_jtree_get_string(value) : "";
}

bool same_file(const struct stat *a, const struct stat *b)
{
	return a->st_dev == b->st_dev && a->st_ino == b->st_ino &&
		a->st_size == b->st_size &&
		a->st_mtim.tv_sec == b->st_mtim.tv_sec &&
		a->st_mtim.tv_nsec == b->st_mtim.tv_nsec &&
		a->st_ctim.tv_sec == b->st_ctim.tv_sec &&
		a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

/* Open without blocking on special files and bound bytes even on a growing file. */
tam_jtree *load_object(const char *path, struct stat *stamp)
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

bool valid_layout(tam_jtree *doc)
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
	for (size_t i = 0; i < sizeof(bar_groups) / sizeof(bar_groups[0]); i++) {
		tam_jtree *entries = NULL;
		if (tam_jtree_object_get_ex(sections, bar_groups[i], &entries) &&
		    !tam_jtree_is_type(entries, TAM_JTREE_ARRAY))
			return false;
	}
	return true;
}

void refresh_settings(void)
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
void watch_display(void)
{
	bool wanted = system_panel_open();
	for (size_t i = 0; i < MAX_OUTPUTS && !wanted; i++)
		wanted = docks[i].window && control_on_bar(&docks[i], DISPLAY_ID);
	display_update(member(member(settings, "entries"), DISPLAY_ID), wanted);
}

bool refresh_outputs(void *unused)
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
				.catalog_revision = go_menu_catalog_revision,
				.save_shortcut = go_menu_save_shortcut,
				.move_shortcut = go_menu_move_shortcut,
				.set_follow_workspace = go_menu_set_follow_workspace,
				.run_action = run_menu_action,
				.run_program = go_menu_run_program,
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
