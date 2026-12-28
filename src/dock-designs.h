/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Dock designs shown by a workshop (tam-workshop-showcase). main.c includes
 * this only for tam-dock-designs, a second build of the same sources; none
 * of it is in tam-dock. TAM_DOCK_DESIGN names the design. */

static bool design_is(const char *name)
{
	return g_strcmp0(g_getenv("TAM_DOCK_DESIGN"), name) == 0;
}

/* Quiet: workspaces, the clock, and one status button that opens a list of
 * everything else. The button takes the place of an Overflow button, so the
 * list, its keys and its panels are the ones the dock already has. */
static void quiet_label(char *text, size_t size)
{
	snprintf(text, size, "%s  %s%s%s", network_label(), audio_label(),
		power_visible() ? "  " : "", power_visible() ? power_label() : "");
}

static void design_status_changed(void)
{
	if (!design_is("quiet"))
		return;
	char text[128];
	quiet_label(text, sizeof(text));
	for (size_t i = 0; i < MAX_OUTPUTS; i++)
		if (docks[i].window && docks[i].prog_buttons[0])
			atom_button_text_set(docks[i].prog_buttons[0], text);
}

static atom_widget *add_quiet_row(struct dock *dock, bool *kept, atom_widget **button)
{
	atom_widget *row = atom_box_add(dock->window, ATOM_HORIZONTAL);
	if (!row)
		return NULL;
	size_t panel_count = dock->panel_count;
	atom_widget *clock = NULL, *left = NULL, *right = NULL;
	atom_box_spacing_set(row, 8);
	atom_visible_set(row, false);
	memset(kept, 0, CONTROL_LIMIT * sizeof(*kept));
	if (!edge_add(dock, row) || !add_go(dock, row))
		goto failed;
	for (size_t i = 0; i < dock->control_count; i++) {
		if (strcmp(dock->controls[i], "fred.workspaces") != 0)
			continue;
		kept[i] = add_control(dock, row, dock->controls[i]) != NULL;
	}
	left = gap_add(row);
	for (size_t i = 0; i < dock->control_count && !clock; i++) {
		if (strcmp(dock->controls[i], "fred.clock") != 0)
			continue;
		clock = add_control(dock, row, dock->controls[i]);
		kept[i] = clock != NULL;
	}
	right = gap_add(row);
	if (!left || !right)
		goto failed;
	atom_data_set(left, dock);
	atom_data_set(right, dock);
	if (clock)
		atom_box_center_on(row, clock, left, right);
	char text[128];
	quiet_label(text, sizeof(text));
	*button = atom_button_add(row, text);
	if (*button && edge_add(dock, row))
		return row;
failed:
	*button = NULL;
	dock->panel_count = panel_count;
	atom_del(row);
	return NULL;
}

/* The row of this design, or NULL to let the dock choose one of its own. */
static atom_widget *design_row(struct dock *dock, int width)
{
	if (design_is("quiet") && dock->prog[0] && atom_box_fits(dock->prog[0], width, false))
		return dock->prog[0];
	return NULL;
}
