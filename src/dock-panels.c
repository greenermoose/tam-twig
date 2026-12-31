/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dock-private.h"
#include "about-panel.h"
#include "go-menu.h"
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
#include "power-widget.h"
#include "tray-widget.h"
#include "notify-panel.h"
#include "notify-server.h"
#include "sysinfo-summary.h"
#include "version-widget.h"

static const char recording_route[] = "trigger.capture.screenrecord";

void show_recording(atom_widget *widget, void *data)
{
	(void)widget;
	struct dock *dock = data;
	if (open_menu == dock && member(menu_data, recording_route))
		set_menu_route(dock, recording_route);
}

int version_notes_width(const struct dock *dock)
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

/* Read the settings again as they are on disk now, so another widget's edit
 * is retained. False when they cannot be replaced safely. The caller releases
 * *latest, which is NULL when there is no file yet. */
static bool latest_settings(tam_jtree **latest)
{
	*latest = NULL;
	if (!settings_path)
		return false;
	struct stat stamp = {0}, current;
	*latest = tam_jtree_read_file(settings_path, FILE_LIMIT,
		TAM_JTREE_OBJECT, &stamp);
	if (!*latest && lstat(settings_path, &current) < 0 && errno == ENOENT) {
		g_autofree char *dir = g_path_get_dirname(settings_path);
		return tam_fs_mkdir_p(dir, 0700);
	}
	tam_jtree *version = member(*latest, "version");
	return tam_jtree_is_type(version, TAM_JTREE_INT) && tam_jtree_get_int(version) == 1 &&
		tam_jtree_is_type(member(*latest, "entries"), TAM_JTREE_OBJECT) &&
		stat(settings_path, &current) == 0 && tam_fs_unchanged(&stamp, &current);
}

/* Replace these keys of the widget's entry. values is borrowed. */
bool save_settings(const char *id, tam_jtree *values)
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
bool save_clock_settings(tam_jtree *values)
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

static void close_panel_clicked(atom_widget *button, void *data)
{
	(void)button;
	(void)data;
	close_menu();
}

static void show_timezone_page(struct dock *dock)
{
	atom_widget *col = replace_popup_body(dock);
	if (col)
		atom_expand(col, 1, 1);
	if (!col || !panel_page_header(col, dock, false, "Time zone")) {
		close_menu();
		return;
	}
	atom_widget *page = atom_box_add(col, ATOM_VERTICAL);
	if (page)
		atom_expand(page, 1, 1);
	if (!page || !clock_timezone(page))
		close_menu();
	else
		fit_popup(dock, MENU_WIDTH);
}

/* Ask an applet for its panel with its left edge at x, or centered below 0.
 * from_system gives it a way back to the gear's page. */
