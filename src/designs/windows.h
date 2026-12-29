/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Windows: the empty space says what is open. Each workspace has the titles
 * of its windows. System is a grid of large buttons with names. */

enum { TILE_COLUMNS = 3, TILE_WIDTH = 150, TILE_HEIGHT = 48 };

static void tile_clicked(atom_widget *button, void *data)
{
	(void)button;
	pick_system_item(GPOINTER_TO_UINT(data), system_ui.dock);
}

static void windows_show(struct dock *dock)
{
	atom_widget *page = system_page(dock);
	size_t tiles = 0;
	for (size_t i = 0; i < SYSTEM_ITEMS; i++)
		tiles += system_item_exists(i);
	atom_widget *table = page ? atom_table_add(page, TILE_COLUMNS,
		(tiles + TILE_COLUMNS - 1) / TILE_COLUMNS) : NULL;
	if (!table) {
		close_menu();
		return;
	}
	atom_table_spacing_set(table, 8, 10);
	for (size_t c = 0; c < TILE_COLUMNS; c++)
		atom_table_column_expand_set(table, c, 1);
	size_t slot = 0;
	for (size_t i = 0; i < SYSTEM_ITEMS; i++) {
		if (!system_item_exists(i))
			continue;
		char text[DESIGN_TEXT];
		atom_widget *cell = atom_table_cell_add(table, slot % TILE_COLUMNS,
			slot / TILE_COLUMNS, 1, 1);
		slot++;
		if (!cell)
			continue;
		atom_box_spacing_set(cell, 2);
		snprintf(text, sizeof(text), "%s  %s", system_item_glyph(i), system_item_name(i));
		atom_widget *button = dock_button_add(cell, text, tile_clicked, GUINT_TO_POINTER(i));
		atom_min_size(button, TILE_WIDTH, TILE_HEIGHT);
		system_ui.item[i] = button;
		system_item_state(i, text, sizeof(text));
		atom_widget *state = atom_label_add(cell, text);
		atom_style(state, "small");
		atom_min_size(state, TILE_WIDTH, 0);
		system_ui.state[i] = state;
	}
	atom_focus(system_ui.item[SYSTEM_NETWORK]);
	fit_popup(dock, 3 * TILE_WIDTH + 32);
}

static bool windows_fill(struct dock *dock, atom_widget *row, size_t level)
{
	/* How many characters of titles each workspace may show. */
	static const unsigned titles[] = { 48, 28, 14, 0 };
	if (!add_row_start(dock, row, titles[level]))
		return false;
	atom_widget *gap = gap_add(row);
	if (!gap || !add_control(dock, row, "fred.tamversion") ||
	    !add_control(dock, row, "fred.clock"))
		return false;
	atom_data_set(gap, dock);
	return add_row_end(dock, row, level);
}

static const struct design windows_design = {
	.name = "windows",
	.rows = 4,
	.fill = windows_fill,
	.show = windows_show,
	.pick = pick_system_item,
	.width = 3 * TILE_WIDTH + 32,
};
