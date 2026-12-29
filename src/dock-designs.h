/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Dock designs shown by a workshop (tam-workshop-showcase). main.c includes
 * this only for tam-dock-designs, a second build of the same sources; none
 * of it is in tam-dock. TAM_DOCK_DESIGN names the design.
 *
 * A design replaces the dock's rows with its own, widest first. Each row has
 * Go, the workspaces, the time, the version and one System item, so none of
 * them ever goes into Overflow. The dock's full row stays, hidden: it keeps
 * every widget running and up to date.
 *
 * This file has what the designs share. Each design is a file in designs/. */

enum { DESIGN_ROWS = 4, DESIGN_TEXT = 192 };

/* What System holds: the controls first, then everything else. */
enum design_item {
	ITEM_NETWORK, ITEM_BLUETOOTH, ITEM_SOUND, ITEM_KEYBOARD, ITEM_DISPLAY,
	ITEM_CONTROLS, /* how many of the above */
	ITEM_WEATHER = ITEM_CONTROLS, ITEM_TIDES, ITEM_AGENTS, ITEM_SYSINFO,
	ITEM_NOTIFY, ITEM_TRAY, ITEM_POWER,
	ITEM_COUNT,
};

struct design {
	const char *name;
	size_t rows;
	/* Fill a row. level 0 is the widest. */
	bool (*fill)(struct dock *dock, atom_widget *row, size_t level);
	/* The System item's text, and its panel inside dock->menu_parent. pick
	 * does what choosing an item in the panel does. */
	void (*label)(size_t level, char *text, size_t size);
	void (*show)(struct dock *dock);
	void (*pick)(enum design_item item);
	int width, height; /* of the panel; height 0 fits its page */
	bool words; /* items show words, not only an icon */
	bool versions; /* the version item opens the components */
};

struct design_row {
	atom_widget *row, *workspaces, *system, *notify, *power, *recording;
};

static struct design_row design_rows[MAX_OUTPUTS][DESIGN_ROWS];

/* The open System panel. Everything in it goes when body does. */
static struct {
	struct dock *dock;
	atom_widget *body, *side, *section;
	atom_widget *item[ITEM_COUNT], *state[ITEM_COUNT], *action[ITEM_COUNT];
	size_t shown;
} system_ui;

static const struct design *design_now(void);
static void design_actions_changed(void);

#include "designs/words.h"
#include "designs/versions.h"

/* ------------------------------------------------- what the widgets say */

/* The first line of a tooltip, or the line that starts with prefix. */
static bool tooltip_line(const char *tooltip, const char *prefix, char *text, size_t size)
{
	for (const char *line = tooltip; line && *line; ) {
		size_t length = strcspn(line, "\n");
		if (!prefix || g_str_has_prefix(line, prefix)) {
			snprintf(text, size, "%.*s", (int)length, line);
			return true;
		}
		line += length;
		line += *line == '\n';
	}
	if (size)
		*text = '\0';
	return false;
}