bool open_applet(struct dock *dock, enum applet applet, int x,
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
bool open_calendar(struct dock *dock, int x, bool ephemeral)
{
	clock_refresh_on_open();
	return open_applet(dock, APPLET_CALENDAR, x, ephemeral, false);
}

/* Opened by name, a panel is a card in an overlay. That does not follow its
 * content the way a popup does. */
void size_card(struct dock *dock, int width, int height)
{
	if (dock->menu_parent != dock->menu)
		atom_min_size(dock->menu_parent, width, height);
}

void back_to_system_cb(atom_widget *button, void *data)
{
	(void)button;
	show_system(data);
}

/* A new page in the open panel. Callers add a shared header via
 * panel_page_header() or their own atom_panel_header_add(). */
atom_widget *panel_page(struct dock *dock, bool from_system)
{
	atom_widget *col = replace_popup_body(dock);
	if (!col)
		return NULL;
	atom_expand(col, 1, 1);
	dock->from_system = from_system;
	return col;
}

atom_widget *panel_page_header(atom_widget *col, struct dock *dock,
	bool from_system, const char *title)
{
	atom_widget *hdr = atom_panel_header_add(col, close_panel_clicked, NULL);
	if (!hdr)
		return NULL;
	if (from_system) {
		atom_widget *back = dock_button_add(hdr, "Back to System", back_to_system_cb, dock);
		size_card(dock, MENU_WIDTH, MENU_HEIGHT);
		if (back)
			atom_focus(back);
	}
	if (title && *title) {
		atom_widget *lbl = atom_label_add(hdr, title);
		if (lbl) {
			atom_style(lbl, "title");
			atom_expand(lbl, 1, 0);
		}
	}
	return hdr;
}

static void arrange_displays(atom_widget *button, void *data)
{
	(void)button;
	struct dock *dock = data;
	open_applet(dock, APPLET_MONITOR, dock->menu_x, false, dock->from_system || system_panel_open());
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

static const char *panel_kind_title(enum panel_kind kind)
{
	switch (kind) {
	case PANEL_NETWORK: return "Network";
	case PANEL_BLUETOOTH: return "Bluetooth";
	case PANEL_AUDIO: return "Sound";
	case PANEL_DISPLAY: return "Display";
	case PANEL_TRAY: return "System tray";
	case PANEL_POWER: return "Power";
	case PANEL_NOTIFY: return "Notifications";
	case PANEL_KEYBOARD_BOARD: return "Keyboard";
	default: return NULL;
	}
}

void show_panel(struct dock *dock, enum panel_kind kind, bool from_system)
{
	atom_widget *col = panel_page(dock, from_system);
	if (!col || !panel_page_header(col, dock, from_system, panel_kind_title(kind)) ||
	    !fill_panel(dock, col, kind))
		close_menu();
	else
		fit_popup(dock, kind == PANEL_KEYBOARD_BOARD ? 0 : MENU_WIDTH);
}

static void show_tray_menu(struct dock *dock, size_t index)
{
	bool from_sys = dock->from_system || system_panel_open();
	atom_widget *col = panel_page(dock, from_sys);
	if (!col || !panel_page_header(col, dock, from_sys, "System tray") ||
	    !tray_menu_panel(col, close_menu, index))
		close_menu();
	else
		fit_popup(dock, MENU_WIDTH);
}

static const struct atom_rect *centered_under(atom_widget *widget,
	int fallback_x, int width);

bool tray_open_popup(void *data, atom_widget *anchor, int x)
{
	struct dock *dock = data;
	if (!open_popup(dock, anchor, centered_under(anchor, x, MENU_WIDTH), false))
		return false;
	select_item(dock, PANEL_TRAY);
	return true;
}

void tray_ui_show(void *data)
{
	struct dock *dock = data;
	show_panel(dock, PANEL_TRAY, dock->from_system || system_panel_open());
}

void tray_ui_menu(void *data, size_t index)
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
	return keyboard_summary_panel(col, show_keys, dock);
}

/* The panel of an item on the gear's page, unless an applet draws it. */
bool fill_system_item(struct dock *dock, atom_widget *col, enum system_item item)
{
	static const enum panel_kind kinds[SYSTEM_ITEMS] = {
		[SYSTEM_NETWORK] = PANEL_NETWORK, [SYSTEM_BLUETOOTH] = PANEL_BLUETOOTH,
		[SYSTEM_SOUND] = PANEL_AUDIO, [SYSTEM_DISPLAY] = PANEL_DISPLAY,
		[SYSTEM_NOTIFY] = PANEL_NOTIFY, [SYSTEM_TRAY] = PANEL_TRAY,
		[SYSTEM_POWER] = PANEL_POWER,
	};
	if (item == SYSTEM_ABOUT)
		return about_panel_add(col) != NULL;
	return item == SYSTEM_KEYBOARD ? keyboard_page(dock, col) :
		fill_panel(dock, col, kinds[item]);
}

static void open_applet_button(atom_widget *button, void *data)
{
	(void)button;
	size_t packed = GPOINTER_TO_SIZE(data);
	struct dock *dock = &docks[packed / SYSTEM_ITEMS];
	enum system_item item = (enum system_item)(packed % SYSTEM_ITEMS);
	open_applet(dock, system_item_applet(item), dock->menu_x, false, true);
}

static bool fill_system_rail_item(atom_widget *col, enum system_item item, void *data)
{
	struct dock *dock = data;
	dock->picked = item;
	if (item == SYSTEM_SYSINFO) {
		size_t packed = (size_t)(dock - docks) * SYSTEM_ITEMS + (size_t)item;
		return sysinfo_summary_panel(col, open_applet_button, GSIZE_TO_POINTER(packed));
	}
	const int applet = system_item_applet(item);
	if (applet < 0)
		return fill_system_item(dock, col, item);
	char text[192];
	snprintf(text, sizeof(text), "%s  %s", system_item_glyph(item), system_item_name(item));
	atom_style(atom_label_add(col, text), "title");
	system_item_state(item, text, sizeof(text));
	if (*text) {
		atom_widget *state = atom_label_add(col, text);
		atom_label_wrap_set(state, true);
		atom_style(state, "small");
	}
	snprintf(text, sizeof(text), "Open %s", system_item_name(item));
	size_t packed = (size_t)(dock - docks) * SYSTEM_ITEMS + (size_t)item;
	return dock_button_add(col, text, open_applet_button, GSIZE_TO_POINTER(packed)) != NULL;
}

static bool system_key_filter(atom_widget *window, uint32_t code,
	unsigned mods, const char *keysym, bool pressed, void *data)
{
	popup_key_filter(window, code, mods, keysym, pressed, data);
	/* A step back from the rail goes to the indicators pinned under it. */
	if (pressed && code == ATOM_KEY_TAB && mods == ATOM_MOD_SHIFT) {
		atom_widget *button = bar_widgets_first_button(system_panel_footer());
		if (button) {
			atom_focus(button);
			system_panel_leave_rail();
			return true;
		}
	}
	return system_panel_key(code, mods, pressed);
}

void pick_system_item(enum system_item item, void *data)
{
	struct dock *dock = data;
	dock->picked = item;
	const int applet = system_item_applet(item);
	if (applet >= 0) {
		open_applet(dock, applet, dock->menu_x, false, true);
		return;
	}
	if (system_panel_select(item))
		return;
	atom_widget *col = panel_page(dock, true);
	if (!col || !panel_page_header(col, dock, true, system_item_name(item)) ||
	    !fill_system_item(dock, col, item))
		close_menu();
	else
		fit_popup(dock, MENU_WIDTH);
}

static int system_width(const struct dock *dock);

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

/* The gear's page. It has every control, whatever the bar has no room for,
 * indicators pinned at the bottom of the left rail, and About last. */
void show_system(struct dock *dock)
{
#ifdef DOCK_DESIGNS
	if (design_now()) {
		design_show(dock);
		return;
	}
#endif
	if (dock->menu)
		atom_win_key_filter_set(dock->menu, system_key_filter, dock);
	atom_widget *col = panel_page(dock, false);
	if (!col) {
		close_menu();
		return;
	}
	bool extra[SYSTEM_ITEMS] = {0};
	for (size_t i = SYSTEM_WEATHER; i < SYSTEM_ITEMS; i++)
		extra[i] = left_the_bar(dock, applet_id(system_item_applet(i)));

	GArray *displaced = g_array_new(FALSE, FALSE, sizeof(struct system_extra));
	GPtrArray *owned_names = g_ptr_array_new_with_free_func(g_free);
	for (size_t i = 0; i < dock->control_count; i++) {
		const char *id = dock->controls[i];
		if (!dock->control_displaced[i])
			continue;
		if (!strcmp(id, "fred.clock")) {
			struct system_extra item = {
				.name = "Calendar",
				.glyph = "\xf3\xb0\x83\xad", /* 󰃭 */
				.detail = clock_label(),
				.action_label = "Open Calendar",
				.cb = calendar_from_system,
				.data = dock,
			};
			g_array_append_val(displaced, item);
			continue;
		}
		if (!strcmp(id, "fred.tamversion")) {
			struct system_extra item = {
				.name = "Version",
				.glyph = "\xf3\xb0\x8b\xbc", /* 󰋼 */
				.detail = "Tamlinux version notes and components",
				.action_label = "Open Version",
				.cb = version_from_system,
				.data = dock,
			};
			g_array_append_val(displaced, item);
			continue;
		}
		GDesktopAppInfo *app = pin_info(id);
		if (!app)
			continue;
		char *name = g_strdup(g_app_info_get_display_name(G_APP_INFO(app)));
		g_ptr_array_add(owned_names, name);
		struct system_extra item = {
			.name = name,
			.glyph = "",
			.detail = "Pinned program",
			.cb = desktop_launch,
			.data = (void *)(id + 4),
		};
		g_array_append_val(displaced, item);
		g_object_unref(app);
	}

	const int width = system_width(dock);
	const long px = MAX(1, atom_widget_px(dock->window, 1000));
	const long room = dock->menu_output.height > 0 ?
		dock->menu_output.height * 1000L / px - BAR_HEIGHT - 16 : SYSTEM_HEIGHT;
	const int height = (int)CLAMP(room, 240, SYSTEM_HEIGHT);
	size_card(dock, width, height);

	const char *host = dock_hostname();
	g_autofree char *title = *host
		? g_strdup_printf("Settings for %s", host)
		: g_strdup("Settings");
	atom_widget *hdr = panel_page_header(col, dock, false, title);
	atom_widget *close_btn = atom_panel_header_close_get(hdr);
	atom_widget *footer = NULL;
	bool ok = hdr && system_panel(col, width, height, extra,
		(const struct system_extra *)displaced->data, displaced->len,
		dock->picked, fill_system_rail_item, pick_system_item,
		close_btn, &footer, dock);
	g_array_free(displaced, TRUE);
	g_ptr_array_free(owned_names, TRUE);
	if (!ok) {
		close_menu();
		return;
	}
	if (footer) {
		bar_widgets_add(footer, "tamlinux.indicators", "", NULL, show_recording, dock);
		bar_widgets_refresh(true);
	}
	watch_display();
	fit_popup(dock, width);
}

atom_widget *register_panel(struct dock *dock, atom_widget *widget,
	enum panel_kind kind)
{
	if (dock->panel_count == PANEL_CONTROL_LIMIT) {
		atom_del(widget);
		return NULL;
	}
	dock->panels[dock->panel_count++] = (struct panel_control){widget, kind};
	return widget;
}

atom_widget *keyboard_explorer_add(struct dock *dock, atom_widget *parent)
{
	atom_widget *button = atom_button_add(parent, "\xf3\xb0\x8c\x8c"); /* 󰌌 */
	if (button) {
		atom_style(button, "flat");
		atom_tooltip_set(button, keyboard_board_tooltip());
		return register_panel(dock, button, PANEL_KEYBOARD_BOARD);
	}
	return button;
}

bool control_wanted(struct dock *dock, size_t index)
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

static int system_width(const struct dock *dock);

/* Popups grow rightward from the anchor's left edge, so start the anchor
 * half the panel's real width left of the widget's center. The compositor
 * slides it back on screen near an output edge. Coordinates are logical px. */
static const struct atom_rect *centered_under(atom_widget *widget,
	int fallback_x, int width)
{
	static struct atom_rect rect;
	struct atom_rect area = atom_geometry(widget);
	int per_thousand = atom_widget_px(widget, 1000);
	int center = per_thousand > 0 && area.w > 0 ?
		(int)(((long)area.x + area.w / 2) * 1000 / per_thousand) : fallback_x;
	rect = (struct atom_rect){ MAX(center - width / 2, 0), 0, 1, BAR_HEIGHT };
	return &rect;
}

static int panel_width(const struct dock *dock, enum panel_kind kind)
{
	if (is_applet(kind))
		return applet_width(kind - PANEL_APPLET);
	switch (kind) {
	case PANEL_GO: return GO_MENU_WIDTH;
	case PANEL_CLOCK: return applet_width(APPLET_CALENDAR);
	case PANEL_VERSION: return version_notes_width(dock);
	case PANEL_SYSTEM: return system_width(dock);
	default: return MENU_WIDTH;
	}
}

static const struct atom_rect *panel_anchor_rect(const struct dock *dock,
	struct panel_control panel, int fallback_x)
{
	if (panel.kind == PANEL_GO) {
		static struct atom_rect rect;
		struct atom_rect area = atom_geometry(panel.widget);
		int scale = atom_widget_px(panel.widget, 1200);
		int x = scale ? (int)((long)area.x * 1200 / scale) : fallback_x;
		rect = (struct atom_rect){ x, 0, 1, BAR_HEIGHT };
		return &rect;
	}
	return centered_under(panel.widget, fallback_x,
		panel_width(dock, panel.kind));
}

static struct panel_control hit_panel_widget(const struct dock *dock, atom_widget *hit)
{
	for (atom_widget *node = hit; node != NULL; node = atom_parent(node))
		for (size_t i = 0; i < dock->panel_count; i++)
			if (node == dock->panels[i].widget)
				return dock->panels[i];
	return (struct panel_control){0};
}

/* Open, pin, or toggle the panel for a matched widget, sharing one anchor
 * helper across hover and click. */
static bool bar_open_panel(struct dock *dock, struct panel_control panel,
	const struct atom_rect *rect, bool ephemeral, bool middle);

static void hover_cancel_open(struct dock *dock)
{
	if (dock->hover_open_timer) {
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_open_timer);
		dock->hover_open_timer = 0;
	}
}

