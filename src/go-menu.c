/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Panes Go menu for tam-dock: sections on the left rail, everything in the
 * selected section under headings on the right, and ranked search across
 * programs and actions. */

#include "go-menu.h"

#include "app-launch.h"
#include "menu-model.h"
#include "menu-runtime.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib.h>
#include <stdlib.h>
#include <string.h>

enum go_kind {
	GO_HEADING,
	GO_LINE,
	GO_FACT, /* a line of About: to read, not to pick */
	GO_NOTE,
	GO_BACK,
	GO_ROUTE,
	GO_PROGRAM,
	GO_ACTION,
	GO_COMMAND,
	GO_CANCEL,
	GO_CONFIRM,
};

enum {
	GO_ROW_H = 34,
	GO_HEADING_H = 28,
	GO_LINE_H = 9,
	GO_FACT_H = 28,
	GO_NOTE_H = 28,
	GO_RAIL_W = 176,
	GO_REPEAT_DELAY = 300,
	GO_REPEAT_MS = 40,
};

#define GO_UNSET SIZE_MAX

struct go_row {
	enum go_kind kind;
	char *id; /* menu id, desktop id, or a provider's command */
	char *label, *where, *glyph, *icon;
	bool checked;
	int score;
};

struct go_app {
	char *id, *label, *icon, *words, *command;
	const char *category;
};

static struct go_menu_host host;

static struct {
	struct go_menu_target target;
	bool open;
	atom_widget *col, *list, *side, *side_scroller;
	GPtrArray *rows, *side_rows, *apps;
	size_t selected, hover, side_hover;
	int read; /* how far the keys scrolled rows that cannot be picked */
	bool on_side, busy;
	char *section, *confirm, *query;
	uint32_t repeat_key;
	int repeat_timer;
	/* The pointer on the rail: where it is, and where it last was on the
	 * row of the section that is shown. */
	bool pointed;
	int x, y, from_x, from_y;
	size_t from;
} go = {
	.selected = GO_UNSET,
	.hover = GO_UNSET,
	.side_hover = GO_UNSET,
	.from = GO_UNSET,
};

static tam_jtree *catalog_rows(void)
{
	return host.catalog ? host.catalog() : NULL;
}

static tam_jtree *member(tam_jtree *obj, const char *name)
{
	tam_jtree *value = NULL;
	if (!obj || !name || !*name)
		return NULL;
	return tam_jtree_object_get_ex(obj, name, &value) ? value : NULL;
}

static const char *jstr(tam_jtree *obj, const char *name)
{
	tam_jtree *value = member(obj, name);
	return tam_jtree_is_type(value, TAM_JTREE_STRING) ? tam_jtree_get_string(value) : "";
}

/* ------------------------------------------------------------- the rows */

static void go_row_free(void *data)
{
	struct go_row *row = data;
	g_free(row->id);
	g_free(row->label);
	g_free(row->where);
	g_free(row->glyph);
	g_free(row->icon);
	g_free(row);
}

static struct go_row *go_add(GPtrArray *rows, enum go_kind kind, const char *id,
	const char *label, const char *where)
{
	struct go_row *row = g_new0(struct go_row, 1);
	row->kind = kind;
	row->id = g_strdup(id);
	row->label = g_strdup(label);
	row->where = g_strdup(where);
	g_ptr_array_add(rows, row);
	return row;
}

static struct go_row *go_at(GPtrArray *rows, size_t i)
{
	return rows && i < rows->len ? g_ptr_array_index(rows, i) : NULL;
}

static bool go_can_pick(const struct go_row *row)
{
	return row && row->kind > GO_NOTE;
}

static int go_row_height(const struct go_row *row)
{
	return row->kind == GO_HEADING ? GO_HEADING_H :
		row->kind == GO_LINE ? GO_LINE_H :
		row->kind == GO_FACT ? GO_FACT_H :
		row->kind == GO_NOTE ? GO_NOTE_H : GO_ROW_H;
}

static bool go_shown(const char *id)
{
	tam_jtree *menu_data = catalog_rows();
	return menu_data && menu_visible(menu_data, menu_runtime_guards(), id);
}

static const char *go_leaf(const char *id)
{
	const char *dot = strrchr(id, '.');
	return dot ? dot + 1 : id;
}

/* Quick Launch lists some power actions a second time; here they live in System. */
static bool go_power_copy(const char *id)
{
	static const char *const names[] = { "lock", "suspend", "logout", "reboot", "shutdown", NULL };
	return g_str_has_prefix(id, "quicklaunch.") && g_strv_contains(names, go_leaf(id));
}

/* Ask first: these end the session. */
static bool go_needs_answer(const char *id)
{
	return g_str_equal(id, "system.logout") || g_str_equal(id, "system.reboot") ||
		g_str_equal(id, "system.shutdown");
}

static const char *go_hint(const char *id)
{
	static const char *const hints[][2] = {
		{"start", "programs and common settings"}, {"quicklaunch", "your short list"},
		{"apps", "every program"}, {"learn", "keys and guides"},
		{"trigger", "capture, share, switches"}, {"style", "theme, font, background"},
		{"setup", "network, defaults, security"}, {"install", "add software or themes"},
		{"remove", "take them away again"}, {"update", "restarts, clock, passwords"},
		{"about", "this computer"}, {"system", "lock, sleep, shut down"},
	};
	for (size_t i = 0; i < G_N_ELEMENTS(hints); i++)
		if (strcmp(hints[i][0], id) == 0)
			return hints[i][1];
	return "";
}

/* "Setup › Defaults" for setup.default.browser. */
static char *go_path(const char *id)
{
	tam_jtree *menu_data = catalog_rows();
	GString *path = g_string_new(NULL);
	for (int depth = 0; depth < 8; depth++) {
		id = jstr(member(menu_data, id), "parent");
		if (!*id || strcmp(id, "root") == 0)
			break;
		if (path->len)
			g_string_prepend(path, " › ");
		g_string_prepend(path, jstr(member(menu_data, id), "label"));
	}
	return g_string_free(path, FALSE);
}

