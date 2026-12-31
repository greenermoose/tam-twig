/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dock-private.h"
#include "menu-runtime.h"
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
#include "power-widget.h"
#include "tray-widget.h"
#include "menu-control.h"
#include "notify-panel.h"
#include "notify-server.h"
#include "osd.h"
#include "version-widget.h"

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

void show_version_notes_panel(struct dock *dock, bool from_system)
{
	atom_widget *col = panel_page(dock, from_system);
	const int width = dock->menu_output.width / MAX(1, dock->menu_output.scale);
	if (col && width >= COMPONENTS_WIDTH + 16 &&
	    components_panel(col, dock->menu, version_installed(), MENU_HEIGHT - 20,
		close_menu, from_system ? back_to_system_cb : NULL, dock)) {
		size_card(dock, COMPONENTS_WIDTH, MENU_HEIGHT);
		fit_popup(dock, COMPONENTS_WIDTH);
		return;
	}
	if (!col || !panel_page_header(col, dock, from_system, "Version") ||
	    !version_notes_panel(col)) {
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
	tam_jtree *doc = tam_jtree_read_file(layout_path, FILE_LIMIT,
		TAM_JTREE_OBJECT, &stamp);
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

bool handle_shell_cmd(const char *focused, int argc,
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

	if (strcmp(method, "themeReload") == 0) {
		atom_theme_reload();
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
	if (strcmp(method, "systemFilter") == 0 && (argc == 1 || argc == 2)) {
		if (!system_panel_open()) {
			g_strlcpy(reply, "closed", reply_size);
			return true;
		}
		system_panel_filter(argc == 2 ? argv[1] : "");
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
			system_panel_open() ? "page" : open_menu->from_system ? "panel" : "page", reply_size);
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

	if (strcmp(method, "clipboardCutDone") == 0) {
		if (argc < 2)
			return false;
		clipboard_history_mark_cut_done((const char *const *)(argv + 1), (size_t)(argc - 1));
		clipboard_panel_refresh();
		g_strlcpy(reply, "ok", reply_size);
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
