/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Glance: words on the bar, so most things need no panel. System is one page
 * with a row for each control. */

enum { GLANCE_WIDTH = 460 };

/* What the network is called, and how loud the sound is. The narrowest row
 * has room for the icons alone. */
static void glance_label(size_t level, char *text, size_t size)
{
	if (level == 3) {
		snprintf(text, size, "%s  %s", network_label(), audio_label());
		return;
	}
	char net[DESIGN_TEXT], sound[DESIGN_TEXT];
	item_state(ITEM_NETWORK, net, sizeof(net));
	const char *dot = strstr(net, " \xc2\xb7 ");
	if (dot)
		net[dot - net] = '\0';
	const char *name = g_str_has_prefix(net, "Ethernet") ? "Wired" :
		!strcmp(net, "Disconnected") ? "Offline" : net;
	item_state(ITEM_SOUND, sound, sizeof(sound));
	const char *volume = strrchr(sound, ' ');
	volume = !strcmp(sound, "none") || !volume ? "No sound" : volume + 1;
	snprintf(text, size, "%s %s   %s %s", network_label(), name, audio_label(), volume);
}

static void quick_action(atom_widget *button, void *data)
{
	(void)button;
	switch (GPOINTER_TO_UINT(data)) {
	case ITEM_BLUETOOTH: bluetooth_toggle_power(); break;
	case ITEM_SOUND: audio_toggle_mute(); break;
	case ITEM_DISPLAY: display_toggle_nightlight(); break;
	default: break;
	}
}

/* Each button says what a press does, so it changes with the state. */
static void design_actions_changed(void)
{
	char line[DESIGN_TEXT];
	tooltip_line(bluetooth_tooltip(), NULL, line, sizeof(line));
	atom_button_text_set(system_ui.action[ITEM_BLUETOOTH],
		!strcmp(line, "Bluetooth off") ? "Turn on" : "Turn off");
	tooltip_line(audio_tooltip(), "Output: ", line, sizeof(line));
	atom_button_text_set(system_ui.action[ITEM_SOUND],
		g_str_has_suffix(line, "Muted") ? "Unmute" : "Mute");
	tooltip_line(display_tooltip(), "Night light", line, sizeof(line));
	atom_button_text_set(system_ui.action[ITEM_DISPLAY],
		g_str_has_prefix(line, "Night light on") ? "Night light off" : "Night light on");
}

static bool glance_line(atom_widget *page, enum design_item item)
{
	atom_widget *line = atom_box_add(page, ATOM_HORIZONTAL);
	atom_widget *words = NULL;
	char text[DESIGN_TEXT];
	if (!line)
		return false;
	atom_style(line, "card");
	atom_box_padding_set(line, 8);
	atom_box_spacing_set(line, 8);
	atom_widget *glyph = atom_label_add(line, item_glyph(item));
	atom_min_size(glyph, 24, 0);
	atom_align(glyph, ATOM_FILL, ATOM_CENTER);
	words = atom_box_add(line, ATOM_VERTICAL);
	if (!words)
		return false;
	atom_box_padding_set(words, 0);
	atom_box_spacing_set(words, 0);
	atom_expand(words, 1, 0);
	atom_label_add(words, design_items[item].name);
	item_state(item, text, sizeof(text));
	system_ui.state[item] = atom_label_add(words, text);
	atom_style(system_ui.state[item], "small");
	atom_widget *action = NULL;
	if (item == ITEM_KEYBOARD)
		action = keyboard_layout_add(line, true);
	else if (item != ITEM_NETWORK)
		action = system_ui.action[item] = dock_button_add(line, "", quick_action,
			GUINT_TO_POINTER(item));
	atom_widget *more = dock_button_add(line, "More", show_item, GUINT_TO_POINTER(item));
	if (action)
		atom_align(action, ATOM_FILL, ATOM_CENTER);
	atom_align(more, ATOM_FILL, ATOM_CENTER);
	system_ui.item[item] = more;
	return more != NULL;
}

static void glance_show(struct dock *dock)
{
	atom_widget *page = system_page(dock);
	if (!page)
		return;
	atom_box_spacing_set(page, 6);
	atom_min_size(page, GLANCE_WIDTH, 0);
	for (size_t i = 0; i < ITEM_CONTROLS; i++)
		if (item_wanted(i) && !glance_line(page, i)) {
			close_menu();
			return;
		}
	/* What the bar has no words for. */
	atom_widget *rest = atom_table_add(page, 2, 2);
	atom_table_spacing_set(rest, 6, 6);
	atom_table_column_expand_set(rest, 0, 1);
	atom_table_column_expand_set(rest, 1, 1);
	static const enum design_item others[] = {
		ITEM_SYSINFO, ITEM_NOTIFY, ITEM_TRAY, ITEM_POWER,
	};
	size_t slot = 0;
	for (size_t i = 0; i < G_N_ELEMENTS(others); i++) {
		if (!item_wanted(others[i]))
			continue;
		char text[DESIGN_TEXT];
		snprintf(text, sizeof(text), "%s  %s", item_glyph(others[i]),
			design_items[others[i]].name);
		atom_widget *cell = atom_table_cell_add(rest, slot % 2, slot / 2, 1, 1);
		atom_widget *button = dock_button_add(cell, text, show_item,
			GUINT_TO_POINTER(others[i]));
		atom_expand(button, 1, 0);
		slot++;
	}
	design_actions_changed();
	atom_focus(system_ui.item[ITEM_NETWORK]);
	fit_popup(dock, GLANCE_WIDTH);
}

static bool glance_fill(struct dock *dock, atom_widget *row, size_t level)
{
	static const char *const middle[] = { "fred.weather", "fred.tides" };
	if (!add_row_start(dock, row, level, 0))
		return false;
	atom_widget *left = gap_add(row);
	atom_widget *clock = add_control(dock, row, "fred.clock");
	/* Tides go first on a narrow display, then agents, then the weather. */
	for (size_t i = 0; i + level < 2 || (i == 0 && level == 2); i++)
		if (!add_control(dock, row, middle[i]))
			return false;
	atom_widget *right = gap_add(row);
	if (!left || !clock || !right ||
	    (level < 2 && !add_control(dock, row, "fred.agents")) ||
	    !add_control(dock, row, "fred.tamversion"))
		return false;
	atom_data_set(left, dock);
	atom_data_set(right, dock);
	atom_box_center_on(row, clock, left, right);
	return add_row_end(dock, row, level);
}

static const struct design glance_design = {
	.name = "glance",
	.rows = 4,
	.fill = glance_fill,
	.label = glance_label,
	.show = glance_show,
	.pick = pick_item,
	.width = GLANCE_WIDTH + 16,
	.words = true,
};