static struct go_row *go_add_menu(GPtrArray *rows, const char *id, const char *where)
{
	tam_jtree *item = member(catalog_rows(), id);
	bool action = *jstr(item, "action") != 0;
	struct go_row *row = go_add(rows, action ? GO_ACTION : GO_ROUTE, id,
		jstr(item, "label"), where);
	row->checked = menu_runtime_checked(id);
	/* A glyph of a font the dock does not load would be an empty box. */
	if (!*jstr(item, "iconFont"))
		row->glyph = g_strdup(jstr(item, "icon"));
	return row;
}

/* ------------------------------------------------------------- programs */

static int go_compare_apps(gconstpointer a, gconstpointer b)
{
	int result = g_ascii_strcasecmp(g_app_info_get_display_name((GAppInfo *)a),
		g_app_info_get_display_name((GAppInfo *)b));
	return result ? result : g_strcmp0(g_app_info_get_id((GAppInfo *)a),
		g_app_info_get_id((GAppInfo *)b));
}

static void go_app_free(void *data)
{
	struct go_app *app = data;
	g_free(app->id);
	g_free(app->label);
	g_free(app->icon);
	g_free(app->words);
	g_free(app->command);
	g_free(app);
}

static const char *const go_categories[] = {
	"Internet", "Office", "Pictures", "Sound and video", "Tools",
	"Programming", "Web apps", "Settings", "System", "Other",
};

static const char *go_category(const char *categories, const char *command)
{
	static const char *const map[][2] = {
		{"Settings", "Settings"}, {"Office", "Office"}, {"Network", "Internet"},
		{"AudioVideo", "Sound and video"}, {"Audio", "Sound and video"},
		{"Graphics", "Pictures"}, {"Utility", "Tools"}, {"Development", "Programming"},
		{"System", "System"},
	};
	g_auto(GStrv) names = g_strsplit(categories ? categories : "", ";", -1);
	for (size_t i = 0; i < G_N_ELEMENTS(map); i++)
		if (g_strv_contains((const char *const *)names, map[i][0]))
			return map[i][1];
	return command && strstr(command, "tam-launch-webapp") ? "Web apps" : "Other";
}

static void go_load_apps(void)
{
	g_clear_pointer(&go.apps, g_ptr_array_unref);
	go.apps = g_ptr_array_new_with_free_func(go_app_free);
	GList *apps = g_list_sort(g_app_info_get_all(), go_compare_apps);
	for (GList *it = apps; it; it = it->next) {
		const char *id = g_app_info_get_id(it->data);
		const char *name = g_app_info_get_display_name(it->data);
		if (!id || !name || !g_app_info_should_show(it->data) ||
		    !G_IS_DESKTOP_APP_INFO(it->data) || !g_str_has_suffix(id, ".desktop") ||
		    strchr(id, '/') || id[0] == '-')
			continue;
		GDesktopAppInfo *entry = it->data;
		const char *command = g_app_info_get_commandline(it->data);
		struct go_app *last = go.apps->len ? g_ptr_array_index(go.apps, go.apps->len - 1) : NULL;
		if (last && !strcmp(last->label, name) && !g_strcmp0(last->command, command))
			continue; /* one program with two desktop files */
		struct go_app *app = g_new0(struct go_app, 1);
		app->id = g_strdup(id);
		app->label = g_strdup(name);
		app->command = g_strdup(command);
		app->category = go_category(g_desktop_app_info_get_categories(entry), command);
		GIcon *icon = g_app_info_get_icon(it->data);
		app->icon = icon ? g_icon_to_string(icon) : NULL;
		GString *words = g_string_new(app->category);
		const char *generic = g_desktop_app_info_get_generic_name(entry);
		if (generic)
			g_string_append_printf(words, " %s", generic);
		const char *const *keywords = g_desktop_app_info_get_keywords(entry);
		for (size_t i = 0; keywords && keywords[i]; i++)
			g_string_append_printf(words, " %s", keywords[i]);
		app->words = g_string_free(words, FALSE);
		g_ptr_array_add(go.apps, app);
	}
	app_launch_list(apps);
	g_list_free_full(apps, g_object_unref);
}

static struct go_row *go_add_app(GPtrArray *rows, const struct go_app *app, const char *where)
{
	bool twin = false; /* two programs with one name: say which is which */
	for (size_t i = 0; i < go.apps->len; i++) {
		struct go_app *other = g_ptr_array_index(go.apps, i);
		twin = twin || (other != app && strcmp(other->label, app->label) == 0);
	}
	g_auto(GStrv) argv = NULL;
	if (twin && app->command)
		g_shell_parse_argv(app->command, NULL, &argv, NULL);
	g_autofree char *command = argv && argv[0] ? g_path_get_basename(argv[0]) : NULL;
	struct go_row *row = go_add(rows, GO_PROGRAM, app->id, app->label, command ? command : where);
	row->icon = g_strdup(app->icon);
	return row;
}

static void go_add_apps(GPtrArray *rows)
{
	for (size_t c = 0; c < G_N_ELEMENTS(go_categories); c++) {
		bool heading = false;
		for (size_t i = 0; go.apps && i < go.apps->len; i++) {
			struct go_app *app = g_ptr_array_index(go.apps, i);
			if (strcmp(app->category, go_categories[c]))
				continue;
			if (!heading)
				go_add(rows, GO_HEADING, "", go_categories[c], "");
			heading = true;
			go_add_app(rows, app, "");
		}
	}
}

/* ------------------------------------------------------ lists of actions */

static void go_add_provider(GPtrArray *rows, const char *route)
{
	const char *provider = jstr(member(catalog_rows(), route), "provider");
	if (!*provider) {
		if (strcmp(route, "apps") == 0)
			go_add_apps(rows);
		return;
	}
	if (strcmp(provider, "apps") == 0) {
		go_add_apps(rows);
		return;
	}
	menu_runtime_provider(provider, false);
	tam_jtree *entries = menu_runtime_provider_rows(provider);
	for (size_t i = 0; entries && i < tam_jtree_array_length(entries); i++) {
		tam_jtree *item = tam_jtree_array_get_idx(entries, i);
		go_add(rows, GO_COMMAND, jstr(item, "action"), jstr(item, "label"), "")
			->checked = tam_jtree_get_boolean(member(item, "checked"));
	}
}

/* Everything under a route without submenus: what is directly in it, then
 * each group under its own heading. Lists from a provider stay one step in. */
