/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the version item opens: a top Find bar with a close button, a left rail
 * divided into Tamlinux, User Guide, System Software, and Applications (sorted
 * alphabetically, with collapsible headings), and beside it the description and
 * release notes or Guide pages of the selected program. Grow writes components.json beside
 * version-notes.txt when it installs. */
#define _POSIX_C_SOURCE 200809L
#include "components-panel.h"

#include "dock-data.h"
#include "dock-util.h"

#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <tam.h>
#include <tam_proc.h>

enum { ROW = 32, HEADING_ROW = 28, FILE_LIMIT = 262144 };

enum component_section {
	SEC_TAMLINUX = 0,
	SEC_SYSTEM = 1,
	SEC_APPS = 2,
};

struct component_entry {
	tam_jtree *component;
	atom_widget *widget;
	enum component_section section;
	bool visible;
};

static const struct {
	const char *name;
	const char *about;
} fallback_about[] = {
    {"tam-clam", "The Tamlinux command shell."},
    {"tam-clif", "Terminal e-mail client."},
    {"tam-dump", "Binary, ELF, and core dump inspector."},
    {"tam-edit", "Terminal text editor."},
    {"tam-file", "Terminal file manager."},
    {"tam-glot", "Converts DOCX, PDF, PPT, and PPTX documents."},
    {"tam-grid", "Terminal spreadsheet and tabular data tool."},
    {"tam-hide", "Screen locker and workstation privacy."},
    {"tam-keys", "Graphical keybinding explorer and macro manager."},
    {"tam-knox", "Terminal multi-repository Git workbench and file viewer."},
    {"tam-lets", "The dock's applets, such as weather, tides and agents."},
    {"tam-math", "Calculator with simple, scientific, and programmer modes."},
    {"tam-moon", "JIT compiler and runtime for Lua 5.5."},
    {"tam-ring", "Authorization and credential hub."},
    {"tam-taos", "Graphical PDF viewer and editor."},
    {"tam-view", "Terminal text and document viewer."},
};

static struct {
	void (*close)(void);
	tam_jtree *file;
	atom_widget *window, *body, *find, *rail_scroll, *rail, *side, *section;
	atom_widget *system_sep, *system_heading, *apps_sep, *apps_heading;
	struct component_entry *entries;
	size_t count, shown;
	bool system_open, apps_open, reading;
	bool has_system, has_apps;

} ui;

static bool components_flag(tam_jtree *component, const char *key)
{
	return tam_jtree_get_boolean(tam_jtree_object_get(component, key));
}

/* The delivery calls the independently versioned Guide "tam knowledge". */
static const char *component_name(tam_jtree *component)
{
	const char *name = tam_jtree_str(component, "name", "");
	return !strcmp(name, "tam knowledge") ? "User Guide" : name;
}

static const char *components_about_text(tam_jtree *component)
{
	const char *about = tam_jtree_str(component, "about", "");
	const char *name = component_name(component);
	/* Older deliveries describe the whole desktop here. */
	if (!strcmp(name, "tam-pane") &&
	    (!*about || !strcmp(about, "The desktop: windows, workspaces, displays and keys.")))
		return "A tiling Wayland compositor that manages windows, workspaces, displays and "
		       "keyboard shortcuts.";
	if (*about)
		return about;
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
		while (i < nlen && p[i] && g_ascii_tolower(p[i]) == g_ascii_tolower(needle[i]))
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
	return g_ascii_strcasecmp(component_name(ea->component), component_name(eb->component));
}

static struct {
	atom_widget *home, *status, *results, *links[6], **programs, *toggle, *header;
	char *pages[6];
	size_t hits, first;
	int hover, delay;
	bool searching;
	int split, pressed;
	tam_exec_proc_t *job;
} guide;

static void clear_guide(void);

static void components_gone(atom_widget *body, void *data)
{
	(void)data;
	if (ui.body != body)
		return;
	if (ui.window)
		atom_win_key_filter_set(ui.window, NULL, NULL);
	clear_guide();
	g_free(ui.entries);
	tam_jtree_put(ui.file);
	memset(&ui, 0, sizeof(ui));
}

