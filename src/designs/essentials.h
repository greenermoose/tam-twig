/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Essentials: the five and nothing else. System opens like the Go menu, with
 * a rail on the left and what it points at on the right. */

enum { RAIL_WIDTH = 184, RAIL_ROW = 34 };

static void rail_draw(atom_widget *canvas, struct atom_surface *s, struct atom_rect area,
	void *data)
{
	const enum system_item item = GPOINTER_TO_UINT(data);
	const bool on = system_ui.shown == item;
	const int radius = atom_widget_px(canvas, 4), pad = atom_widget_px(canvas, 10);
	if (on) {
		atom_draw_rrect(s, area, radius, atom_widget_color(canvas, "raised"));
		atom_draw_rrect_border(s, area, radius, MAX(1, atom_widget_px(canvas, 1)),
			atom_widget_color(canvas, "focus"));
	} else if (atom_focused(canvas)) {
		atom_draw_rrect_border(s, area, radius, MAX(1, atom_widget_px(canvas, 1)),
			atom_widget_color(canvas, "border"));
	}
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, 14);
	if (!font)
		return;
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	const atom_color fg = atom_widget_color(canvas, "fg");
	const char *glyph = system_item_glyph(item), *name = system_item_name(item);
	const int names = pad + atom_widget_px(canvas, 28);
	atom_text_draw_fit(s, font, area.x + pad, y, glyph, strlen(glyph), names - pad, fg);
	atom_text_draw_fit(s, font, area.x + names, y, name, strlen(name),
		area.w - names - pad, fg);
}

/* An applet draws its own panel, so its section only leads to it. */
static void rail_applet(atom_widget *button, void *data)
{
	(void)button;
	pick_system_item(GPOINTER_TO_UINT(data), system_ui.dock);
}

static bool rail_section(atom_widget *section, enum system_item item)
{
	if (system_item_applet(item) < 0)
		return fill_system_item(system_ui.dock, section, item);
	char text[DESIGN_TEXT];
	snprintf(text, sizeof(text), "%s  %s", system_item_glyph(item), system_item_name(item));
	atom_style(atom_label_add(section, text), "title");
	system_item_state(item, text, sizeof(text));
	if (*text)
		atom_label_add(section, text);
	snprintf(text, sizeof(text), "Open %s", system_item_name(item));
	return dock_button_add(section, text, rail_applet, GUINT_TO_POINTER(item));
}

static void rail_show(size_t item)
{
	if (!system_ui.side || system_ui.shown == item || !system_ui.item[item])
		return;
	const size_t before = system_ui.shown;
	system_ui.shown = item;
	if (before < SYSTEM_ITEMS)
		atom_canvas_redraw(system_ui.item[before]);
	atom_canvas_redraw(system_ui.item[item]);
	/* One mark on the rail, and the arrow keys go on from it. */
	atom_focus(system_ui.item[item]);
	atom_del(system_ui.section);
	atom_widget *section = atom_box_add(system_ui.side, ATOM_VERTICAL);
	system_ui.section = section;
	if (!section) {
		close_menu();
		return;
	}
	atom_expand(section, 1, 1);
	atom_box_padding_set(section, 4);
	atom_box_spacing_set(section, 8);
	if (!rail_section(section, item))
		close_menu();
}

static void rail_hover(atom_widget *window, atom_widget *hover, void *data)
{
	(void)window;
	(void)data;
	for (size_t i = 0; hover && system_ui.side && i < SYSTEM_ITEMS; i++)
		if (hover == system_ui.item[i])
			rail_show(i);
}

static void rail_step(int by)
{
	size_t at = system_ui.shown;
	do {
		if ((by < 0 && at == 0) || (by > 0 && at + 1 >= SYSTEM_ITEMS))
			return;
		at += (size_t)by;
	} while (!system_ui.item[at]);
	rail_show(at);
}

/* An applet's panel is one step away: a click goes straight to it. */
static void rail_pick(enum system_item item, void *dock)
{
	if (system_item_applet(item) >= 0)
		pick_system_item(item, dock);
	else
		rail_show(item);
}

static bool rail_input(atom_widget *canvas, const struct atom_canvas_input *in, void *data)
{
	(void)canvas;
	const enum system_item item = GPOINTER_TO_UINT(data);
	const bool enter = in->type == ATOM_CANVAS_KEY &&
		(in->key == ATOM_KEY_ENTER || in->key == ATOM_KEY_KPENTER);
	if (in->type == ATOM_CANVAS_KEY && in->key == ATOM_KEY_UP) {
		rail_step(-1);
		return true;
	}
	if (in->type == ATOM_CANVAS_KEY && in->key == ATOM_KEY_DOWN) {
		rail_step(1);
		return true;
	}
	if (in->type != ATOM_CANVAS_PRESS && !enter)
		return false;
	rail_pick(item, system_ui.dock);
	return true;
}

static void essentials_show(struct dock *dock)
{
	atom_widget *body = system_page(dock);
	atom_widget *row = body ? atom_box_add(body, ATOM_HORIZONTAL) : NULL;
	atom_widget *rail = row ? atom_box_add(row, ATOM_VERTICAL) : NULL;
	if (!rail) {
		close_menu();
		return;
	}
	atom_expand(row, 1, 1);
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	atom_min_size(row, RAIL_WIDTH + MENU_WIDTH, MENU_HEIGHT - 20);
	atom_box_padding_set(rail, 0);
	atom_box_spacing_set(rail, 2);
	atom_min_size(rail, RAIL_WIDTH, 0);
	for (size_t i = 0; i < SYSTEM_ITEMS; i++) {
		if (i == SYSTEM_CONTROLS)
			atom_separator_add(rail);
		if (!system_item_exists(i))
			continue;
		atom_widget *item = atom_canvas_add(rail, rail_draw, GUINT_TO_POINTER(i));
		if (!item)
			continue;
		atom_min_size(item, RAIL_WIDTH, RAIL_ROW);
		atom_canvas_input_set(item, rail_input, GUINT_TO_POINTER(i));
		atom_canvas_cursor_set(item, ATOM_CANVAS_CURSOR_POINTER);
		system_ui.item[i] = item;
	}
	atom_separator_add(row);
	system_ui.side = atom_box_add(row, ATOM_VERTICAL);
	atom_box_padding_set(system_ui.side, 0);
	atom_expand(system_ui.side, 1, 1);
	atom_win_widget_hover_set(dock->menu, rail_hover, NULL);
	rail_show(SYSTEM_NETWORK);
}

static bool essentials_fill(struct dock *dock, atom_widget *row, size_t level)
{
	if (!add_row_start(dock, row, 0))
		return false;
	atom_widget *left = gap_add(row);
	atom_widget *clock = add_control(dock, row, "fred.clock");
	atom_widget *right = gap_add(row);
	if (!left || !clock || !right || !add_control(dock, row, "fred.tamversion"))
		return false;
	atom_data_set(left, dock);
	atom_data_set(right, dock);
	atom_box_center_on(row, clock, left, right);
	return add_row_end(dock, row, level);
}

static const struct design essentials_design = {
	.name = "essentials",
	.rows = 1,
	.fill = essentials_fill,
	.show = essentials_show,
	.pick = rail_pick,
	.width = RAIL_WIDTH + MENU_WIDTH + 40,
	.height = MENU_HEIGHT,
};