static void go_add_flat(GPtrArray *rows, const char *route, const char *heading, int depth)
{
	tam_jtree *menu_data = catalog_rows();
	if (!menu_data)
		return;
	bool headed = !*heading;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(jstr(item, "parent"), route) || !go_shown(id) || go_power_copy(id) ||
		    (!*jstr(item, "action") && !*jstr(item, "provider")))
			continue;
		if (!headed)
			go_add(rows, GO_HEADING, "", heading, "");
		headed = true;
		go_add_menu(rows, id, "");
	}
	if (depth >= 6)
		return;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(jstr(item, "parent"), route) || !go_shown(id) ||
		    *jstr(item, "action") || *jstr(item, "provider"))
			continue;
		g_autofree char *name = *heading ?
			g_strdup_printf("%s › %s", heading, jstr(item, "label")) :
			g_strdup(jstr(item, "label"));
		go_add_flat(rows, id, name, depth + 1);
	}
}

static void go_add_children(GPtrArray *rows, const char *route)
{
	tam_jtree *menu_data = catalog_rows();
	if (!menu_data)
		return;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(jstr(item, "parent"), route) || !go_shown(id) || go_power_copy(id))
			continue;
		go_add_menu(rows, id, "");
	}
	go_add_provider(rows, route);
}

/* --------------------------------------------------------------- search */

/* Lower is better: the whole name, its start, the start of a word in it,
 * inside it, then other words that describe it. -1 is no match. */
static int go_score(const char *label, const char *words, const char *query)
{
	g_autofree char *name = g_utf8_casefold(label, -1);
	if (strcmp(name, query) == 0)
		return 0;
	const char *at = strstr(name, query);
	if (at == name)
		return 1;
	for (const char *p = at; p; p = strstr(p + 1, query))
		if (strchr(" -_(.", p[-1]))
			return 2;
	if (at)
		return 3;
	g_autofree char *more = g_utf8_casefold(words, -1);
	g_autofree char *all = g_strdup_printf("%s %s", name, more);
	g_auto(GStrv) terms = g_strsplit_set(query, " \t", -1);
	bool in_name = true;
	for (size_t i = 0; terms[i]; i++) {
		if (!strstr(all, terms[i]))
			return -1;
		in_name = in_name && strstr(name, terms[i]);
	}
	return in_name ? 3 : 4;
}

static char *go_words(tam_jtree *item, const char *id, const char *path)
{
	GString *words = g_string_new(path);
	g_string_append_printf(words, " %s %s", go_leaf(id), jstr(item, "description"));
	tam_jtree *aliases = member(item, "aliases");
	if (tam_jtree_is_type(aliases, TAM_JTREE_STRING))
		g_string_append_printf(words, " %s", tam_jtree_get_string(aliases));
	else if (tam_jtree_is_type(aliases, TAM_JTREE_ARRAY))
		for (size_t i = 0; i < tam_jtree_array_length(aliases); i++)
			g_string_append_printf(words, " %s",
				tam_jtree_get_string(tam_jtree_array_get_idx(aliases, i)));
	return g_string_free(words, FALSE);
}

static int go_compare(gconstpointer a, gconstpointer b)
{
	const struct go_row *x = *(struct go_row *const *)a, *y = *(struct go_row *const *)b;
	return x->score != y->score ? x->score - y->score : 0;
}

/* Everything that matches, wherever it is, best first. */
static void go_add_found(GPtrArray *rows, const char *query)
{
	tam_jtree *menu_data = catalog_rows();
	for (size_t i = 0; go.apps && i < go.apps->len; i++) {
		struct go_app *app = g_ptr_array_index(go.apps, i);
		int score = go_score(app->label, app->words, query);
		if (score >= 0)
			go_add_app(rows, app, "Program")->score = score * 4;
	}
	if (menu_data) {
		tam_jtree_object_foreach(menu_data, id, item) {
			if (!strcmp(id, "root") || !strcmp(id, "start") || !go_shown(id) ||
			    go_power_copy(id) || !strcmp(jstr(item, "provider"), "apps"))
				continue;
			bool route = !*jstr(item, "action");
			g_autofree char *path = go_path(id);
			g_autofree char *words = go_words(item, id, path);
			int score = go_score(jstr(item, "label"), words, query);
			if (score >= 0)
				go_add_menu(rows, id, *path ? path : go_hint(id))->score =
					score * 4 + (g_str_has_prefix(id, "quicklaunch.") ? 1 : route ? 3 : 2);
		}
	}
	g_ptr_array_sort(rows, go_compare); /* stable: equals keep their order */
	if (!rows->len)
		go_add(rows, GO_NOTE, "", "Nothing here has that name.", "");
}

/* -------------------------------------------------------------- drawing */

static char *go_icon_file(const char *name)
{
	if (g_path_is_absolute(name))
		return g_strdup(name);
	static const char *const sizes[] = {
		"48x48", "64x64", "32x32", "128x128", "256x256", "512x512", "scalable",
	};
	const char *const *system = g_get_system_data_dirs();
	for (int dir = -1; dir < 0 || system[dir]; dir++) {
		const char *base = dir < 0 ? g_get_user_data_dir() : system[dir];
		for (size_t s = 0; s < G_N_ELEMENTS(sizes); s++) {
			g_autofree char *path = g_strdup_printf("%s/icons/hicolor/%s/apps/%s.%s", base,
				sizes[s], name, s + 1 == G_N_ELEMENTS(sizes) ? "svg" : "png");
			if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
				return g_steal_pointer(&path);
		}
		for (int svg = 0; svg < 2; svg++) {
			g_autofree char *path = g_strdup_printf("%s/pixmaps/%s.%s", base, name,
				svg ? "svg" : "png");
			if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
				return g_steal_pointer(&path);
		}
	}
	return NULL;
}

/* Kept for as long as the dock runs, so a list draws without reading files. */
static GdkPixbuf *go_icon(const char *name, int size)
{
	static GHashTable *icons;
	if (!name || !*name)
		return NULL;
	if (!icons)
		icons = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree char *key = g_strdup_printf("%d %s", size, name);
	void *found;
	if (g_hash_table_lookup_extended(icons, key, NULL, &found))
		return found;
	g_autofree char *file = go_icon_file(name);
	GdkPixbuf *image = file ? gdk_pixbuf_new_from_file_at_size(file, size, size, NULL) : NULL;
	if (image && !gdk_pixbuf_get_has_alpha(image)) {
		GdkPixbuf *with_alpha = gdk_pixbuf_add_alpha(image, FALSE, 0, 0, 0);
		g_object_unref(image);
		image = with_alpha;
	}
	g_hash_table_insert(icons, g_steal_pointer(&key), image);
	return image;
}

