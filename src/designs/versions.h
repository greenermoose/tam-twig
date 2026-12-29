/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the version item opens: the components of Tamlinux and their versions
 * on a rail, and beside it the notes of the one that is pointed at. The
 * showcase names the file, which tools/workshop-components.lua writes. */

#include <sys/utsname.h>

enum { VERSIONS_RAIL = 230, VERSIONS_NOTES = 490, VERSIONS_ROW = 32,
	VERSIONS_WIDTH = VERSIONS_RAIL + VERSIONS_NOTES + 24, VERSIONS_MAX = 24 };

static struct {
	struct dock *dock;
	tam_jtree *file;
	atom_widget *body, *side, *section, *item[VERSIONS_MAX];
	size_t count, shown; /* the last item is More programs */
} versions_ui;

static tam_jtree *versions_component(size_t index)
{
	return tam_jtree_array_get_idx(member(versions_ui.file, "components"), index);
}

static bool versions_flag(tam_jtree *component, const char *key)
{
	return tam_jtree_get_boolean(member(component, key));
}

static void versions_gone(atom_widget *body, void *data)
{
	(void)data;
	if (versions_ui.body != body)
		return;
	tam_jtree_put(versions_ui.file);
	memset(&versions_ui, 0, sizeof(versions_ui));
}

static bool versions_is_more(size_t index)
{
	return index + 1 == versions_ui.count;
}

static void versions_draw(atom_widget *canvas, struct atom_surface *s, struct atom_rect area,
	void *data)
{
	const size_t index = GPOINTER_TO_UINT(data);
	const int radius = atom_widget_px(canvas, 4), pad = atom_widget_px(canvas, 10);
	if (versions_ui.shown == index) {
		atom_draw_rrect(s, area, radius, atom_widget_color(canvas, "raised"));
		atom_draw_rrect_border(s, area, radius, MAX(1, atom_widget_px(canvas, 1)),
			atom_widget_color(canvas, "focus"));
	}
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, 14);
	if (!font)
		return;
	tam_jtree *component = versions_component(index);
	const bool more = versions_is_more(index);
	const char *name = more ? "More programs" : string(component, "name");
	const char *number = more ? "" : string(component, "version");
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	const int numbers = atom_widget_px(canvas, 142);
	atom_text_draw_fit(s, font, area.x + pad, y, name, strlen(name),
		(more ? area.w - pad : numbers) - pad, atom_widget_color(canvas, "fg"));
	atom_text_draw_fit(s, font, area.x + numbers, y, number, strlen(number),
		area.w - numbers - pad, atom_widget_color(canvas,
			versions_flag(component, "changed") ? "accent" : "muted"));
}

static void versions_text(atom_widget *parent, const char *text, const char *style)
{
	atom_widget *label = atom_label_add(parent, text);
	atom_label_wrap_set(label, true);
	atom_align(label, ATOM_FILL, ATOM_START);
	if (style)
		atom_style(label, style);
}

/* The notes, newest first, under the version that each came with. */
static void versions_notes(atom_widget *page, tam_jtree *component, bool newest_only)
{
	tam_jtree *notes = member(component, "notes");
	const size_t count = tam_jtree_is_type(notes, TAM_JTREE_ARRAY) ?
		tam_jtree_array_length(notes) : 0;
	const char *before = "";
	for (size_t i = 0; i < count; i++) {
		tam_jtree *note = tam_jtree_array_get_idx(notes, i);
		const char *release = string(note, "release"), *number = string(note, "version");
		if (strcmp(before, release) != 0) {
			if (newest_only && i)
				return;
			g_autofree char *heading = *number && !newest_only ?
				g_strdup_printf("%s, in Tamlinux %s", number, release) :
				g_strdup_printf("Tamlinux %s", release);
			versions_text(page, heading, newest_only ? "small" : "accent");
			before = release;
		}
		versions_text(page, string(note, "text"), NULL);
	}
	if (!count)
		versions_text(page, "No notes since Tamlinux 0.8.10.", NULL);
}

static void versions_about(atom_widget *page, tam_jtree *component)
{
	if (strcmp(string(component, "name"), "Tamlinux") != 0) {
		versions_text(page, string(component, "about"), "small");
		return;
	}
	/* The system beneath is part of the answer to "what am I running". */
	struct utsname kernel;
	g_autofree char *system = g_get_os_info(G_OS_INFO_KEY_NAME);
	const bool known = uname(&kernel) == 0;
	if (known)
		kernel.release[strcspn(kernel.release, "-")] = '\0';
	g_autofree char *text = g_strdup_printf("On %s with Linux %s. A version in color "
		"changed in Tamlinux %s.", system ? system : "this computer",
		known ? kernel.release : "", string(component, "version"));
	versions_text(page, text, "small");
}

