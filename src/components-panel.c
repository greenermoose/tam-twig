/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the version item opens: a top Find bar with a close button, a left rail
 * divided into Tamlinux, Core Programs, and More Programs (sorted
 * alphabetically, with collapsible headings), and beside it the description and
 * release notes of the pointed-at program. Grow writes components.json beside
 * version-notes.txt when it installs. */
#define _POSIX_C_SOURCE 200809L
#include "components-panel.h"

#include "dock-data.h"
#include "dock-util.h"

#include <ctype.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>

enum { ROW = 32, HEADING_ROW = 28, FILE_LIMIT = 262144 };

enum component_section {
	SEC_TAMLINUX = 0,
	SEC_CORE = 1,
	SEC_MORE = 2,
};

struct component_entry {
	tam_jtree *component;
	atom_widget *widget;
	enum component_section section;
	bool matched;
	bool visible;
};

static const struct {
	const char *name;
	const char *about;
} fallback_about[] = {
	{ "tam-clam", "The Tamlinux command shell." },
	{ "tam-clif", "Terminal e-mail client." },
	{ "tam-dump", "Binary, ELF, and core dump inspector." },
	{ "tam-edit", "Terminal text editor." },
	{ "tam-file", "Terminal file manager." },
	{ "tam-glot", "Converts DOCX, PDF, PPT, and PPTX documents." },
	{ "tam-grid", "Terminal spreadsheet and tabular data tool." },
	{ "tam-hide", "Screen locker and workstation privacy." },
	{ "tam-keys", "Graphical keybinding explorer and macro manager." },
	{ "tam-knox", "Terminal multi-repository Git workbench and file viewer." },
	{ "tam-math", "Calculator with simple, scientific, and programmer modes." },
	{ "tam-moon", "JIT compiler and runtime for Lua 5.5." },
	{ "tam-ring", "Authorization and credential hub." },
	{ "tam-taos", "Graphical PDF viewer and editor." },
	{ "tam-view", "Terminal text and document viewer." },
};

static struct {
	void (*close)(void);
	tam_jtree *file;
	atom_widget *window, *body, *find, *rail_scroll, *rail, *side, *section;
	atom_widget *core_sep, *core_heading, *more_sep, *more_heading, *empty;
	struct component_entry *entries;
	size_t count, shown;
	bool core_open, more_open;
	bool has_core, has_more;
	bool core_hdr_vis, more_hdr_vis;
} ui;

static bool components_flag(tam_jtree *component, const char *key)
{
	return tam_jtree_get_boolean(tam_jtree_object_get(component, key));
}

static const char *components_about_text(tam_jtree *component)
{
	const char *about = tam_jtree_str(component, "about", "");
	if (*about)
		return about;
	const char *name = tam_jtree_str(component, "name", "");
	for (size_t i = 0; i < G_N_ELEMENTS(fallback_about); i++)
		if (strcmp(name, fallback_about[i].name) == 0)
			return fallback_about[i].about;
	return "";
}

static bool contains_icase(const char *haystack, const char *needle)
{
	if (!needle || !*needle)
		return true;
	if (!haystack || !*haystack)
		return false;
	const size_t nlen = strlen(needle);
	for (const char *p = haystack; *p; p++) {
		size_t i = 0;
		while (i < nlen && p[i] &&
		       g_ascii_tolower(p[i]) == g_ascii_tolower(needle[i]))
			i++;
		if (i == nlen)
			return true;
	}
	return false;
}

static int compare_entries(const void *a, const void *b)
{
	const struct component_entry *ea = a, *eb = b;
	if (ea->section != eb->section)
		return (int)ea->section - (int)eb->section;
	return g_ascii_strcasecmp(tam_jtree_str(ea->component, "name", ""),
		tam_jtree_str(eb->component, "name", ""));
}

static void components_gone(atom_widget *body, void *data)
{
	(void)data;
	if (ui.body != body)
		return;
	if (ui.window)
		atom_win_key_filter_set(ui.window, NULL, NULL);
	g_free(ui.entries);
	tam_jtree_put(ui.file);
	memset(&ui, 0, sizeof(ui));
}