static void go_draw_image(struct atom_surface *s, GdkPixbuf *image, int left, int top)
{
	const guchar *data = gdk_pixbuf_read_pixels(image);
	int stride = gdk_pixbuf_get_rowstride(image);
	struct atom_rect r = atom_rect_intersect(s->clip, (struct atom_rect){
		left, top, gdk_pixbuf_get_width(image), gdk_pixbuf_get_height(image)
	});
	for (int y = r.y; y < r.y + r.h; y++) {
		for (int x = r.x; x < r.x + r.w; x++) {
			const guchar *p = data + (y - top) * stride + (x - left) * 4;
			uint32_t *out = &s->px[y * s->stride + x], old = *out;
			unsigned a = p[3], keep = 255 - a;
			uint32_t mixed = 0;
			for (int c = 0; c < 3; c++) /* red, green, blue */
				mixed |= ((p[c] * a + (old >> (16 - 8 * c) & 255) * keep + 127) / 255)
					<< (16 - 8 * c);
			*out = mixed | (a + ((old >> 24) * keep + 127) / 255) << 24;
		}
	}
}

/* Blend a tint over a base ARGB color (alpha 0..255) so selected rows follow
 * the active theme on both dark and light palettes. */
static atom_color go_mix_color(atom_color base, atom_color tint, unsigned alpha)
{
	unsigned keep = 255 - alpha;
	uint32_t r = (((tint >> 16) & 255) * alpha + ((base >> 16) & 255) * keep + 127) / 255;
	uint32_t g = (((tint >> 8) & 255) * alpha + ((base >> 8) & 255) * keep + 127) / 255;
	uint32_t b = ((tint & 255) * alpha + (base & 255) * keep + 127) / 255;
	return (base & 0xff000000u) | (r << 16) | (g << 8) | b;
}

/* The row's picture: a program's icon, a glyph, or its first letter. */
static void go_draw_icon(atom_widget *w, struct atom_surface *s, const struct go_row *row,
	struct atom_rect box, atom_color ink)
{
	GdkPixbuf *image = go_icon(row->icon, box.w);
	if (image) {
		go_draw_image(s, image, box.x + (box.w - gdk_pixbuf_get_width(image)) / 2,
			box.y + (box.h - gdk_pixbuf_get_height(image)) / 2);
		return;
	}
	char letter[8] = "";
	const char *text = row->glyph;
	bool tile = !text || !*text;
	if (tile) {
		letter[g_unichar_to_utf8(g_unichar_toupper(g_utf8_get_char(row->label)), letter)] = 0;
		text = letter;
		atom_draw_rrect(s, box, atom_widget_px(w, 4), atom_widget_color(w, "raised"));
	}
	int logical = box.w * 1200 / MAX(1, atom_widget_px(w, 1200));
	struct atom_font *f = atom_widget_font(w, tile ? ATOM_FONT_SANS_BOLD : ATOM_FONT_SANS,
		tile ? logical * 6 / 10 : logical * 8 / 10);
	if (!f)
		return;
	int width = atom_text_width(f, text, strlen(text));
	atom_text_draw(s, f, box.x + (box.w - width) / 2,
		box.y + (box.h - f->line_h) / 2 + f->ascent, text, strlen(text), ink);
}

/* A name with the letters that matched in the accent colour. */
static void go_draw_name(struct atom_surface *s, struct atom_font *f, int x, int y, int width,
	const char *text, atom_color ink, atom_color match)
{
	size_t len = strlen(text);
	const char *query = go.query ? go.query : "";
	g_autofree char *low = g_ascii_strdown(text, -1);
	const char *at = *query ? strstr(low, query) : NULL;
	if (!at || atom_text_width(f, text, len) > width) {
		atom_text_draw_fit(s, f, x, y, text, len, width, ink);
		return;
	}
	size_t from = (size_t)(at - low), n = strlen(query);
	x = atom_text_draw(s, f, x, y, text, from, ink);
	x = atom_text_draw(s, f, x, y, text + from, n, match);
	atom_text_draw(s, f, x, y, text + from + n, len - from - n, ink);
}

static void go_draw_back(atom_widget *w, struct atom_surface *s, struct atom_rect r,
	bool selected, bool hover)
{
	if (!selected && !hover)
		return;
	atom_color fill = selected ?
		go_mix_color(atom_widget_color(w, "raised"), atom_widget_color(w, "focus"), 56) :
		atom_widget_color(w, "card");
	atom_draw_rrect(s, r, atom_widget_px(w, 4), fill);
	if (selected) /* a shape too, so that colour is not the only sign */
		atom_draw_rrect(s, (struct atom_rect){ r.x, r.y, atom_widget_px(w, 4), r.h },
			atom_widget_px(w, 2), atom_widget_color(w, "focus"));
}