/* One line about each item, for panels that show how things are. */
static void item_state(enum design_item item, char *text, size_t size)
{
	char line[DESIGN_TEXT], more[DESIGN_TEXT];
	*text = '\0';
	switch (item) {
	case ITEM_NETWORK:
		tooltip_line(network_tooltip(), NULL, text, size);
		break;
	case ITEM_BLUETOOTH: {
		tooltip_line(bluetooth_tooltip(), NULL, line, sizeof(line));
		const char *next = strchr(bluetooth_tooltip(), '\n');
		more[0] = '\0';
		if (!strcmp(line, "Bluetooth on") && next && next[1] != '\n')
			tooltip_line(next + 1, NULL, more, sizeof(more));
		snprintf(text, size, "%s", *more ? more :
			!strcmp(line, "Bluetooth on") ? "On, nothing connected" :
			!strcmp(line, "Bluetooth off") ? "Off" : line);
		break;
	}
	case ITEM_SOUND:
		if (tooltip_line(audio_tooltip(), "Output: ", line, sizeof(line)))
			snprintf(text, size, "%s", line + strlen("Output: "));
		break;
	case ITEM_KEYBOARD:
		snprintf(text, size, "Layout and shortcuts");
		break;
	case ITEM_DISPLAY:
		tooltip_line(display_tooltip(), "Brightness", line, sizeof(line));
		if (g_str_has_suffix(line, "unsupported"))
			line[0] = '\0';
		tooltip_line(display_tooltip(), "Night light", more, sizeof(more));
		more[strcspn(more, "\xc2")] = '\0'; /* up to the middle dot */
		g_strchomp(more);
		if (*line)
			*more = (char)g_ascii_tolower(*more);
		g_strlcpy(text, line, size);
		if (*line && *more)
			g_strlcat(text, ", ", size);
		g_strlcat(text, more, size);
		break;
	case ITEM_POWER:
		tooltip_line(power_tooltip(), NULL, text, size);
		break;
	case ITEM_NOTIFY:
		if (notify_unseen())
			snprintf(text, size, "%zu unread", notify_unseen());
		else
			snprintf(text, size, notify_silenced() ? "Silenced" : "Nothing unread");
		break;
	default:
		break;
	}
}

static const struct {
	const char *name;
	int applet; /* or -1 */
} design_items[ITEM_COUNT] = {
	[ITEM_NETWORK] = { "Network", -1 },
	[ITEM_BLUETOOTH] = { "Bluetooth", -1 },
	[ITEM_SOUND] = { "Sound", -1 },
	[ITEM_KEYBOARD] = { "Keyboard", -1 },
	[ITEM_DISPLAY] = { "Display", -1 },
	[ITEM_WEATHER] = { "Weather", APPLET_WEATHER },
	[ITEM_TIDES] = { "Tides", APPLET_TIDES },
	[ITEM_AGENTS] = { "Agents", APPLET_AGENTS },
	[ITEM_SYSINFO] = { "System information", APPLET_SYSINFO },
	[ITEM_NOTIFY] = { "Notifications", -1 },
	[ITEM_TRAY] = { "Tray icons", -1 },
	[ITEM_POWER] = { "Battery", -1 },
};

static const char *item_glyph(enum design_item item)
{
	const int applet = design_items[item].applet;
	if (applet >= 0)
		return *applet_label(applet) ? applet_label(applet) : applet_tiles[applet].glyph;
	switch (item) {
	case ITEM_NETWORK: return network_label();
	case ITEM_BLUETOOTH: return bluetooth_label();
	case ITEM_SOUND: return audio_label();
	case ITEM_KEYBOARD: return "\xf3\xb0\x8c\x8c"; /* 󰌌 */
	case ITEM_DISPLAY: return display_label();
	case ITEM_NOTIFY: return notify_silenced() ? "\xf3\xb0\x82\x9b" : "\xf3\xb0\x82\x9a"; /* 󰂛 󰂚 */
	case ITEM_TRAY: return "\xf3\xb0\x80\xbb"; /* 󰀻 */
	case ITEM_POWER: return overflow_glyph_for(POWER_ID);
	default: return "";
	}
}

static bool item_wanted(enum design_item item)
{
	const int applet = design_items[item].applet;
	return applet >= 0 ? applet_visible(applet) :
		item == ITEM_BLUETOOTH ? bluetooth_visible() :
		item == ITEM_TRAY ? tray_visible() :
		item == ITEM_POWER ? power_visible() : true;
}

/* ------------------------------------------------------- System's panel */

static void system_gone(atom_widget *body, void *data)
{
	(void)data;
	if (system_ui.body == body)
		memset(&system_ui, 0, sizeof(system_ui));
}

/* Opened by a key, the panel is a card in an overlay (design_open_named),
 * which does not follow its content the way a popup does. */