static void hover_cancel_close(struct dock *dock)
{
	if (dock->hover_close_timer) {
		atom_loop_timer_cancel(atom_main_loop(), dock->hover_close_timer);
		dock->hover_close_timer = 0;
	}
}

void hover_reset(struct dock *dock)
{
	hover_cancel_open(dock);
	hover_cancel_close(dock);
	dock->menu_ephemeral = false;
	dock->popup_inside = false;
	dock->hover_anchor = NULL;
	dock->hover_panel = PANEL_NONE;
}

void panel_pin(struct dock *dock)
{
	hover_cancel_close(dock);
	dock->menu_ephemeral = false;
	dock->hover_anchor = NULL;
	dock->hover_panel = PANEL_NONE;
	if (applet_dock == dock)
		applet_pin_open();
}

/* A click or keypress inside an ephemeral popup pins it: later mouse-out
 * no longer closes it, and Esc, an outside click, or a second click does. */
void popup_pinned(atom_widget *hit, int x, int y, void *data)
{
	(void)hit;
	(void)x;
	(void)y;
	panel_pin(data);
}

/* Any non-Escape keypress with focus pins an ephemeral popup; Escape
 * keeps its dismiss binding. The event always passes through. */
bool popup_key_filter(atom_widget *window, uint32_t code,
	unsigned mods, const char *keysym, bool pressed, void *data)
{
	(void)window;
	(void)mods;
	(void)keysym;
	struct dock *dock = data;
	if (pressed && dock->menu_ephemeral && code != ATOM_KEY_ESC)
		panel_pin(dock);
	return false;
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

bool hover_close_fire(void *data)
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

void popup_hover(atom_widget *window, bool inside, void *data)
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
bool open_system_overlay(struct dock *dock)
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

void applet_panel_changed(enum applet applet, enum applet_panel state)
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
		panel_pin(dock);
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

void bar_widget_hover(atom_widget *window, atom_widget *hover, void *data)
{
	struct dock *dock = data;
	if (dock->window != window)
		return;
	struct panel_control panel = hit_panel_widget(dock, hover);
	atom_widget *owner = panel.widget;
	if (owner == NULL) {
		hover_cancel_open(dock);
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
	hover_cancel_open(dock);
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
	struct atom_rect rect = *panel_anchor_rect(dock, panel, 0);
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

static bool panel_matches_open(const struct dock *dock,
	enum panel_kind kind, bool middle)
{
	if (popup_dock() != dock || dock->selected != (int)kind)
		return false;
	if (kind == PANEL_CLOCK)
		return middle ? open_menu == dock : applet_dock == dock;
	return true;
}

/* Shared panel opener for clicks and hover. Both compute the anchor using
 * panel_anchor_rect() so panels never jump on click. */
static bool open_panel_of(struct dock *dock, struct panel_control panel,
	const struct atom_rect *rect, bool ephemeral, bool middle)
{
	struct atom_rect pos = *panel_anchor_rect(dock, panel, rect->x);
	if (is_applet(panel.kind)) {
		open_applet(dock, panel.kind - PANEL_APPLET, pos.x, ephemeral, false);
		return true;
	}
	switch (panel.kind) {
	case PANEL_GO:
		if (open_popup_sized(dock, panel.widget, &pos, GO_MENU_WIDTH, ephemeral))
			set_menu_route(dock, "root");
		return true;
	case PANEL_CLOCK:
		if (!middle)
			open_calendar(dock, pos.x, ephemeral);
		else if (open_popup(dock, dock->window, &pos, ephemeral))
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
		if (open_popup(dock, dock->window, &pos, ephemeral))
			show_panel(dock, panel.kind, false);
		return true;
	case PANEL_VERSION:
		if (!middle &&
		    open_popup_sized(dock, dock->window, &pos,
		    version_notes_width(dock), ephemeral))
			show_version_notes_panel(dock, false);
		return true;
	case PANEL_SYSTEM:
		if (open_popup_sized(dock, dock->window, &pos, system_width(dock), ephemeral)) {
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
	if (!ephemeral && panel_matches_open(dock, panel.kind, middle)) {
		if (dock->menu_ephemeral) {
			panel_pin(dock);
			return true;
		}
		close_menu();
		return true;
	}
	const bool opened = open_panel_of(dock, panel, rect, ephemeral, middle);
	/* open_applet has selected the applets' own items. */
	if (opened && !is_applet(panel.kind))
		select_item(dock, panel.kind);
	return opened;
}

/* Middle/right gestures run before the shared panel pass so a press never
 * opens a panel it was meant to act on. */
bool bar_press(atom_widget *hit, int x, int y,
	enum atom_pointer_button button, void *data)
{
	(void)y;
	struct dock *dock = data;
	hover_cancel_open(dock);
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
	case PANEL_TRAY:
		if (tray_bar_handle_item(panel.widget, x, button, close_menu))
			return true;
		if (button == ATOM_POINTER_LEFT || button == ATOM_POINTER_RIGHT)
			return bar_open_panel(dock, panel, &anchor, false, false);
		return false;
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
	if (popup_dock() == dock) {
		close_menu();
		return true;
	}
	if (open_popup_sized(dock, dock->window, &anchor, GO_MENU_WIDTH, false)) {
		set_menu_route(dock, "");
		select_item(dock, PANEL_GO);
	}
	return true;
}