static void go_draw_row(atom_widget *w, struct atom_surface *s, struct atom_rect r,
	const struct go_row *row, bool selected, bool hover)
{
	int pad = atom_widget_px(w, 12), icon = atom_widget_px(w, 20);
	atom_color fg = atom_widget_color(w, "fg"), muted = atom_widget_color(w, "muted");
	struct atom_font *f = atom_widget_font(w, ATOM_FONT_SANS, 14);
	struct atom_font *small = atom_widget_font(w, ATOM_FONT_SANS, 12);
	struct atom_font *bold = atom_widget_font(w, ATOM_FONT_SANS_BOLD, 13);
	if (!f || !small || !bold)
		return;
	int middle = r.y + r.h / 2;
	if (row->kind == GO_LINE) {
		atom_draw_fill(s, (struct atom_rect){ r.x + pad, middle, r.w - 2 * pad,
			MAX(1, atom_widget_px(w, 1)) }, atom_widget_color(w, "border"));
		return;
	}
	if (row->kind == GO_HEADING || row->kind == GO_NOTE) {
		struct atom_font *use = row->kind == GO_HEADING ? bold : f;
		atom_text_draw_fit(s, use, r.x + pad, r.y + r.h - use->line_h + use->ascent -
			atom_widget_px(w, 3), row->label, strlen(row->label), r.w - 2 * pad,
			row->kind == GO_HEADING ? atom_widget_color(w, "accent") : muted);
		return;
	}
	go_draw_back(w, s, r, selected, hover);
	bool question = row->kind == GO_CONFIRM;
	atom_color ink = question ? atom_widget_color(w, "danger") :
		row->kind == GO_BACK ? muted : fg;
	int x = r.x + pad;
	if (row->kind != GO_COMMAND && row->kind != GO_CANCEL && row->kind != GO_CONFIRM &&
	    (row->kind != GO_FACT || row->glyph)) {
		go_draw_icon(w, s, row, (struct atom_rect){ x, middle - icon / 2, icon, icon },
			row->kind == GO_BACK ? muted : atom_widget_color(w, "primary"));
		x += icon + atom_widget_px(w, 10);
	}
	int end = r.x + r.w - pad;
	const char *mark = row->checked ? "✓" : row->kind == GO_ROUTE ? "›" : NULL;
	if (mark) {
		int width = atom_text_width(f, mark, strlen(mark));
		atom_text_draw(s, f, end - width, middle - f->line_h / 2 + f->ascent, mark,
			strlen(mark), row->checked ? atom_widget_color(w, "accent") : muted);
		end -= width + atom_widget_px(w, 8);
	}
	int name = atom_text_width(f, row->label, strlen(row->label));
	if (row->where && *row->where) {
		int width = MIN(atom_text_width(small, row->where, strlen(row->where)),
			MAX(end - x - name - atom_widget_px(w, 14), (end - x) * 2 / 5));
		atom_text_draw_fit(s, small, end - width, middle - small->line_h / 2 + small->ascent,
			row->where, strlen(row->where), width, muted);
		end -= width + atom_widget_px(w, 10);
	}
	go_draw_name(s, f, x, middle - f->line_h / 2 + f->ascent, end - x, row->label, ink,
		atom_widget_color(w, "accent"));
}

static void go_draw_list(atom_widget *w, struct atom_surface *s, struct atom_rect area, void *data)
{
	(void)data;
	int y = 0;
	for (size_t i = 0; go.rows && i < go.rows->len; i++) {
		struct go_row *row = go_at(go.rows, i);
		int next = y + go_row_height(row);
		struct atom_rect r = { area.x, area.y + atom_widget_px(w, y), area.w,
			atom_widget_px(w, next) - atom_widget_px(w, y) };
		if (!atom_rect_empty(atom_rect_intersect(r, s->clip)))
			go_draw_row(w, s, r, row, i == go.selected && !go.on_side, i == go.hover);
		y = next;
	}
}

static void go_draw_side(atom_widget *w, struct atom_surface *s, struct atom_rect area, void *data)
{
	(void)data;
	for (size_t i = 0; go.side_rows && i < go.side_rows->len; i++) {
		struct go_row *row = go_at(go.side_rows, i);
		struct atom_rect r = { area.x, area.y + atom_widget_px(w, (int)i * GO_ROW_H),
			area.w, atom_widget_px(w, GO_ROW_H) };
		bool current = go.section && strcmp(go.section, row->id) == 0;
		if (current && !go.on_side)
			atom_draw_rrect(s, r, atom_widget_px(w, 4), atom_widget_color(w, "raised"));
		go_draw_row(w, s, r, row, current && go.on_side, i == go.side_hover);
	}
}

/* ----------------------------------------------------- building the lists */

static void go_redraw(void)
{
	atom_canvas_redraw(go.list);
	atom_canvas_redraw(go.side);
}

static void go_show_selected(void)
{
	int y = 0;
	if (!go.open || !go.target.scroller || !*go.target.scroller)
		return;
	if (!go.rows || go.selected >= go.rows->len) {
		atom_scroller_region_show(*go.target.scroller, 0, go.read, 1,
			atom_geometry(*go.target.scroller).h);
		return;
	}
	for (size_t i = 0; i < go.selected; i++)
		y += go_row_height(go_at(go.rows, i));
	/* The first one brings its heading with it. */
	bool first = true;
	for (size_t i = 0; i < go.selected; i++)
		first = first && !go_can_pick(go_at(go.rows, i));
	atom_scroller_region_show(*go.target.scroller, 0, first ? 0 : y, 1,
		first ? y + GO_ROW_H : GO_ROW_H);
}

/* What tam-launch-about shows in its window. */
static void go_add_about(GPtrArray *rows)
{
	tam_jtree *facts = menu_runtime_provider_rows("about");
	if (!facts)
		go_add(rows, GO_NOTE, "", "Reading about this computer", "");
	for (size_t i = 0; facts && i < tam_jtree_array_length(facts); i++) {
		tam_jtree *fact = tam_jtree_array_get_idx(facts, i);
		bool heading = tam_jtree_get_boolean(member(fact, "heading"));
		const char *glyph = jstr(fact, "glyph");
		struct go_row *row = go_add(rows, heading ? GO_HEADING : GO_FACT, "",
			jstr(fact, "label"), "");
		if (*glyph)
			row->glyph = g_strdup(glyph);
	}
}

static void go_fill_section(const char *route)
{
	if (strcmp(route, "about") == 0)
		go_add_about(go.rows);
	else if (strcmp(route, "quicklaunch") == 0)
		go_add_children(go.rows, route);
	else if (*jstr(member(catalog_rows(), route), "provider") || strcmp(route, "apps") == 0)
		go_add_provider(go.rows, route);
	else
		go_add_flat(go.rows, route, "", 0);
}

static void go_fill_side(void)
{
	tam_jtree *menu_data = catalog_rows();
	g_ptr_array_set_size(go.side_rows, 0);
	if (!menu_data)
		return;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(jstr(item, "parent"), "root") || !go_shown(id) ||
		    !strcmp(id, "start") || !strcmp(id, "about") || !strcmp(id, "system"))
			continue;
		go_add_menu(go.side_rows, id, "")->kind = GO_ACTION; /* no arrow on rail items */
	}
	/* Last, also after sections a user adds. */
	static const char *const last[] = { "system", "about" };
	for (size_t i = 0; i < G_N_ELEMENTS(last); i++)
		if (go_shown(last[i]))
			go_add_menu(go.side_rows, last[i], "")->kind = GO_ACTION;
}

