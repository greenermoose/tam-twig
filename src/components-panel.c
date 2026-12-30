/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the version item opens: the components of Tamlinux and their versions
 * on a rail, and beside it the notes of the one that is pointed at. Grow
 * writes components.json beside version-notes.txt when it installs. */
#define _POSIX_C_SOURCE 200809L
#include "components-panel.h"

#include "dock-data.h"
#include "dock-util.h"

#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>

enum { ROW = 32, MOST = 24, FILE_LIMIT = 262144 };

static struct {
	void (*close)(void);
	tam_jtree *file;
	atom_widget *body, *side, *section, *item[MOST];
	size_t count, shown;
	bool more; /* the last item is More programs */
} ui;

static tam_jtree *component_at(size_t index)
{
	return tam_jtree_array_get_idx(tam_jtree_object_get(ui.file, "components"), index);
}

static bool components_flag(tam_jtree *component, const char *key)
{
	return tam_jtree_get_boolean(tam_jtree_object_get(component, key));
}

static void components_gone(atom_widget *body, void *data)
{
	(void)data;
	if (ui.body != body)
		return;
	tam_jtree_put(ui.file);
	memset(&ui, 0, sizeof(ui));
}

static bool components_is_more(size_t index)
{
	return ui.more && index + 1 == ui.count;
}

static void components_draw(atom_widget *canvas, struct atom_surface *s, struct atom_rect area,
	void *data)
{
	const size_t index = GPOINTER_TO_UINT(data);
	const int radius = atom_widget_px(canvas, 4), pad = atom_widget_px(canvas, 10);
	if (ui.shown == index) {
		atom_draw_rrect(s, area, radius, atom_widget_color(canvas, "raised"));
		atom_draw_rrect_border(s, area, radius, MAX(1, atom_widget_px(canvas, 1)),
			atom_widget_color(canvas, "focus"));
	}
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, 14);
	if (!font)
		return;
	tam_jtree *component = component_at(index);
	const bool more = components_is_more(index);
	const char *name = more ? "More programs" : tam_jtree_str(component, "name", "");
	const char *number = more ? "" : tam_jtree_str(component, "version", "");
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	const int numbers = atom_widget_px(canvas, 142);
	atom_text_draw_fit(s, font, area.x + pad, y, name, strlen(name),
		(more ? area.w - pad : numbers) - pad, atom_widget_color(canvas, "fg"));
	atom_text_draw_fit(s, font, area.x + numbers, y, number, strlen(number),
		area.w - numbers - pad, atom_widget_color(canvas,
			components_flag(component, "changed") ? "accent" : "muted"));
}

static void components_text(atom_widget *parent, const char *text, const char *style)
{
	atom_widget *label = atom_label_add(parent, text);
	atom_label_wrap_set(label, true);
	atom_align(label, ATOM_FILL, ATOM_START);
	if (style)
		atom_style(label, style);
}

/* The notes, newest first, under the version that each came with. */
static void components_notes(atom_widget *page, tam_jtree *component, bool is_tamlinux,
	bool newest_only)
{
	tam_jtree *notes = tam_jtree_object_get(component, "notes");
	const size_t count = tam_jtree_is_type(notes, TAM_JTREE_ARRAY) ?
		tam_jtree_array_length(notes) : 0;
	const char *before = "";
	for (size_t i = 0; i < count; i++) {
		tam_jtree *note = tam_jtree_array_get_idx(notes, i);
		const char *release = tam_jtree_str(note, "release", ""), *number = tam_jtree_str(note, "version", "");
		if (strcmp(before, release) != 0) {
			if (newest_only && i)
				return;
			g_autofree char *heading = is_tamlinux ?
				g_strdup(release) :
				(*number && !newest_only ?
					g_strdup_printf("%s, in Tamlinux %s", number, release) :
					g_strdup_printf("Tamlinux %s", release));
			components_text(page, heading, newest_only ? "small" : NULL);
			before = release;
		}
		components_text(page, tam_jtree_str(note, "text", ""), NULL);
	}
	if (!count)
		components_text(page, "No notes since Tamlinux 0.8.10.", NULL);
}

static void components_about(atom_widget *page, tam_jtree *component)
{
	if (strcmp(tam_jtree_str(component, "name", ""), "Tamlinux") != 0) {
		components_text(page, tam_jtree_str(component, "about", ""), "small");
		return;
	}
	/* The system beneath is part of the answer to "what am I running". */
	struct utsname kernel;
	g_autofree char *system = g_get_os_info(G_OS_INFO_KEY_NAME);
	const bool known = uname(&kernel) == 0;
	if (known)
		kernel.release[strcspn(kernel.release, "-")] = '\0';
	g_autofree char *text = g_strdup_printf("On %s with Linux %s. A version on the left "
		"in color changed in Tamlinux %s.", system ? system : "this computer",
		known ? kernel.release : "", tam_jtree_str(component, "version", ""));
	components_text(page, text, "small");
}