static bool components_filtering(void)
{
	if (!ui.find)
		return false;
	const char *raw = atom_entry_text_get(ui.find);
	if (!raw)
		return false;
	while (*raw && isspace((unsigned char)*raw))
		raw++;
	return *raw != '\0';
}

static void components_draw(atom_widget *canvas, struct atom_surface *s, struct atom_rect area,
	void *data)
{
	const size_t index = GPOINTER_TO_UINT(data);
	if (index >= ui.count)
		return;
	const int radius = atom_widget_px(canvas, 4), pad = atom_widget_px(canvas, 10);
	if (ui.shown == index) {
		atom_draw_rrect(s, area, radius, atom_widget_color(canvas, "raised"));
		atom_draw_rrect_border(s, area, radius, MAX(1, atom_widget_px(canvas, 1)),
			atom_widget_color(canvas, "focus"));
	}
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, 14);
	if (!font)
		return;
	tam_jtree *component = ui.entries[index].component;
	const char *name = tam_jtree_str(component, "name", "");
	const char *number = tam_jtree_str(component, "version", "");
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	const int numbers = atom_widget_px(canvas, 142);
	atom_text_draw_fit(s, font, area.x + pad, y, name, strlen(name),
		numbers - pad, atom_widget_color(canvas, "fg"));
	atom_text_draw_fit(s, font, area.x + numbers, y, number, strlen(number),
		area.w - numbers - pad, atom_widget_color(canvas,
			components_flag(component, "changed") ? "accent" : "muted"));
}