static void size_card(struct dock *dock, int height)
{
	if (dock->menu_parent != dock->menu)
		atom_min_size(dock->menu_parent, design_now()->width, height);
}

/* A new, empty body for System's own page. */
static atom_widget *system_page(struct dock *dock)
{
	atom_widget *body = replace_popup_body(dock);
	if (!body || atom_on(body, ATOM_DESTROY, system_gone, NULL) != 0) {
		close_menu();
		return NULL;
	}
	atom_expand(body, 1, 1);
	size_card(dock, design_now()->height);
	system_ui.dock = dock;
	system_ui.body = body;
	system_ui.shown = ITEM_COUNT;
	return body;
}

static void system_back(atom_widget *button, void *data)
{
	(void)button;
	struct dock *dock = data;
	if (dock->menu)
		atom_win_key_filter_set(dock->menu, popup_key_filter, dock);
	design_now()->show(dock);
}

/* An applet draws its own panel, so it takes the place of System's. */
static void open_item_applet(atom_widget *button, void *data)
{
	(void)button;
	struct dock *dock = system_ui.dock ? system_ui.dock : open_menu;
	if (dock && open_applet(dock, GPOINTER_TO_INT(data), dock->menu_x, false, SIZE_MAX))
		select_item(dock, PANEL_SYSTEM);
}

/* A page of its own in place of System's, with the way back on top. */
static atom_widget *system_subpage(struct dock *dock)
{
	atom_widget *col = replace_popup_body(dock);
	atom_widget *back = col ? dock_button_add(col, "Back to System", system_back, dock) : NULL;
	if (!back) {
		close_menu();
		return NULL;
	}
	atom_expand(col, 1, 1);
	size_card(dock, MENU_HEIGHT);
	atom_focus(back);
	return col;
}

static void show_keys(atom_widget *button, void *data)
{
	(void)button;
	struct dock *dock = data;
	atom_widget *col = system_subpage(dock);
	if (!col)
		return;
	if (!keyboard_board_panel(col, dock->menu, close_menu))
		close_menu();
	else
		fit_popup(dock, 0);
}

/* Put the item's own panel in col. */
static bool item_panel(struct dock *dock, atom_widget *col, enum design_item item)
{
	const int applet = design_items[item].applet;
	if (applet >= 0) {
		char text[DESIGN_TEXT];
		snprintf(text, sizeof(text), "%s  %s", item_glyph(item), design_items[item].name);
		atom_style(atom_label_add(col, text), "title");
		if (applet_words(applet, text, sizeof(text)))
			atom_label_add(col, text);
		snprintf(text, sizeof(text), "Open %s", design_items[item].name);
		return dock_button_add(col, text, open_item_applet, GINT_TO_POINTER(applet));
	}
	switch (item) {
	case ITEM_NETWORK:
		return network_panel(col, close_menu);
	case ITEM_BLUETOOTH:
		return bluetooth_panel(col, close_menu);
	case ITEM_SOUND:
		return audio_panel(col, close_menu);
	case ITEM_DISPLAY:
		return dock_button_add(col, "Arrange displays", open_item_applet,
			GINT_TO_POINTER(APPLET_MONITOR)) && display_panel(col, close_menu);
	case ITEM_KEYBOARD:
		atom_style(atom_label_add(col, "Keyboard"), "title");
		if (!keyboard_layout_visible())
			atom_style(atom_label_add(col, "One layout is set up."), "muted");
		return keyboard_layout_add(col, true) &&
			dock_button_add(col, "Show the keys and their shortcuts", show_keys, dock);
	case ITEM_NOTIFY:
		return notify_panel(col, close_menu);
	case ITEM_TRAY:
		return tray_panel(col, close_menu);
	case ITEM_POWER:
		return power_panel(col, close_menu);
	default:
		return false;
	}
}