static void components_draw(
    atom_widget *canvas, struct atom_surface *s, struct atom_rect area, void *data)
{
	const size_t index = GPOINTER_TO_UINT(data);
	if (index >= ui.count)
		return;
	const int radius = atom_widget_px(canvas, 4), pad = atom_widget_px(canvas, 10);
	if (ui.shown == index && !guide.searching) {
		atom_draw_rrect(s, area, radius, atom_widget_color(canvas, "raised"));
		atom_draw_rrect_border(s, area, radius, MAX(1, atom_widget_px(canvas, 1)),
		    atom_widget_color(canvas, "focus"));
	}
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, 14);
	if (!font)
		return;
	tam_jtree *component = ui.entries[index].component;
	const char *name = component_name(component);
	const char *number = tam_jtree_str(component, "version", "");
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	const int numbers = atom_widget_px(canvas, 142);
	atom_text_draw_fit(s, font, area.x + pad, y, name, strlen(name), numbers - pad,
	    atom_widget_color(canvas, "fg"));
	atom_text_draw_fit(s, font, area.x + numbers, y, number, strlen(number),
	    area.w - numbers - pad,
	    atom_widget_color(canvas, components_flag(component, "changed") ? "accent" : "muted"));
}

static void components_draw_heading(
    atom_widget *canvas, struct atom_surface *s, struct atom_rect area, void *data)
{
	const enum component_section sec = (enum component_section)GPOINTER_TO_INT(data);
	struct atom_font *font = atom_widget_font(canvas, ATOM_FONT_SANS, 13);
	if (!font)
		return;
	const bool open = (sec == SEC_SYSTEM ? ui.system_open : ui.apps_open);
	const char *title = sec == SEC_SYSTEM ? "System Software" : "Applications";
	g_autofree char *text = g_strdup_printf("%s %s", open ? "▾" : "▸", title);
	const int pad = atom_widget_px(canvas, 10);
	const int y = area.y + (area.h - font->line_h) / 2 + font->ascent;
	atom_text_draw_fit(s, font, area.x + pad, y, text, strlen(text), area.w - pad * 2,
	    atom_widget_color(canvas, "muted"));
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
	const size_t count =
	    tam_jtree_is_type(notes, TAM_JTREE_ARRAY) ? tam_jtree_array_length(notes) : 0;
	const char *before = "";
	for (size_t i = 0; i < count; i++) {
		tam_jtree *note = tam_jtree_array_get_idx(notes, i);
		const char *release = tam_jtree_str(note, "release", "");
		const char *number = tam_jtree_str(note, "version", "");
		if (strcmp(before, release) != 0) {
			g_autofree char *heading =
			    is_tamlinux
				? g_strdup(release)
				: (*number ? g_strdup_printf("%s, in Tamlinux %s", number, release)
					   : g_strdup_printf("Tamlinux %s", release));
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
	if (strcmp(component_name(component), "Tamlinux") != 0) {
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
						"in color changed in Tamlinux %s.",
	    system ? system : "this computer", known ? kernel.release : "",
	    tam_jtree_str(component, "version", ""));
	components_text(page, text, "small");
}

static void components_show(size_t index);
static void components_scroll_to(size_t index);
static void components_sync_visibility(void);
static void stop_search(void)
{
	if (guide.delay)
		atom_loop_timer_cancel(atom_main_loop(), guide.delay);
	guide.delay = 0;
	if (guide.job)
		tam_exec_finish(guide.job);
	guide.job = NULL;
}
static void stop_hover(void)
{
	if (guide.hover)
		atom_loop_timer_cancel(atom_main_loop(), guide.hover);
	guide.hover = 0;
}
static void open_page(atom_widget *button, void *data)
{
	(void)button;
	const char *page = data;
	const char *argv[] = {"tam", "show", "--gui", page, NULL};
	if (tam_spawn_detached(argv) == 0)
		ui.close();
	else
		components_text(guide.header, "Could not open the Guide.", "small");
}
static atom_widget *link_to(atom_widget *p, const char *label, const char *page)
{
	atom_widget *w = dock_button_add(p, label, open_page, (void *)page);
	atom_align(w, ATOM_FILL, ATOM_START);
	return w;
}

static const struct {
	const char *name, *label, *topic;
} topics[] = {
    {"Tamlinux", "Desktop basics", "desktop-basics"},
    {"tam-pane", "Organizing windows and screens", "workspaces"},
    {"tam-pane", "How tam-pane works", "tam-pane"},
    {"tam-twig", "The dock", "bar"},
    {"tam-lets", "The dock", "bar"},
    {"tam-last", "The Tamlinux terminal", "tam-last"},
    {"tam", "How the tam command works", "tam"},
    {"tam-file", "Files and folders", "filesystem"},
    {"tam-stem", "Everyday desktop tasks", "use"},
    {"tam-clam", "What is a shell?", "shell"},
    {"libtam", "Object files and libraries", "object-files"},
    {"tam-atom", "The Tamlinux toolkit", "tam-atom"},
    {"tam-balm", "Text terminals and TTYs", "glossary-tty"},
    {"tam-clif", "From first message to reliable delivery", "email"},
    {"tam-dump", "The ELF file format", "glossary-elf"},
    {"tam-edit", "Opening and editing text files", "text-editor-app"},
    {"tam-glot", "The PDF format", "glossary-pdf"},
    {"tam-grid", "Files and applications", "files-and-apps"},
    {"tam-hide", "Locking the screen and keeping it awake", "lock-and-idle"},
    {"tam-keys", "Keyboard actions", "keyboard-actions"},
    {"tam-knox", "Git", "glossary-git"},
    {"tam-math", "Math libraries on Linux", "math-libraries"},
    {"tam-moon", "Lua in Tamlinux", "lua-surface"},
    {"tam-ring", "Administrative privileges", "hardware-security"},
    {"tam-taos", "The PDF format", "glossary-pdf"},
    {"tam-view", "Files and applications", "files-and-apps"},
};
static bool related(atom_widget *page, const char *name)
{
	bool found = false;
	for (size_t i = 0; i < G_N_ELEMENTS(topics); i++) {
		if (strcmp(name, topics[i].name))
			continue;
		link_to(page, topics[i].label, topics[i].topic);
		found = true;
	}
	return found;
}
static void search_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	tam_exec_finish(guide.job);
	guide.job = NULL;
	tam_jtree *rows =
	    res && !res->exit_code && !res->truncated
		? tam_jtree_parse_strict(res->stdout_buf, res->stdout_len, TAM_JTREE_ARRAY)
		: NULL;
	size_t n = rows ? tam_jtree_array_length(rows) : 0;
	atom_label_text_set(guide.status, n ? "User Guide"
					  : res && res->exit_code == 1
					      ? "No matching pages. Try a shorter word."
					      : "Guide search unavailable.");

	guide.results = atom_box_add(guide.home, ATOM_VERTICAL);
	atom_box_spacing_set(guide.results, 8);
	atom_align(guide.results, ATOM_FILL, ATOM_START);
	for (size_t i = 0; i < MIN(n, G_N_ELEMENTS(guide.pages)); i++) {
		tam_jtree *r = tam_jtree_array_get_idx(rows, i);
		guide.pages[i] = g_strdup(tam_jtree_str(r, "page", ""));
		const char *title = tam_jtree_str(r, "title", "Guide page");
		g_autofree char *short_title =
		    g_utf8_strlen(title, -1) > 46
			? g_strdup_printf(
			      "%.*s…", (int)(g_utf8_offset_to_pointer(title, 45) - title), title)
			: g_strdup(title);
		guide.links[i] = link_to(guide.results, short_title, guide.pages[i]);
		components_text(guide.results, tam_jtree_str(r, "summary", ""), "small");
	}
	tam_jtree_put(rows);
}
static bool search_start(void *data)
{
	(void)data;
	guide.delay = 0;
	g_autofree char *term = g_strdup(atom_entry_text_get(ui.find));
	const char *argv[] = {"tam", "search", "--json", "--", g_strstrip(term), NULL};
	tam_exec_opts_t opts = {.timeout_ms = 3500, .max_output = 8 * 1024 * 1024};
	guide.job = tam_exec_start(atom_main_loop(), argv, &opts, search_done, NULL);
	if (!guide.job)
		atom_label_text_set(guide.status, "Guide search unavailable.");
	return false;
}

/* The page owns its callbacks, pending lookup and the strings used by result buttons. */
static void clear_guide(void)
{
	stop_hover();
	stop_search();
	for (unsigned i = 0; i < G_N_ELEMENTS(guide.pages); i++)
		g_free(guide.pages[i]);
	g_free(guide.programs);
	memset(&guide, 0, sizeof guide);
}
static atom_widget *new_page(void)
{
	clear_guide();
	atom_del(ui.section);
	ui.section = atom_box_add(ui.side, ATOM_VERTICAL);
	atom_expand(ui.section, 1, 1);
	atom_box_padding_set(ui.section, 0);
	atom_box_spacing_set(ui.section, 0);
	atom_widget *head = atom_box_add(ui.section, ATOM_HORIZONTAL);
	atom_align(head, ATOM_FILL, ATOM_START);
	atom_box_padding_set(head, 6);
	guide.header = head;
	atom_widget *scroll = atom_scroller_add(ui.section);
	atom_expand(scroll, 1, 1);
	atom_scroller_keyboard_set(scroll, true);
	atom_widget *page = atom_box_add(scroll, ATOM_VERTICAL);
	atom_box_padding_set(page, 6);
	atom_box_spacing_set(page, 8);
	atom_align(page, ATOM_FILL, ATOM_START);
	return page;
}
static void contents(atom_widget *page)
{
	components_text(page, "Get started", "small");
	link_to(page, "Welcome to Tamlinux", "welcome.html");
	link_to(page, "Take a tour of the Guide", "tam-learning");
	link_to(page, "Learn step by step", "paths");
	components_text(page, "Explore", "small");
	link_to(page, "Browse by subject", "hubs");
	link_to(page, "Topics A–Z", "topics");
	link_to(page, "Glossary", "glossary");
	link_to(page, "Open the full Guide", NULL);
}
static void draw_detail(size_t index);
static void select_view(bool reading)
{
	if (ui.reading != reading) {
		ui.reading = reading;
		draw_detail(ui.shown);
	}
	atom_focus(guide.toggle);
}

static void draw_toggle(atom_widget *w, struct atom_surface *s, struct atom_rect box, void *data)
{
	(void)data;
	int radius = atom_widget_px(w, 5);
	int line = MAX(1, atom_widget_px(w, 1));
	box.x += 3 * line;
	box.y += 3 * line;
	box.w -= 6 * line;
	box.h -= 6 * line;
	int split = box.w * 5 / 8;
	guide.split = split + 3 * line;
	atom_draw_rrect(s, box, radius, atom_widget_color(w, "bg"));
	atom_draw_rrect_border(s, box, radius, line, atom_widget_color(w, "border"));
	struct atom_font *font = atom_widget_font(w, ATOM_FONT_SANS, 14);
	if (!font)
		return;
	for (int i = 0; i < 2; ++i) {
		bool selected = i == ui.reading;
		struct atom_rect part = box;
		part.x += i ? split : 0;
		part.w = i ? box.w - split : split;
		if (selected) {
			atom_draw_rrect(s, part, radius, atom_widget_color(w, "raised"));
			atom_draw_rrect_border(s, part, radius, line * (atom_focused(w) ? 2 : 1),
			    atom_widget_color(w, "focus"));
		}
		const char *text = i ? "Guide" : "Release Notes";
		int width = atom_text_width(font, text, strlen(text));
		atom_text_draw(s, font, part.x + (part.w - width) / 2,
		    part.y + (part.h - font->line_h) / 2 + font->ascent, text, strlen(text),
		    atom_widget_color(w, selected ? "fg" : "muted"));
	}
}

static bool toggle_input(atom_widget *w, const struct atom_canvas_input *in, void *data)
{
	(void)w;
	(void)data;
	bool right = in->x >= guide.split;
	if (in->type == ATOM_CANVAS_PRESS && in->button == ATOM_POINTER_LEFT) {
		guide.pressed = right ? 2 : 1;
		return true;
	}
	if (in->type == ATOM_CANVAS_RELEASE && in->button == ATOM_POINTER_LEFT) {
		bool click = in->inside && guide.pressed == (right ? 2 : 1);
		guide.pressed = 0;
		if (click)
			select_view(right);
		return true;
	}
	if (in->type != ATOM_CANVAS_KEY || in->mods)
		return false;
	switch (in->key) {
	case ATOM_KEY_LEFT:
		select_view(false);
		break;
	case ATOM_KEY_RIGHT:
		select_view(true);
		break;
	case ATOM_KEY_ENTER:
	case ATOM_KEY_SPACE:
		select_view(!ui.reading);
		break;
	default:
		return false;
	}
	return true;
}
static void draw_detail(size_t index)
{
	atom_widget *page = new_page();
	tam_jtree *c = ui.entries[index].component;
	const char *name = component_name(c);
	g_autofree char *title = g_strdup_printf("%s %s", name, tam_jtree_str(c, "version", ""));
	if (!strcmp(name, "User Guide")) {
		components_text(guide.header, title, "title");
		components_text(page,
		    "Search above or choose a starting point. All pages are available offline.",
		    "small");
		contents(page);
		return;
	}
	atom_widget *row = guide.header;
	atom_align(row, ATOM_FILL, ATOM_START);
	atom_widget *label = atom_label_add(row, title);
	atom_style(label, "title");
	atom_expand(label, 1, 0);
	atom_align(label, ATOM_START, ATOM_CENTER);
	guide.toggle = atom_canvas_add(row, draw_toggle, NULL);
	atom_min_size(guide.toggle, 200, 34);
	atom_align(guide.toggle, ATOM_END, ATOM_CENTER);
	atom_canvas_input_set(guide.toggle, toggle_input, NULL);
	atom_canvas_cursor_set(guide.toggle, ATOM_CANVAS_CURSOR_POINTER);
	if (ui.reading) {
		atom_separator_add(page);
		if (related(page, name))
			atom_separator_add(page);
		contents(page);
	} else {
		components_about(page, c);
		atom_separator_add(page);
		components_notes(page, c, !strcmp(name, "Tamlinux"));
	}
}
static void choose_program(atom_widget *button, void *data)
{
	(void)button;
	size_t index = GPOINTER_TO_UINT(data);
	if (ui.entries[index].section == SEC_APPS)
		ui.apps_open = true;
	if (ui.entries[index].section == SEC_SYSTEM)
		ui.system_open = true;
	components_sync_visibility();
	components_show(index);
	components_scroll_to(index);
	atom_focus(ui.find);
}
static void find_results(void)
{
	g_autofree char *term = g_strdup(atom_entry_text_get(ui.find));
	g_strstrip(term);
	if (!*term) {
		if (guide.searching)
			components_show(ui.shown);
		return;
	}
	atom_widget *page = new_page();
	guide.programs = g_new0(atom_widget *, ui.count + G_N_ELEMENTS(guide.links));
	guide.searching = true;
	guide.home = page;
	atom_canvas_redraw(ui.entries[ui.shown].widget);
	components_text(guide.header, "Programs", "title");
	for (size_t i = 0; i < ui.count; i++) {
		tam_jtree *c = ui.entries[i].component;
		const char *name = component_name(c);
		if (!contains_icase(name, term) && !contains_icase(components_about_text(c), term))
			continue;
		g_autofree char *title =
		    g_strdup_printf("%s    %s", name, tam_jtree_str(c, "version", ""));
		atom_widget *hit =
		    dock_button_add(page, title, choose_program, GUINT_TO_POINTER(i));
		atom_align(hit, ATOM_FILL, ATOM_START);
		if (!guide.hits)
			guide.first = i;
		guide.programs[guide.hits++] = hit;
	}
	if (!guide.hits)
		components_text(page, "No matching programs.", "small");
	atom_separator_add(page);
	guide.status = atom_label_add(page, "Searching the User Guide…");
	atom_style(guide.status, "title");
	atom_label_wrap_set(guide.status, true);
	guide.delay = atom_loop_timer(atom_main_loop(), 160, search_start, NULL);
	if (!guide.delay)
		search_start(NULL);
}
static bool preview(void *data)
{
	guide.hover = 0;
	components_show(GPOINTER_TO_UINT(data));
	return false;
}
static bool guide_key(uint32_t code, unsigned mods)
{
	bool typing = atom_focused(ui.find);
	if (code == ATOM_KEY_F && mods == ATOM_MOD_CTRL) {
		atom_focus(ui.find);
		find_results();
		return true;
	}
	if (code == ATOM_KEY_G && (mods == ATOM_MOD_CTRL || (!mods && !typing))) {
		if (guide.toggle)
			select_view(!ui.reading);
		else
			open_page(NULL, NULL);
		return true;
	}
	if (mods)
		return false;
	if (code == ATOM_KEY_ESC && guide.toggle && ui.reading) {
		select_view(!ui.reading);
		atom_focus(ui.find);
		return true;
	}
	if (!guide.searching) {
		if (code == ATOM_KEY_TAB && typing && guide.toggle) {
			atom_focus(guide.toggle);
			return true;
		}
		return false;
	}
	if (code == ATOM_KEY_DOWN || code == ATOM_KEY_UP || code == ATOM_KEY_TAB ||
	    code == ATOM_KEY_ENTER) {
		atom_widget **hits = guide.programs;
		size_t n = guide.hits;
		for (size_t i = 0; i < G_N_ELEMENTS(guide.links) && guide.links[i]; i++)
			hits[n++] = guide.links[i];
		if (!n)
			return code != ATOM_KEY_TAB;
		if (code == ATOM_KEY_ENTER) {
			if (!typing)
				return false;
			if (guide.hits)
				choose_program(NULL, GUINT_TO_POINTER(guide.first));
			else
				open_page(NULL, guide.pages[0]);
			return true;
		}
		if (typing) {
			atom_focus(hits[code == ATOM_KEY_UP ? n - 1 : 0]);
			return true;
		}
		for (size_t i = 0; i < n; i++)
			if (atom_focused(hits[i])) {
				int next = (int)i + (code == ATOM_KEY_UP ? -1 : 1);
				atom_focus(next < 0 || next >= (int)n ? ui.find : hits[next]);
				return true;
			}
	}
	return false;
}

static void components_show(size_t index)
{
	stop_hover();
	if (!ui.side || (ui.shown == index && !guide.searching) || index >= ui.count)
		return;
	const size_t before = ui.shown;
	ui.shown = index;
	if (before < ui.count && ui.entries[before].widget)
		atom_canvas_redraw(ui.entries[before].widget);
	if (ui.entries[index].widget)
		atom_canvas_redraw(ui.entries[index].widget);
	if (guide.searching) {
		guide.searching = false;
		atom_entry_text_set(ui.find, "");
	}
	draw_detail(index);
}

static void components_scroll_to(size_t index)
{
	if (!ui.rail_scroll || index >= ui.count || !ui.entries[index].visible)
		return;
	int y = 0;
	const int row_h = ROW + 2;
	const int head_h = HEADING_ROW + 2;
	const int sep_h = 9;
	bool saw_tamlinux = false, saw_system_hdr = false, saw_apps_hdr = false;
	for (size_t i = 0; i < ui.count; i++) {
		const struct component_entry *e = &ui.entries[i];
		if (e->section == SEC_SYSTEM && !saw_system_hdr) {
			saw_system_hdr = true;
			if (ui.has_system) {
				if (saw_tamlinux)
					y += sep_h;
				y += head_h;
			}
		} else if (e->section == SEC_APPS && !saw_apps_hdr) {
			saw_apps_hdr = true;
			if (ui.has_apps) {
				if (saw_tamlinux || ui.has_system)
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

	for (size_t i = 0; i < ui.count; i++) {
		struct component_entry *e = &ui.entries[i];
		e->visible = e->section == SEC_TAMLINUX ||
			     (e->section == SEC_SYSTEM ? ui.system_open : ui.apps_open);
		atom_visible_set(e->widget, e->visible);
	}
	if (ui.system_heading)
		atom_canvas_redraw(ui.system_heading);
	if (ui.apps_heading)
		atom_canvas_redraw(ui.apps_heading);
}
static void components_filter_changed(atom_widget *entry, void *data)
{
	(void)entry;
	(void)data;
	find_results();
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

static bool components_key(
    atom_widget *window, uint32_t code, unsigned mods, const char *keysym, bool pressed, void *data)
{
	(void)window;
	(void)keysym;
	(void)data;
	if (pressed && guide_key(code, mods))
		return true;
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
	stop_hover();
	for (size_t i = 0; hover && i < ui.count; i++)
		if (hover == ui.entries[i].widget && ui.entries[i].visible) {
			guide.hover = atom_loop_timer(atom_main_loop(), guide.searching ? 400 : 140,
			    preview, GUINT_TO_POINTER(i));
			return;
		}
}

static bool components_input(atom_widget *canvas, const struct atom_canvas_input *in, void *data)
{
	(void)canvas;
	const size_t index = GPOINTER_TO_UINT(data);
	if (in->type == ATOM_CANVAS_PRESS) {
		stop_hover();
		components_show(index);
		return true;
	}
	if (in->type != ATOM_CANVAS_KEY || (in->key != ATOM_KEY_UP && in->key != ATOM_KEY_DOWN))
		return false;
	components_move(in->key == ATOM_KEY_DOWN ? 1 : -1);
	return true;
}

static bool components_heading_input(
    atom_widget *canvas, const struct atom_canvas_input *in, void *data)
{
	(void)canvas;
	if (in->type != ATOM_CANVAS_PRESS)
		return false;
	const enum component_section sec = (enum component_section)GPOINTER_TO_INT(data);
	if (sec == SEC_SYSTEM)
		ui.system_open = !ui.system_open;
	else if (sec == SEC_APPS)
		ui.apps_open = !ui.apps_open;
	components_sync_visibility();
	return true;
}

static tam_jtree *read_components_file(const char *path, const char *installed, bool any_version)
{
	tam_jtree *file =
	    path ? tam_jtree_read_file(path, FILE_LIMIT, TAM_JTREE_OBJECT, NULL) : NULL;
	tam_jtree *components = tam_jtree_object_get(file, "components");
	/* The file of another version would name the wrong numbers. */
	if (tam_jtree_is_type(components, TAM_JTREE_ARRAY) && tam_jtree_array_length(components) &&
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

bool components_panel(atom_widget *page, atom_widget *window, const char *installed, int height,
    void (*close)(void), atom_cb back_cb, void *back_data)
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
	ui.system_open = true;
	ui.apps_open = false;

	for (size_t i = 0; i < count; i++) {
		tam_jtree *c = tam_jtree_array_get_idx(components, i);
		const char *name = component_name(c);

		entries[i].component = c;
		if (!strcmp(name, "User Guide") || strcmp(name, "Tamlinux") == 0)
			entries[i].section = SEC_TAMLINUX;
		else if (components_flag(c, "more")) {
			entries[i].section = SEC_APPS;
			ui.has_apps = true;
		} else {
			entries[i].section = SEC_SYSTEM;
			ui.has_system = true;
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
	if (!ui.find || atom_on(ui.find, ATOM_CHANGED, components_filter_changed, NULL) != 0) {
		close();
		return true;
	}
	atom_style(ui.find, "search");
	atom_entry_placeholder_set(ui.find, "Find a program or search the User Guide");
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

	bool added_system_hdr = false, added_apps_hdr = false;
	for (size_t i = 0; i < count; i++) {
		if (entries[i].section == SEC_SYSTEM && !added_system_hdr) {
			added_system_hdr = true;
			ui.system_sep = atom_separator_add(ui.rail);
			ui.system_heading = atom_canvas_add(
			    ui.rail, components_draw_heading, GINT_TO_POINTER(SEC_SYSTEM));
			if (!ui.system_heading) {
				close();
				return true;
			}
			atom_min_size(ui.system_heading, 0, HEADING_ROW);
			atom_align(ui.system_heading, ATOM_FILL, ATOM_START);
			atom_canvas_input_set(
			    ui.system_heading, components_heading_input, GINT_TO_POINTER(SEC_SYSTEM));
			atom_canvas_cursor_set(ui.system_heading, ATOM_CANVAS_CURSOR_POINTER);
		} else if (entries[i].section == SEC_APPS && !added_apps_hdr) {
			added_apps_hdr = true;
			ui.apps_sep = atom_separator_add(ui.rail);
			ui.apps_heading = atom_canvas_add(
			    ui.rail, components_draw_heading, GINT_TO_POINTER(SEC_APPS));
			if (!ui.apps_heading) {
				close();
				return true;
			}
			atom_min_size(ui.apps_heading, 0, HEADING_ROW);
			atom_align(ui.apps_heading, ATOM_FILL, ATOM_START);
			atom_canvas_input_set(
			    ui.apps_heading, components_heading_input, GINT_TO_POINTER(SEC_APPS));
			atom_canvas_cursor_set(ui.apps_heading, ATOM_CANVAS_CURSOR_POINTER);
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

	atom_separator_add(row);
	ui.side = atom_box_add(row, ATOM_VERTICAL);
	atom_box_padding_set(ui.side, 0);
	atom_expand(ui.side, 1, 1);
	atom_min_size(ui.side, COMPONENTS_NOTES + 2, 0);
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
	snprintf(text, size, "%s %s", component_name(component),
	    tam_jtree_str(component, "version", ""));
}