static void components_draw_heading(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	const enum component_section sec = (enum component_section)GPOINTER_TO_INT(data);
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, 13);
	if (!font)
		return;
	const bool filtering = components_filtering();
	const bool open = filtering || (sec == SEC_CORE ? ui.core_open : ui.more_open);
	const char *title = sec == SEC_CORE ? "Core Programs" : "More Programs";
	g_autofree char *text = g_strdup_printf("%s %s", open ? "▾" : "▸", title);
	const int pad = atom_widget_px(canvas, 10);
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	atom_text_draw_fit(s, font, area.x + pad, y, text, strlen(text),
		area.w - pad * 2, atom_widget_color(canvas, "muted"));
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
static void components_notes(atom_widget *page, tam_jtree *component, bool is_tamlinux)
{
	tam_jtree *notes = tam_jtree_object_get(component, "notes");
	const size_t count = tam_jtree_is_type(notes, TAM_JTREE_ARRAY) ?
		tam_jtree_array_length(notes) : 0;
	const char *before = "";
	for (size_t i = 0; i < count; i++) {
		tam_jtree *note = tam_jtree_array_get_idx(notes, i);
		const char *release = tam_jtree_str(note, "release", "");
		const char *number = tam_jtree_str(note, "version", "");
		if (strcmp(before, release) != 0) {
			g_autofree char *heading = is_tamlinux ?
				g_strdup(release) :
				(*number ?
					g_strdup_printf("%s, in Tamlinux %s", number, release) :
					g_strdup_printf("Tamlinux %s", release));
			components_text(page, heading, NULL);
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
		const char *about = components_about_text(component);
		if (*about)
			components_text(page, about, "small");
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
	if (before < ui.count && ui.entries[before].widget)
		atom_canvas_redraw(ui.entries[before].widget);
	if (ui.entries[index].widget)
		atom_canvas_redraw(ui.entries[index].widget);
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
	tam_jtree *component = ui.entries[index].component;
	const char *name = tam_jtree_str(component, "name", "");
	g_autofree char *title = g_strdup_printf("%s %s", name,
		tam_jtree_str(component, "version", ""));
	components_text(page, title, "title");
	components_about(page, component);
	atom_separator_add(page);
	components_notes(page, component, strcmp(name, "Tamlinux") == 0);
}

static void components_scroll_to(size_t index)
{
	if (!ui.rail_scroll || index >= ui.count || !ui.entries[index].visible)
		return;
	int y = 0;
	const int row_h = ROW + 2;
	const int head_h = HEADING_ROW + 2;
	const int sep_h = 9;
	bool saw_tamlinux = false, saw_core_hdr = false, saw_more_hdr = false;
	for (size_t i = 0; i < ui.count; i++) {
		const struct component_entry *e = &ui.entries[i];
		if (e->section == SEC_CORE && !saw_core_hdr) {
			saw_core_hdr = true;
			if (ui.core_hdr_vis) {
				if (saw_tamlinux)
					y += sep_h;
				y += head_h;
			}
		} else if (e->section == SEC_MORE && !saw_more_hdr) {
			saw_more_hdr = true;
			if (ui.more_hdr_vis) {
				if (saw_tamlinux || ui.core_hdr_vis)
					y += sep_h;
				y += head_h;
			}
		}
		if (i == index) {
			atom_scroller_region_show(ui.rail_scroll, 0, y, COMPONENTS_RAIL, ROW);
			return;
		}
		if (e->visible) {
			if (e->section == SEC_TAMLINUX)
				saw_tamlinux = true;
			y += row_h;
		}
	}
}

static void components_sync_visibility(void)
{
	if (!ui.body)
		return;
	g_autofree char *query = g_strdup(ui.find ? atom_entry_text_get(ui.find) : "");
	g_strstrip(query);
	const bool filtering = *query != '\0';

	size_t tam_matches = 0, core_matches = 0, more_matches = 0, total_matches = 0;
	size_t first_visible = ui.count;
	for (size_t i = 0; i < ui.count; i++) {
		struct component_entry *e = &ui.entries[i];
		const char *name = tam_jtree_str(e->component, "name", "");
		const char *about = components_about_text(e->component);
		e->matched = !filtering || contains_icase(name, query) ||
			contains_icase(about, query);
		if (e->matched) {
			total_matches++;
			if (e->section == SEC_TAMLINUX)
				tam_matches++;
			else if (e->section == SEC_CORE)
				core_matches++;
			else
				more_matches++;
		}
		if (e->section == SEC_TAMLINUX)
			e->visible = e->matched;
		else if (e->section == SEC_CORE)
			e->visible = e->matched && (filtering || ui.core_open);
		else
			e->visible = e->matched && (filtering || ui.more_open);
		if (e->widget)
			atom_visible_set(e->widget, e->visible);
		if (e->visible && first_visible == ui.count)
			first_visible = i;
	}

	const bool show_core_hdr = ui.has_core && (!filtering || core_matches > 0);
	const bool show_more_hdr = ui.has_more && (!filtering || more_matches > 0);
	ui.core_hdr_vis = show_core_hdr;
	ui.more_hdr_vis = show_more_hdr;
	if (ui.core_sep)
		atom_visible_set(ui.core_sep, show_core_hdr && tam_matches > 0);
	if (ui.core_heading) {
		atom_visible_set(ui.core_heading, show_core_hdr);
		atom_canvas_redraw(ui.core_heading);
	}
	if (ui.more_sep)
		atom_visible_set(ui.more_sep, show_more_hdr && (tam_matches > 0 || show_core_hdr));
	if (ui.more_heading) {
		atom_visible_set(ui.more_heading, show_more_hdr);
		atom_canvas_redraw(ui.more_heading);
	}
	if (ui.empty)
		atom_visible_set(ui.empty, total_matches == 0);

	if (filtering && first_visible < ui.count &&
	    (ui.shown >= ui.count || !ui.entries[ui.shown].visible))
		components_show(first_visible);
}

static void components_filter_changed(atom_widget *entry, void *data)
{
	(void)entry;
	(void)data;
	components_sync_visibility();
}

static void components_close_clicked(atom_widget *button, void *data)
{
	(void)button;
	(void)data;
	if (ui.close)
		ui.close();
}

static bool components_move(int dir)
{
	if (!ui.count)
		return false;
	if (dir > 0) {
		for (size_t i = (ui.shown < ui.count ? ui.shown + 1 : 0); i < ui.count; i++) {
			if (ui.entries[i].visible) {
				components_show(i);
				components_scroll_to(i);
				return true;
			}
		}
	} else if (ui.shown < ui.count) {
		for (size_t i = ui.shown; i > 0; i--) {
			if (ui.entries[i - 1].visible) {
				components_show(i - 1);
				components_scroll_to(i - 1);
				return true;
			}
		}
	}
	return false;
}

static bool components_key(atom_widget *window, uint32_t code, unsigned mods,
	const char *keysym, bool pressed, void *data)
{
	(void)window;
	(void)keysym;
	(void)data;
	if (!pressed || mods != 0)
		return false;
	if (code == ATOM_KEY_ESC) {
		const char *text = ui.find ? atom_entry_text_get(ui.find) : "";
		if (text && *text) {
			atom_entry_text_set(ui.find, "");
			return true;
		}
		if (ui.close)
			ui.close();
		return true;
	}
	if (code == ATOM_KEY_DOWN)
		return components_move(1);
	if (code == ATOM_KEY_UP)
		return components_move(-1);
	return false;
}

static void components_hover(atom_widget *window, atom_widget *hover, void *data)
{
	(void)window;
	(void)data;
	for (size_t i = 0; hover && i < ui.count; i++)
		if (hover == ui.entries[i].widget && ui.entries[i].visible) {
			components_show(i);
			return;
		}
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
	components_move(in->key == ATOM_KEY_DOWN ? 1 : -1);
	return true;
}

static bool components_heading_input(atom_widget *canvas, const struct atom_canvas_input *in,
	void *data)
{
	(void)canvas;
	if (in->type != ATOM_CANVAS_PRESS)
		return false;
	if (components_filtering())
		return true;
	const enum component_section sec = (enum component_section)GPOINTER_TO_INT(data);
	if (sec == SEC_CORE)
		ui.core_open = !ui.core_open;
	else if (sec == SEC_MORE)
		ui.more_open = !ui.more_open;
	components_sync_visibility();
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
	int height, void (*close)(void), atom_cb back_cb, void *back_data)
{
	tam_jtree *file = load_components(installed);
	if (!file)
		return false;
	tam_jtree *components = tam_jtree_object_get(file, "components");
	const size_t count = tam_jtree_array_length(components);
	struct component_entry *entries = g_new0(struct component_entry, count);

	atom_widget *root = atom_box_add(page, ATOM_VERTICAL);
	if (!root || atom_on(root, ATOM_DESTROY, components_gone, NULL) != 0) {
		atom_del(root);
		g_free(entries);
		tam_jtree_put(file);
		return false;
	}
	ui.file = file;
	ui.window = window;
	ui.body = root;
	ui.close = close;
	ui.entries = entries;
	ui.count = count;
	ui.core_open = true;
	ui.more_open = false;

	for (size_t i = 0; i < count; i++) {
		tam_jtree *c = tam_jtree_array_get_idx(components, i);
		const char *name = tam_jtree_str(c, "name", "");
		entries[i].component = c;
		if (strcmp(name, "Tamlinux") == 0)
			entries[i].section = SEC_TAMLINUX;
		else if (components_flag(c, "more")) {
			entries[i].section = SEC_MORE;
			ui.has_more = true;
		} else {
			entries[i].section = SEC_CORE;
			ui.has_core = true;
		}
	}
	qsort(entries, count, sizeof(*entries), compare_entries);

	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 0);
	atom_box_spacing_set(root, 8);
	/* One size, so that pointing down the rail or toggling sections never moves it. */
	atom_min_size(root, COMPONENTS_RAIL + COMPONENTS_NOTES, height);

	/* Top bar spanning the panel: optional Back to System, Find box, and shared close X. */
	atom_widget *top = atom_panel_header_add(root, components_close_clicked, NULL);
	if (!top) {
		close();
		return true;
	}
	atom_box_spacing_set(top, 8);
	if (back_cb && !dock_button_add(top, "Back to System", back_cb, back_data)) {
		close();
		return true;
	}
	ui.find = atom_entry_add(top);
	if (!ui.find ||
	    atom_on(ui.find, ATOM_CHANGED, components_filter_changed, NULL) != 0) {
		close();
		return true;
	}
	atom_style(ui.find, "search");
	atom_entry_placeholder_set(ui.find, "Find a program");
	atom_expand(ui.find, 1, 0);

	atom_widget *row = atom_box_add(root, ATOM_HORIZONTAL);
	if (!row) {
		close();
		return true;
	}
	atom_expand(row, 1, 1);
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);

	ui.rail_scroll = atom_scroller_add(row);
	ui.rail = ui.rail_scroll ? atom_box_add(ui.rail_scroll, ATOM_VERTICAL) : NULL;
	if (!ui.rail) {
		close();
		return true;
	}
	atom_scroller_policy_set(ui.rail_scroll, ATOM_SCROLL_OFF, ATOM_SCROLL_AUTO);
	atom_min_size(ui.rail_scroll, COMPONENTS_RAIL, 0);
	atom_expand(ui.rail_scroll, 0, 1);
	atom_box_padding_set(ui.rail, 0);
	atom_box_spacing_set(ui.rail, 2);
	atom_align(ui.rail, ATOM_FILL, ATOM_START);

	bool added_core_hdr = false, added_more_hdr = false;
	for (size_t i = 0; i < count; i++) {
		if (entries[i].section == SEC_CORE && !added_core_hdr) {
			added_core_hdr = true;
			ui.core_sep = atom_separator_add(ui.rail);
			ui.core_heading = atom_canvas_add(ui.rail, components_draw_heading,
				GINT_TO_POINTER(SEC_CORE));
			if (!ui.core_heading) {
				close();
				return true;
			}
			atom_min_size(ui.core_heading, 0, HEADING_ROW);
			atom_align(ui.core_heading, ATOM_FILL, ATOM_START);
			atom_canvas_input_set(ui.core_heading, components_heading_input,
				GINT_TO_POINTER(SEC_CORE));
			atom_canvas_cursor_set(ui.core_heading, ATOM_CANVAS_CURSOR_POINTER);
		} else if (entries[i].section == SEC_MORE && !added_more_hdr) {
			added_more_hdr = true;
			ui.more_sep = atom_separator_add(ui.rail);
			ui.more_heading = atom_canvas_add(ui.rail, components_draw_heading,
				GINT_TO_POINTER(SEC_MORE));
			if (!ui.more_heading) {
				close();
				return true;
			}
			atom_min_size(ui.more_heading, 0, HEADING_ROW);
			atom_align(ui.more_heading, ATOM_FILL, ATOM_START);
			atom_canvas_input_set(ui.more_heading, components_heading_input,
				GINT_TO_POINTER(SEC_MORE));
			atom_canvas_cursor_set(ui.more_heading, ATOM_CANVAS_CURSOR_POINTER);
		}

		atom_widget *item = atom_canvas_add(ui.rail, components_draw, GUINT_TO_POINTER(i));
		if (!item) {
			close();
			return true;
		}
		atom_min_size(item, 0, ROW);
		atom_align(item, ATOM_FILL, ATOM_START);
		atom_canvas_input_set(item, components_input, GUINT_TO_POINTER(i));
		atom_canvas_cursor_set(item, ATOM_CANVAS_CURSOR_POINTER);
		entries[i].widget = item;
	}

	ui.empty = atom_label_add(ui.rail, "No matching programs.");
	if (ui.empty) {
		atom_style(ui.empty, "muted");
		atom_visible_set(ui.empty, false);
	}

	atom_separator_add(row);
	ui.side = atom_box_add(row, ATOM_VERTICAL);
	atom_box_padding_set(ui.side, 0);
	atom_expand(ui.side, 1, 1);
	ui.shown = ui.count;

	components_sync_visibility();
	atom_win_widget_hover_set(window, components_hover, NULL);
	atom_win_key_filter_set(window, components_key, NULL);
	components_show(0);
	atom_focus(ui.find);
	return true;
}

void components_panel_point(size_t index, char *text, size_t size)
{
	*text = '\0';
	if (!ui.body || index >= ui.count)
		return;
	components_show(index);
	tam_jtree *component = ui.entries[ui.shown].component;
	snprintf(text, size, "%s %s", tam_jtree_str(component, "name", ""),
		tam_jtree_str(component, "version", ""));
}