/* Fill both panes again and keep the selection where it was. */
static void go_rebuild_internal(void)
{
	if (!go.open)
		return;
	const char *route = (go.target.route && *go.target.route) ? *go.target.route : "quicklaunch";
	const char *query = go.query ? go.query : "";
	bool searching = *query != 0;
	struct go_row *was = go_at(go.rows, go.selected);
	g_autofree char *keep = was ? g_strdup(was->id) : NULL;
	GPtrArray *old = go.rows; /* a click may still be reading its row */
	go.rows = g_ptr_array_new_with_free_func(go_row_free);
	go_fill_side();
	if (go.confirm) {
		tam_jtree *item = member(catalog_rows(), go.confirm);
		g_autofree char *title = g_strdup_printf("%s now?", jstr(item, "label"));
		go_add(go.rows, GO_HEADING, "", title, "");
		go_add(go.rows, GO_NOTE, "", "This closes every window. Save your work first.", "");
		go_add(go.rows, GO_CANCEL, "cancel", "Cancel", "");
		go_add(go.rows, GO_CONFIRM, "confirm", jstr(item, "label"), "");
	} else if (searching) {
		go_add_found(go.rows, query);
	} else {
		if (go.section && strcmp(route, go.section)) {
			g_autofree char *path = go_path(route);
			go_add(go.rows, GO_BACK, go.section, *path ? path : "Back", "")->glyph = g_strdup("‹");
		}
		go_fill_section(route);
	}
	go.selected = GO_UNSET;
	for (size_t i = 0; i < go.rows->len && go.selected == GO_UNSET; i++) {
		struct go_row *row = go_at(go.rows, i);
		if (go_can_pick(row) && (keep ? !strcmp(row->id, keep) : searching || go.confirm))
			go.selected = i;
	}
	if (go.selected == GO_UNSET && keep && (searching || go.confirm))
		for (size_t i = 0; i < go.rows->len && go.selected == GO_UNSET; i++)
			if (go_can_pick(go_at(go.rows, i)))
				go.selected = i;
	go.hover = go.side_hover = GO_UNSET;
	if (searching || go.confirm)
		go.on_side = false;
	if (old)
		g_ptr_array_unref(old);

	int height = 0;
	for (size_t i = 0; i < go.rows->len; i++)
		height += go_row_height(go_at(go.rows, i));
	atom_min_size(go.list, 0, height);
	atom_min_size(go.side, GO_RAIL_W, (int)go.side_rows->len * GO_ROW_H);
	go_redraw();
}

/* Forget the selection as well: this is another list. */
static void go_restart(void)
{
	go.selected = GO_UNSET;
	go.read = 0;
	if (go.rows)
		g_ptr_array_set_size(go.rows, 0);
	go_rebuild_internal();
	go_show_selected();
}

static void go_clear_query(void)
{
	go.busy = true;
	if (go.target.search && *go.target.search)
		atom_entry_text_set(*go.target.search, "");
	go.busy = false;
	g_clear_pointer(&go.query, g_free);
}

static const char *go_section_of(const char *route)
{
	tam_jtree *menu_data = catalog_rows();
	while (strchr(route, '.'))
		route = jstr(member(menu_data, route), "parent");
	return route;
}

static void go_navigate(const char *route)
{
	if (!go.open)
		return;
	/* The caller's string may be the section or route replaced below. */
	g_autofree char *asked = g_strdup(route ? route : "");
	route = asked;
	tam_jtree *menu_data = catalog_rows();
	const char *target = jstr(member(menu_data, route), "target");
	if (*target)
		route = target;
	const char *section = go_section_of(route);
	if (!*section || !strcmp(section, "root") || !strcmp(section, "start"))
		section = route = menu_data ? "quicklaunch" : "apps";
	char *copy = g_strdup(section);
	g_free(go.section);
	go.section = copy;
	char *next = g_strdup(route);
	g_free(*go.target.route);
	*go.target.route = next;
	g_clear_pointer(&go.confirm, g_free);
	go_clear_query();
	menu_runtime_provider(strcmp(next, "about") == 0 ? "about" :
		jstr(member(menu_data, next), "provider"), true);
	go_restart();
	if (go.target.search && *go.target.search)
		atom_focus(*go.target.search);
}

/* ------------------------------------------------------ picking and keys */

static bool go_is_capture(const char *id)
{
	return tam_jtree_get_boolean(member(member(catalog_rows(), id), "capture"));
}

static void go_pick(const struct go_row *row)
{
	if (!go_can_pick(row))
		return;
	g_autofree char *id = g_strdup(row->id);
	switch (row->kind) {
	case GO_PROGRAM:
		if (!app_launch(id, g_getenv("TAM_PANE_SOCKET") != NULL))
			g_printerr("tam-dock: launch: cannot start %s\n", id);
		host.close_menu();
		break;
	case GO_COMMAND:
		host.run_action(id, false);
		break;
	case GO_ACTION:
		if (strcmp(id, "about") == 0) { /* found by a search: a section here */
			go_navigate(id);
		} else if (go_needs_answer(id)) {
			go_clear_query();
			g_free(go.confirm);
			go.confirm = g_steal_pointer(&id);
			go_restart();
			if (go.target.search && *go.target.search)
				atom_focus(*go.target.search);
		} else {
			host.run_action(jstr(member(catalog_rows(), id), "action"),
				go_is_capture(id));
		}
		break;
	case GO_CONFIRM:
		host.run_action(jstr(member(catalog_rows(), go.confirm), "action"),
			go_is_capture(go.confirm));
		break;
	case GO_CANCEL:
		g_clear_pointer(&go.confirm, g_free);
		go_restart();
		break;
	default:
		go_navigate(id);
	}
}

/* Up one step. False when there is nowhere to go but out. */
static bool go_up(void)
{
	if (go.confirm) {
		g_clear_pointer(&go.confirm, g_free);
		go_restart();
		return true;
	}
	if (go.query && *go.query) {
		go_clear_query();
		go_restart();
		return true;
	}
	const char *home = go.section ? go.section : "quicklaunch";
	const char *route = (go.target.route && *go.target.route) ? *go.target.route : home;
	if (strcmp(route, home) == 0)
		return false;
	go_navigate(home);
	return true;
}