/* An item chosen from a page that has no room for its panel. */
static void pick_item(enum design_item item)
{
	struct dock *dock = open_menu;
	if (!dock)
		return;
	if (design_items[item].applet >= 0) {
		open_item_applet(NULL, GINT_TO_POINTER(design_items[item].applet));
		return;
	}
	atom_widget *col = system_subpage(dock);
	if (!col)
		return;
	if (!item_panel(dock, col, item))
		close_menu();
	else
		fit_popup(dock, MENU_WIDTH);
}

static void show_item(atom_widget *button, void *data)
{
	(void)button;
	pick_item(GPOINTER_TO_UINT(data));
}

static bool design_open(struct dock *dock, const struct atom_rect *rect, bool ephemeral)
{
	if (!open_popup_sized(dock, dock->window, rect, design_now()->width, ephemeral))
		return false;
	design_now()->show(dock);
	return open_menu == dock;
}

/* Opened by a key, there is no press to hang a popup on: use an overlay at
 * the end of the bar, where the System item is. */
static bool design_open_named(struct dock *dock)
{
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
	dock->menu_x = (int)((long)atom_geometry(dock->window).w * 1000 /
		MAX(1, atom_widget_px(dock->window, 1000)));
	design_now()->show(dock);
	if (open_menu != dock)
		return false;
	g_strlcpy(open_panel_id, DESIGN_SYSTEM_ID, sizeof(open_panel_id));
	select_item(dock, PANEL_SYSTEM);
	return true;
}

/* ------------------------------------------------------------- the rows */

static struct design_row *row_of(struct dock *dock, size_t level)
{
	return &design_rows[dock - docks][level];
}

static bool power_low(void)
{
	int percent = 100;
	char line[DESIGN_TEXT];
	return power_visible() &&
		tooltip_line(power_tooltip(), "Battery ", line, sizeof(line)) &&
		strstr(line, "On battery") &&
		sscanf(line, "Battery %d%%", &percent) == 1 && percent <= 20;
}

static void system_label(size_t level, char *text, size_t size)
{
	(void)level;
	snprintf(text, size, "%s  %s  System", network_label(), audio_label());
}

/* Go, the workspaces and the inset, at the left of every row. */
static bool add_row_start(struct dock *dock, atom_widget *row, size_t level,
	unsigned titles)
{
	if (!edge_add(dock, row) || !add_go(dock, row))
		return false;
	atom_widget *workspaces = titles ?
		bar_widgets_add_titled(row, dock->output.name, titles, &dock->revealed,
			&dock->frozen) :
		add_control(dock, row, "fred.workspaces");
	row_of(dock, level)->workspaces = workspaces;
	return workspaces != NULL;
}

/* What needs attention, near the right of every row. */
static bool add_attention(struct dock *dock, atom_widget *row, size_t level)
{
	struct design_row *it = row_of(dock, level);
	it->recording = bar_widgets_add_recording(row, &dock->frozen, show_recording, dock);
	it->power = add_control(dock, row, POWER_ID);
	it->notify = add_control(dock, row, NOTIFY_ID);
	return it->recording && it->power && it->notify;
}

/* System, the last item of every row. */
static bool add_system(struct dock *dock, atom_widget *row, size_t level)
{
	struct design_row *it = row_of(dock, level);
	char text[DESIGN_TEXT];
	design_now()->label(level, text, sizeof(text));
	atom_widget *system = atom_button_add(row, text);
	if (!system)
		return false;
	atom_style(system, "flat");
	it->system = register_panel(dock, system, PANEL_SYSTEM);
	return it->system && edge_add(dock, row);
}

static bool add_row_end(struct dock *dock, atom_widget *row, size_t level)
{
	return add_attention(dock, row, level) && add_system(dock, row, level);
}

/* What the network is called. */
static void network_words(char *text, size_t size)
{
	char net[DESIGN_TEXT];
	item_state(ITEM_NETWORK, net, sizeof(net));
	const char *dot = strstr(net, " \xc2\xb7 ");
	if (dot)
		net[dot - net] = '\0';
	snprintf(text, size, "%s %s", network_label(),
		g_str_has_prefix(net, "Ethernet") ? "Wired" :
		!strcmp(net, "Disconnected") ? "Offline" : net);
}