static void versions_show(size_t index)
{
	if (!versions_ui.side || versions_ui.shown == index || index >= versions_ui.count)
		return;
	const size_t before = versions_ui.shown;
	versions_ui.shown = index;
	if (before < versions_ui.count)
		atom_canvas_redraw(versions_ui.item[before]);
	atom_canvas_redraw(versions_ui.item[index]);
	atom_focus(versions_ui.item[index]);
	atom_del(versions_ui.section);
	atom_widget *scroll = atom_scroller_add(versions_ui.side);
	versions_ui.section = scroll;
	atom_widget *page = scroll ? atom_box_add(scroll, ATOM_VERTICAL) : NULL;
	if (!page) {
		close_menu();
		return;
	}
	atom_expand(scroll, 1, 1);
	atom_scroller_keyboard_set(scroll, true);
	atom_box_padding_set(page, 6);
	atom_box_spacing_set(page, 8);
	atom_align(page, ATOM_FILL, ATOM_START);
	if (!versions_is_more(index)) {
		tam_jtree *component = versions_component(index);
		g_autofree char *title = g_strdup_printf("%s %s", string(component, "name"),
			string(component, "version"));
		versions_text(page, title, "title");
		versions_about(page, component);
		atom_separator_add(page);
		versions_notes(page, component, false);
		return;
	}
	versions_text(page, "More programs", "title");
	const size_t count = tam_jtree_array_length(member(versions_ui.file, "components"));
	for (size_t i = index; i < count; i++) {
		tam_jtree *component = versions_component(i);
		g_autofree char *title = g_strdup_printf("%s %s", string(component, "name"),
			string(component, "version"));
		atom_separator_add(page);
		versions_text(page, title, versions_flag(component, "changed") ? "accent" : NULL);
		versions_notes(page, component, true);
	}
}

static void versions_hover(atom_widget *window, atom_widget *hover, void *data)
{
	(void)window;
	(void)data;
	for (size_t i = 0; hover && i < versions_ui.count; i++)
		if (hover == versions_ui.item[i])
			versions_show(i);
}

static bool versions_input(atom_widget *canvas, const struct atom_canvas_input *in, void *data)
{
	(void)canvas;
	const size_t index = GPOINTER_TO_UINT(data);
	if (in->type == ATOM_CANVAS_PRESS) {
		versions_show(index);
		return true;
	}
	if (in->type != ATOM_CANVAS_KEY ||
	    (in->key != ATOM_KEY_UP && in->key != ATOM_KEY_DOWN))
		return false;
	if (in->key == ATOM_KEY_DOWN)
		versions_show(index + 1);
	else if (index)
		versions_show(index - 1);
	return true;
}

/* False when there is nothing to show; then the item shows the notes it
 * always had. */
static bool versions_panel(struct dock *dock)
{
	const char *path = g_getenv("TAM_DOCK_COMPONENTS");
	tam_jtree *file = design_now() && design_now()->versions && path ?
		load_object(path, NULL) : NULL;
	tam_jtree *components = member(file, "components");
	const size_t count = tam_jtree_is_type(components, TAM_JTREE_ARRAY) ?
		tam_jtree_array_length(components) : 0;
	atom_widget *body = count ? replace_popup_body(dock) : NULL;
	if (!body || atom_on(body, ATOM_DESTROY, versions_gone, NULL) != 0) {
		tam_jtree_put(file);
		return false;
	}
	versions_ui.file = file;
	versions_ui.body = body;
	versions_ui.dock = dock;
	atom_expand(body, 1, 1);
	if (dock->menu_parent != dock->menu)
		atom_min_size(dock->menu_parent, VERSIONS_WIDTH, MENU_HEIGHT);
	atom_widget *row = atom_box_add(body, ATOM_HORIZONTAL);
	atom_widget *rail = atom_box_add(row, ATOM_VERTICAL);
	if (!rail) {
		close_menu();
		return true;
	}
	atom_expand(row, 1, 1);
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	/* One size, so that pointing down the rail never moves it. */
	atom_min_size(row, VERSIONS_RAIL + VERSIONS_NOTES, MENU_HEIGHT - 20);
	atom_box_padding_set(rail, 0);
	atom_box_spacing_set(rail, 2);
	atom_min_size(rail, VERSIONS_RAIL, 0);
	for (size_t i = 0; i < count && i < VERSIONS_MAX; i++) {
		const bool more = versions_flag(versions_component(i), "more");
		if (i == 1 || more)
			atom_separator_add(rail);
		atom_widget *item = atom_canvas_add(rail, versions_draw, GUINT_TO_POINTER(i));
		if (!item) {
			close_menu();
			return true;
		}
		atom_min_size(item, VERSIONS_RAIL, VERSIONS_ROW);
		atom_canvas_input_set(item, versions_input, GUINT_TO_POINTER(i));
		atom_canvas_cursor_set(item, ATOM_CANVAS_CURSOR_POINTER);
		versions_ui.item[versions_ui.count++] = item;
		if (more)
			break;
	}
	atom_separator_add(row);
	versions_ui.side = atom_box_add(row, ATOM_VERTICAL);
	atom_box_padding_set(versions_ui.side, 0);
	atom_expand(versions_ui.side, 1, 1);
	versions_ui.shown = versions_ui.count;
	atom_win_widget_hover_set(dock->menu, versions_hover, NULL);
	versions_show(0);
	fit_popup(dock, VERSIONS_WIDTH);
	return true;
}