static void go_move_list(int by)
{
	size_t at = go.selected, last = GO_UNSET;
	if (!go.rows || !go.rows->len)
		return;
	if (at == GO_UNSET)
		at = by > 0 ? GO_UNSET : 0; /* one step down is the first row */
	for (int left = abs(by); left > 0;) {
		at = by > 0 ? at + 1 : at - 1;
		if (at >= go.rows->len)
			break;
		if (!go_can_pick(go_at(go.rows, at)))
			continue;
		last = at;
		left--;
	}
	if (last != GO_UNSET) {
		go.selected = last;
	} else if (go.selected == GO_UNSET && go.target.scroller && *go.target.scroller) {
		/* About has nothing to pick, so the keys scroll it. */
		int rest = -atom_geometry(*go.target.scroller).h;
		for (size_t i = 0; i < go.rows->len; i++)
			rest += go_row_height(go_at(go.rows, i));
		go.read = CLAMP(go.read + by * GO_FACT_H, 0, MAX(rest, 0));
	}
	go_redraw();
	go_show_selected();
}

/* The rail row of the section that is shown; past the end when none is. */
static size_t go_rail_at(void)
{
	size_t at = 0;
	while (go.section && go.side_rows && at < go.side_rows->len &&
	       strcmp(go_at(go.side_rows, at)->id, go.section))
		at++;
	return at;
}

/* Not after pointing: the rail must not scroll under the pointer. */
static void go_show_section(void)
{
	atom_scroller_region_show(go.side_scroller, 0, (int)go_rail_at() * GO_ROW_H, 1,
		GO_ROW_H);
}

static void go_move_rail(int by)
{
	if (!go.side_rows || !go.side_rows->len || !go.section)
		return;
	size_t at = go_rail_at() + (size_t)by;
	if (at >= go.side_rows->len)
		return;
	go_navigate(go_at(go.side_rows, at)->id);
	go_show_section();
}

/* Up, down and the page keys, also while they are held. */
static bool go_step(uint32_t code)
{
	int by = code == ATOM_KEY_UP ? -1 : code == ATOM_KEY_DOWN ? 1 :
		code == ATOM_KEY_PAGEUP ? -8 : code == ATOM_KEY_PAGEDOWN ? 8 : 0;
	if (!by)
		return false;
	if (go.on_side)
		go_move_rail(by < 0 ? -1 : 1);
	else
		go_move_list(by);
	return true;
}

static void go_repeat_stop(void)
{
	if (go.repeat_timer)
		atom_loop_timer_cancel(atom_main_loop(), go.repeat_timer);
	go.repeat_timer = 0;
	go.repeat_key = 0;
}

/* The toolkit does not repeat a key that a filter used. */
static bool go_repeat(void *data)
{
	(void)data;
	go.repeat_timer = 0;
	if (!go.open || !go.repeat_key)
		return false;
	go_step(go.repeat_key);
	go.repeat_timer = atom_loop_timer(atom_main_loop(), GO_REPEAT_MS, go_repeat, NULL);
	return false;
}

static bool go_key_filter(atom_widget *window, uint32_t code, unsigned mods,
	const char *keysym, bool pressed, void *data)
{
	host.popup_key_filter(window, code, mods, keysym, pressed, data);
	if (!go.open)
		return false;
	if (!pressed || code != go.repeat_key)
		go_repeat_stop();
	if (!pressed)
		return false;
	bool typed = go.query && *go.query;
	if (code == ATOM_KEY_TAB && (mods & ~(unsigned)ATOM_MOD_SHIFT) == 0) {
		bool back = mods & ATOM_MOD_SHIFT;
		if (!typed && !go.confirm) {
			go.on_side = !go.on_side;
			go_redraw();
		} else {
			go_move_list(back ? -1 : 1);
		}
		return true;
	}
	if (mods)
		return false;
	if (go_step(code)) {
		go.repeat_key = code;
		go.repeat_timer = atom_loop_timer(atom_main_loop(), GO_REPEAT_DELAY, go_repeat, NULL);
		return true;
	}
	struct go_row *row = go_at(go.rows, go.selected);
	switch (code) {
	case ATOM_KEY_ESC:
		return go_up();
	case ATOM_KEY_BACKSPACE:
		return !typed && go_up();
	case ATOM_KEY_ENTER:
	case ATOM_KEY_KPENTER:
		if (go.on_side) {
			go.on_side = false;
			go_move_list(1);
		} else {
			go_pick(row);
		}
		return true;
	case ATOM_KEY_LEFT:
	case ATOM_KEY_RIGHT:
		if (typed || go.confirm)
			return false; /* the caret */
		if (go.on_side && code == ATOM_KEY_RIGHT) {
			go.on_side = false;
			if (go.selected == GO_UNSET)
				go_move_list(1);
		} else if (!go.on_side && code == ATOM_KEY_LEFT) {
			go.on_side = true;
		} else if (row && row->kind == GO_ROUTE) {
			go_pick(row);
			return true;
		}
		go_redraw();
		return true;
	default:
		return false;
	}
}

/* -------------------------------------------------------------- pointer */

static size_t go_hit(atom_widget *w, const struct atom_canvas_input *in)
{
	struct atom_rect area = atom_geometry(w);
	if (in->x < 0 || in->y < 0 || in->x >= area.w || in->y >= area.h)
		return GO_UNSET;
	if (w == go.side) {
		size_t i = (size_t)(in->y / atom_widget_px(w, GO_ROW_H));
		return go.side_rows && i < go.side_rows->len ? i : GO_UNSET;
	}
	int y = 0;
	for (size_t i = 0; go.rows && i < go.rows->len; i++) {
		y += go_row_height(go_at(go.rows, i));
		if (in->y < atom_widget_px(w, y))
			return go_can_pick(go_at(go.rows, i)) ? i : GO_UNSET;
	}
	return GO_UNSET;
}

/* The pointer is on its way from the shown section to the right side: at
 * least 2 across for every 5 up or down since it left that section's row,
 * and not turning back. Rows it crosses on the way are not chosen. */
static bool go_heading_right(const struct atom_canvas_input *in, bool back)
{
	struct go_row *from = go_at(go.side_rows, go.from);
	if (back || !from || !go.section || strcmp(from->id, go.section))
		return false;
	return (in->x - go.from_x) * 5 >= abs(in->y - go.from_y) * 2;
}