static void components_show(size_t index)
{
	if (!ui.side || ui.shown == index || index >= ui.count)
		return;
	const size_t before = ui.shown;
	ui.shown = index;
	if (before < ui.count)
		atom_canvas_redraw(ui.item[before]);
	atom_canvas_redraw(ui.item[index]);
	atom_focus(ui.item[index]);
	atom_del(ui.section);
	atom_widget *scroll = atom_scroller_add(ui.side);
	ui.section = scroll;
	atom_widget *page = scroll ? atom_box_add(scroll, ATOM_VERTICAL) : NULL;
	if (!page) {
		ui.close();
		return;
	}
	atom_expand(scroll, 1, 1);
	atom_scroller_keyboard_set(scroll, true);
	atom_box_padding_set(page, 6);
	atom_box_spacing_set(page, 8);
	atom_align(page, ATOM_FILL, ATOM_START);
	if (!components_is_more(index)) {
		tam_jtree *component = component_at(index);
		const char *name = tam_jtree_str(component, "name", "");
		g_autofree char *title = g_strdup_printf("%s %s", name,
			tam_jtree_str(component, "version", ""));
		components_text(page, title, "title");
		components_about(page, component);
		atom_separator_add(page);
		components_notes(page, component, strcmp(name, "Tamlinux") == 0, false);
		return;
	}
	components_text(page, "More programs", "title");
	const size_t count = tam_jtree_array_length(tam_jtree_object_get(ui.file, "components"));
	for (size_t i = index; i < count; i++) {
		tam_jtree *component = component_at(i);
		g_autofree char *title = g_strdup_printf("%s %s", tam_jtree_str(component, "name", ""),
			tam_jtree_str(component, "version", ""));
		atom_separator_add(page);
		components_text(page, title, components_flag(component, "changed") ? "accent" : NULL);
		components_notes(page, component, false, true);
	}
}

static void components_hover(atom_widget *window, atom_widget *hover, void *data)
{
	(void)window;
	(void)data;
	for (size_t i = 0; hover && i < ui.count; i++)
		if (hover == ui.item[i])
			components_show(i);
}

static bool components_input(atom_widget *canvas, const struct atom_canvas_input *in, void *data)
{
	(void)canvas;
	const size_t index = GPOINTER_TO_UINT(data);
	if (in->type == ATOM_CANVAS_PRESS) {
		components_show(index);
		return true;
	}
	if (in->type != ATOM_CANVAS_KEY ||
	    (in->key != ATOM_KEY_UP && in->key != ATOM_KEY_DOWN))
		return false;
	if (in->key == ATOM_KEY_DOWN)
		components_show(index + 1);
	else if (index)
		components_show(index - 1);
	return true;
}

static tam_jtree *read_components_file(const char *path, const char *installed, bool any_version)
{
	tam_jtree *file = path ?
		tam_jtree_read_file(path, FILE_LIMIT, TAM_JTREE_OBJECT, NULL) : NULL;
	tam_jtree *components = tam_jtree_object_get(file, "components");
	/* The file of another version would name the wrong numbers. */
	if (tam_jtree_is_type(components, TAM_JTREE_ARRAY) &&
	    tam_jtree_array_length(components) &&
	    (any_version || !strcmp(tam_jtree_str(file, "version", ""), installed)))
		return file;
	tam_jtree_put(file);
	return NULL;
}

static tam_jtree *load_components(const char *installed)
{
	const char *named = getenv("TAM_DOCK_COMPONENTS");
	if (named && *named)
		return read_components_file(named, installed, true);
	static const char *const system_paths[] = {
		"/usr/share/tamlinux/components.json",
		"/usr/lib/tamlinux/current/share/tamlinux/components.json",
	};
	DOCK_OWNED(char) *path = dock_share_file("components.json");
	tam_jtree *file = read_components_file(path, installed, false);
	if (file)
		return file;
	for (size_t i = 0; i < G_N_ELEMENTS(system_paths); i++) {
		if (path && !strcmp(path, system_paths[i]))
			continue;
		file = read_components_file(system_paths[i], installed, false);
		if (file)
			return file;
	}
	return NULL;
}

bool components_panel(atom_widget *page, atom_widget *window, const char *installed,
	int height, void (*close)(void))
{
	tam_jtree *file = load_components(installed);
	if (!file)
		return false;
	atom_widget *row = atom_box_add(page, ATOM_HORIZONTAL);
	if (!row || atom_on(row, ATOM_DESTROY, components_gone, NULL) != 0) {
		atom_del(row);
		tam_jtree_put(file);
		return false;
	}
	ui.file = file;
	ui.body = row;
	ui.close = close;
	atom_expand(row, 1, 1);
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	/* One size, so that pointing down the rail never moves it. */
	atom_min_size(row, COMPONENTS_RAIL + COMPONENTS_NOTES, height);
	atom_widget *rail = atom_box_add(row, ATOM_VERTICAL);
	atom_box_padding_set(rail, 0);
	atom_box_spacing_set(rail, 2);
	atom_min_size(rail, COMPONENTS_RAIL, 0);
	const size_t count = tam_jtree_array_length(tam_jtree_object_get(file, "components"));
	for (size_t i = 0; i < count && i < MOST; i++) {
		const bool more = components_flag(component_at(i), "more");
		if (i == 1 || more)
			atom_separator_add(rail);
		atom_widget *item = atom_canvas_add(rail, components_draw, GUINT_TO_POINTER(i));
		if (!item) {
			close();
			return true;
		}
		atom_min_size(item, COMPONENTS_RAIL, ROW);
		atom_canvas_input_set(item, components_input, GUINT_TO_POINTER(i));
		atom_canvas_cursor_set(item, ATOM_CANVAS_CURSOR_POINTER);
		ui.item[ui.count++] = item;
		ui.more = more;
		if (more)
			break;
	}
	atom_separator_add(row);
	ui.side = atom_box_add(row, ATOM_VERTICAL);
	atom_box_padding_set(ui.side, 0);
	atom_expand(ui.side, 1, 1);
	ui.shown = ui.count;
	atom_win_widget_hover_set(window, components_hover, NULL);
	components_show(0);
	return true;
}

void components_panel_point(size_t index, char *text, size_t size)
{
	*text = '\0';
	components_show(index);
	tam_jtree *component = component_at(ui.shown);
	if (ui.body && components_is_more(ui.shown))
		g_strlcpy(text, "More programs", size);
	else if (ui.body)
		snprintf(text, size, "%s %s", tam_jtree_str(component, "name", ""),
			tam_jtree_str(component, "version", ""));
}