/* How loud the sound is. */
static void sound_words(char *text, size_t size)
{
	char sound[DESIGN_TEXT];
	item_state(ITEM_SOUND, sound, sizeof(sound));
	const char *volume = strrchr(sound, ' ');
	snprintf(text, size, "%s %s", audio_label(),
		!strcmp(sound, "none") || !volume ? "No sound" : volume + 1);
}

/* Something the designs show has changed. */
static void design_status_changed(void)
{
	const struct design *design = design_now();
	if (!design)
		return;
	char text[DESIGN_TEXT];
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		if (!dock->window)
			continue;
		for (size_t level = 0; level < design->rows; level++) {
			struct design_row *it = &design_rows[i][level];
			if (!it->system)
				continue;
			design->label(level, text, sizeof(text));
			atom_button_text_set(it->system, text);
			/* Reading the notifications must not take away the item
			 * that their panel hangs from. */
			if (notify_unseen() || popup_dock() != dock)
				atom_visible_set(it->notify, notify_unseen() > 0);
			atom_visible_set(it->power, power_low());
		}
		for (size_t j = 0; design->words && j < dock->panel_count; j++) {
			char words[DESIGN_TEXT - 32];
			const enum panel_kind kind = dock->panels[j].kind;
			if (kind == PANEL_NETWORK || kind == PANEL_AUDIO) {
				(kind == PANEL_AUDIO ? sound_words : network_words)(text, sizeof(text));
				atom_button_text_set(dock->panels[j].widget, text);
				continue;
			}
			if (!is_applet(kind) || !applet_words(kind - PANEL_APPLET,
			    words, sizeof(words)))
				continue;
			/* A name and a percentage need the icon to say of what. */
			snprintf(text, sizeof(text), "%s %s", item_glyph(ITEM_AGENTS), words);
			atom_button_text_set(dock->panels[j].widget,
				kind == PANEL_APPLET + APPLET_AGENTS ? text : words);
		}
	}
	for (size_t i = 0; system_ui.body && i < ITEM_COUNT; i++) {
		if (!system_ui.state[i])
			continue;
		item_state(i, text, sizeof(text));
		atom_label_text_set(system_ui.state[i], text);
	}
	if (system_ui.body)
		design_actions_changed();
}

static void add_design_rows(struct dock *dock)
{
	const struct design *design = design_now();
	memset(design_rows[dock - docks], 0, sizeof(design_rows[0]));
	for (size_t level = 0; design && level < design->rows; level++) {
		atom_widget *row = atom_box_add(dock->window, ATOM_HORIZONTAL);
		if (!row)
			return;
		atom_box_spacing_set(row, 8);
		atom_visible_set(row, false);
		const size_t panels = dock->panel_count;
		if (design->fill(dock, row, level)) {
			row_of(dock, level)->row = row;
			continue;
		}
		dock->panel_count = panels;
		memset(row_of(dock, level), 0, sizeof(struct design_row));
		atom_del(row);
	}
	design_status_changed();
}

/* The widest row that fits. The last one stays even where it does not, so
 * nothing required ever moves into a menu. */
static atom_widget *design_row(struct dock *dock, int width)
{
	const struct design *design = design_now();
	atom_widget *row = NULL;
	for (size_t level = 0; design && level < design->rows; level++) {
		atom_widget *next = row_of(dock, level)->row;
		if (!next)
			continue;
		/* A window's new title must not close the open panel. */
		if (next == dock->shown && popup_dock() == dock)
			return next;
		if (!row || !atom_box_fits(row, width, false))
			row = next;
	}
	return row;
}