/* Pointing at a rail item shows its section, with no click. Only a pointer
 * that moved counts: a menu opened under a resting pointer keeps its route.
 * A typed search and a logout or reboot question stay as they are. */
static void go_point_rail(const struct atom_canvas_input *in, size_t at)
{
	if (in->type != ATOM_CANVAS_MOTION) {
		go.pointed = false;
		go.from = GO_UNSET;
		return;
	}
	bool moved = go.pointed && (in->x != go.x || in->y != go.y);
	bool back = go.pointed && in->x < go.x;
	go.pointed = true;
	go.x = in->x;
	go.y = in->y;
	if (at == GO_UNSET || go.confirm || (go.query && *go.query))
		return;
	const char *id = go_at(go.side_rows, at)->id;
	if (!go.section || strcmp(go.section, id)) {
		if (!moved || go_heading_right(in, back))
			return;
		go.on_side = false;
		go_navigate(id);
	}
	go.from = at;
	go.from_x = in->x;
	go.from_y = in->y;
}

static bool go_input(atom_widget *w, const struct atom_canvas_input *in, void *data)
{
	size_t *hover = data;
	static atom_widget *pressed;
	static size_t pressed_at;
	switch (in->type) {
	case ATOM_CANVAS_MOTION:
	case ATOM_CANVAS_LEAVE: {
		size_t at = in->type == ATOM_CANVAS_MOTION ? go_hit(w, in) : GO_UNSET;
		if (w == go.side)
			go_point_rail(in, at);
		if (at != *hover) {
			*hover = at;
			atom_canvas_cursor_set(w, at == GO_UNSET ? ATOM_CANVAS_CURSOR_DEFAULT :
				ATOM_CANVAS_CURSOR_POINTER);
			atom_canvas_redraw(w);
		}
		return true;
	}
	case ATOM_CANVAS_PRESS:
		pressed = in->button == ATOM_POINTER_LEFT ? w : NULL;
		pressed_at = go_hit(w, in);
		return true;
	case ATOM_CANVAS_RELEASE: {
		size_t at = go_hit(w, in);
		bool click = pressed == w && at == pressed_at && at != GO_UNSET && in->inside;
		pressed = NULL;
		/* Typing goes on after a click. */
		if (go.target.search && *go.target.search)
			atom_focus(*go.target.search);
		if (!click)
			return true;
		if (w == go.side) {
			g_autofree char *section = g_strdup(go_at(go.side_rows, at)->id);
			go_navigate(section);
		} else {
			go_pick(go_at(go.rows, at));
		}
		return true;
	}
	default:
		return false;
	}
}

static atom_widget *go_canvas(atom_widget *parent, atom_canvas_draw_cb draw, size_t *hover)
{
	atom_widget *w = atom_canvas_add(parent, draw, NULL);
	atom_canvas_input_set(w, go_input, hover);
	atom_canvas_cursor_set(w, ATOM_CANVAS_CURSOR_DEFAULT);
	return w;
}

/* ----------------------------------------------------------- public API */

void go_menu_init(const struct go_menu_host *h)
{
	host = *h;
}

bool go_menu_active(void *owner)
{
	return go.open && (!owner || go.target.owner == owner);
}

void go_menu_closed(void *owner)
{
	if (!go.open || (owner && go.target.owner != owner))
		return;
	go_repeat_stop();
	go.open = false;
	go.target = (struct go_menu_target){0};
	go.col = go.list = go.side = go.side_scroller = NULL;
	g_clear_pointer(&go.section, g_free);
	g_clear_pointer(&go.confirm, g_free);
	g_clear_pointer(&go.query, g_free);
	go.on_side = go.pointed = false;
	go.selected = go.hover = go.side_hover = go.from = GO_UNSET;
}

void go_menu_rebuild(void *owner, const char *text)
{
	if (!go.open || go.target.owner != owner || go.busy)
		return;
	g_autofree char *folded = g_utf8_casefold(text ? text : "", -1);
	g_strstrip(folded);
	if (g_strcmp0(go.query ? go.query : "", folded)) {
		g_free(go.query);
		go.query = g_steal_pointer(&folded);
		g_clear_pointer(&go.confirm, g_free);
		go_restart();
	} else {
		go_rebuild_internal();
	}
}

void go_menu_open(const struct go_menu_target *target, const char *route)
{
	if (go.open && go.target.owner == target->owner &&
	    go.target.window == target->window &&
	    *target->body == go.col && go.col) {
		go_navigate(route);
		return;
	}
	if (go.open)
		go_menu_closed(go.target.owner);
	go.target = *target;
	go.open = true;
	atom_del(*target->body);
	go_load_apps();
	if (!go.side_rows)
		go.side_rows = g_ptr_array_new_with_free_func(go_row_free);

	atom_widget *col = atom_box_add(target->parent, ATOM_VERTICAL);
	*target->body = go.col = col;
	atom_expand(col, 1, 1);
	atom_box_padding_set(col, 8);
	atom_box_spacing_set(col, 6);

	*target->search = atom_entry_add(col);
	atom_style(*target->search, "search");
	atom_entry_placeholder_set(*target->search, "Type to find programs, actions and settings");
	atom_on(*target->search, ATOM_CHANGED, host.search_changed, target->owner);

	atom_widget *beside = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(beside, 0);
	atom_box_spacing_set(beside, 8);
	atom_expand(beside, 1, 1);

	/* A short display scrolls the rail too, so that System stays in reach. */
	go.side_scroller = atom_scroller_add(beside);
	atom_expand(go.side_scroller, 0, 1);
	atom_min_size(go.side_scroller, GO_RAIL_W, 0);
	go.side = go_canvas(go.side_scroller, go_draw_side, &go.side_hover);
	atom_expand(go.side, 1, 0);
	atom_align(go.side, ATOM_FILL, ATOM_START);
	atom_separator_add(beside);

	*target->scroller = atom_scroller_add(beside);
	atom_expand(*target->scroller, 1, 1);
	go.list = go_canvas(*target->scroller, go_draw_list, &go.hover);
	atom_expand(go.list, 1, 0);
	atom_align(go.list, ATOM_FILL, ATOM_START);

	atom_style(atom_label_add(col,
		"Up, Down, Left and Right move.  Enter opens.  Esc closes."), "small");
	atom_win_key_filter_set(target->window, go_key_filter, target->owner);
	go_navigate(route);
	go_show_section();
}