/* For tests: the row each bar shows, and the items in it from the left. */
static void design_report(char *reply, size_t size)
{
	static const char *const names[PANEL_APPLET] = {
		[PANEL_GO] = "go", [PANEL_CLOCK] = "clock", [PANEL_VERSION] = "version",
		[PANEL_NOTIFY] = "notifications", [PANEL_POWER] = "power",
		[PANEL_NETWORK] = "network", [PANEL_AUDIO] = "sound",
		[PANEL_SYSTEM] = "system",
	};
	reply[0] = '\0';
	for (size_t i = 0; i < MAX_OUTPUTS; i++) {
		struct dock *dock = &docks[i];
		if (!dock->window)
			continue;
		const int width = atom_geometry(dock->window).w;
		for (size_t level = 0; level < DESIGN_ROWS; level++) {
			struct design_row *it = &design_rows[i][level];
			if (!it->row || it->row != dock->shown)
				continue;
			g_autoptr(GString) out = g_string_new(NULL);
			struct atom_rect area = atom_geometry(it->workspaces);
			g_string_append_printf(out, "%s row=%zu%s", dock->output.name, level,
				area.w > 0 && area.x + area.w <= width ? " workspaces" : "");
			for (size_t j = 0; j < dock->panel_count; j++) {
				atom_widget *item = dock->panels[j].widget;
				const enum panel_kind kind = dock->panels[j].kind;
				area = atom_geometry(item);
				if (atom_parent(item) != it->row || area.w <= 0 || area.x < 0 ||
				    area.x + area.w > width ||
				    (item == it->notify && !notify_unseen()) ||
				    (item == it->power && !power_low()))
					continue;
				g_string_append_printf(out, " %s", is_applet(kind) ?
					applet_id(kind - PANEL_APPLET) : names[kind]);
			}
			g_strlcat(reply, out->str, size);
			g_strlcat(reply, "\n", size);
		}
	}
}

/* Nothing here can press inside a headless desktop, so tests have commands:
 *   designItems      what the bars show
 *   designPick NAME  choose an item in the open System panel
 *   designBack       go back to System's own page
 *   designVersion N  point at the component N of the open version panel;
 *                    answers with its name and version
 * Picking answers with what is open after it. */
static bool design_command(int argc, const char *const *argv, char *reply, size_t size)
{
	if (!design_now())
		return false;
	if (argc == 1 && !strcmp(argv[0], "designItems")) {
		design_report(reply, size);
		return true;
	}
	if (argc == 2 && !strcmp(argv[0], "designVersion")) {
		versions_show(strtoul(argv[1], NULL, 10));
		tam_jtree *component = versions_component(versions_ui.shown);
		if (versions_ui.body && versions_is_more(versions_ui.shown))
			g_strlcpy(reply, "More programs", size);
		else if (versions_ui.body)
			snprintf(reply, size, "%s %s", string(component, "name"),
				string(component, "version"));
		return true;
	}
	const bool back = argc == 1 && !strcmp(argv[0], "designBack");
	if (!back && (argc != 2 || strcmp(argv[0], "designPick")))
		return false;
	if (back && open_menu)
		system_back(NULL, open_menu);
	for (size_t i = 0; !back && open_menu && i < ITEM_COUNT; i++)
		if (item_wanted(i) && !strcmp(argv[1], design_items[i].name)) {
			design_now()->pick(i);
			break;
		}
	g_strlcpy(reply, applet_dock ? "applet" : system_ui.body ? "page" :
		open_menu ? "item" : "closed", size);
	return true;
}

#include "designs/essentials.h"
#include "designs/glance.h"
#include "designs/windows.h"

static const struct design *design_now(void)
{
	static const struct design *const all[] = {
		&essentials_design, &glance_design, &windows_design,
	};
	const char *name = g_getenv("TAM_DOCK_DESIGN");
	for (size_t i = 0; i < G_N_ELEMENTS(all); i++)
		if (g_strcmp0(name, all[i]->name) == 0)
			return all[i];
	return NULL;
}
