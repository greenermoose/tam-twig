/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "go-private.h"

tam_jtree *go_catalog_rows(void)
{
	return go_host.catalog ? go_host.catalog() : NULL;
}

tam_jtree *go_member(tam_jtree *obj, const char *name)
{
	tam_jtree *value = NULL;
	if (!obj || !name || !*name)
		return NULL;
	return tam_jtree_object_get_ex(obj, name, &value) ? value : NULL;
}

const char *go_jstr(tam_jtree *obj, const char *name)
{
	tam_jtree *value = go_member(obj, name);
	return tam_jtree_is_type(value, TAM_JTREE_STRING) ? tam_jtree_get_string(value) : "";
}

/* ------------------------------------------------------------- the rows */

void go_row_free(void *data)
{
	struct go_row *row = data;
	g_free(row->id);
	g_free(row->label);
	g_free(row->where);
	g_free(row->glyph);
	g_free(row->icon);
	g_free(row->key);
	g_free(row->value);
	g_free(row);
}

struct go_row *go_add(GPtrArray *rows, enum go_kind kind, const char *id,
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

struct go_row *go_at(GPtrArray *rows, size_t i)
{
	return rows && i < rows->len ? g_ptr_array_index(rows, i) : NULL;
}

bool go_can_pick(const struct go_row *row)
{
	return row && row->kind > GO_NOTE;
}

int go_row_height(const struct go_row *row)
{
	return row->kind == GO_HEADING ? GO_HEADING_H :
		row->kind == GO_LINE ? GO_LINE_H :
		row->kind == GO_FACT ? GO_FACT_H :
		row->kind == GO_NOTE ? GO_NOTE_H : GO_ROW_H;
}

bool go_shown(const char *id)
{
	tam_jtree *menu_data = go_catalog_rows();
	return menu_data && menu_visible(menu_data, menu_runtime_guards(), id);
}

static const char *go_leaf(const char *id)
{
	const char *dot = strrchr(id, '.');
	return dot ? dot + 1 : id;
}

/* Quick Launch lists some power actions a second time; by default they live in System,
 * unless the user explicitly sets "hidden": false on the entry. */
static bool go_power_copy(const char *id)
{
	return menu_quicklaunch_power_copy(id);
}

bool go_quicklaunch_shown(const char *id)
{
	tam_jtree *row = go_member(go_catalog_rows(), id);
	tam_jtree *hidden = go_member(row, "hidden");
	if (tam_jtree_is_type(hidden, TAM_JTREE_BOOL))
		return !tam_jtree_get_boolean(hidden) && go_shown(id);
	return go_shown(id) && !go_power_copy(id);
}

char *go_quicklaunch_hidden_reason(const char *id)
{
	tam_jtree *row = go_member(go_catalog_rows(), id);
	if (!row)
		return NULL;
	tam_jtree *hidden = go_member(row, "hidden");
	if (tam_jtree_is_type(hidden, TAM_JTREE_BOOL) && tam_jtree_get_boolean(hidden))
		return g_strdup("Hidden manually.");
	bool explicitly_shown = tam_jtree_is_type(hidden, TAM_JTREE_BOOL) &&
		!tam_jtree_get_boolean(hidden);
	if (!explicitly_shown && go_power_copy(id))
		return g_strdup("Hidden automatically: duplicate of System menu item.");
	if (!go_shown(id)) {
		const char *when = go_jstr(row, "when");
		if (*when)
			return g_strdup_printf("Hidden by rule: when check failed (%s).", when);
		return g_strdup("Hidden by menu rule.");
	}
	return NULL;
}

/* Ask first: these end the session. */
bool go_needs_answer(const char *id)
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
char *go_path(const char *id)
{
	tam_jtree *menu_data = go_catalog_rows();
	GString *path = g_string_new(NULL);
	for (int depth = 0; depth < 8; depth++) {
		id = go_jstr(go_member(menu_data, id), "parent");
		if (!*id || strcmp(id, "root") == 0)
			break;
		if (path->len)
			g_string_prepend(path, " › ");
		g_string_prepend(path, go_jstr(go_member(menu_data, id), "label"));
	}
	return g_string_free(path, FALSE);
}

struct go_row *go_add_menu(GPtrArray *rows, const char *id, const char *where)
{
	tam_jtree *item = go_member(go_catalog_rows(), id);
	const char *desktop = go_jstr(item, "desktop");
	const char *program = go_jstr(item, "program");
	bool action = *go_jstr(item, "action") || *desktop || *program;
	g_autofree char *ws_hint = NULL;
	tam_jtree *ws = go_member(item, "workspace");
	if ((!where || !*where) && tam_jtree_is_type(ws, TAM_JTREE_INT)) {
		int64_t tag = tam_jtree_get_int64(ws);
		if (tag >= 1 && tag <= 9)
			ws_hint = g_strdup_printf("WS %" G_GINT64_FORMAT, tag);
	}
	struct go_row *row = go_add(rows, action ? GO_ACTION : GO_ROUTE, id,
		go_jstr(item, "label"), ws_hint ? ws_hint : where);
	row->checked = menu_runtime_checked(id);
	/* A glyph of a font the dock does not load would be an empty box. */
	if (!*go_jstr(item, "iconFont"))
		row->glyph = g_strdup(go_jstr(item, "icon"));
	if (*desktop && (!row->glyph || !*row->glyph)) {
		const struct go_app *app = go_app_by_id(desktop);
		if (app)
			row->icon = g_strdup(app->icon);
	}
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

void go_load_apps(void)
{
	g_clear_pointer(&go.apps, g_ptr_array_unref);
	go.apps = g_ptr_array_new_with_free_func(go_app_free);
	/* Borrow keys and values from the retained apps while building the list. */
	g_autoptr(GHashTable) first = g_hash_table_new(g_str_hash, g_str_equal);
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
		struct go_app *other = g_hash_table_lookup(first, name);
		if (other)
			other->twin = app->twin = true;
		else
			g_hash_table_insert(first, app->label, app);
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
	g_auto(GStrv) argv = NULL;
	if (app->twin && app->command)
		g_shell_parse_argv(app->command, NULL, &argv, NULL);
	g_autofree char *command = argv && argv[0] ? g_path_get_basename(argv[0]) : NULL;
	struct go_row *row = go_add(rows, GO_PROGRAM, app->id, app->label, command ? command : where);
	row->icon = g_strdup(app->icon);
	return row;
}

const struct go_app *go_app_by_id(const char *id)
{
	for (size_t i = 0; go.apps && i < go.apps->len; i++) {
		const struct go_app *app = g_ptr_array_index(go.apps, i);
		if (!strcmp(app->id, id))
			return app;
	}
	return NULL;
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

void go_add_provider(GPtrArray *rows, const char *route)
{
	const char *provider = go_jstr(go_member(go_catalog_rows(), route), "provider");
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
		go_add(rows, GO_COMMAND, go_jstr(item, "action"), go_jstr(item, "label"), "")
			->checked = tam_jtree_get_boolean(go_member(item, "checked"));
	}
}

/* Everything under a route without submenus: what is directly in it, then
 * each group under its own heading. Lists from a provider stay one step in. */
void go_add_flat(GPtrArray *rows, const char *route, const char *heading, int depth)
{
	tam_jtree *menu_data = go_catalog_rows();
	if (!menu_data)
		return;
	bool headed = !*heading;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(go_jstr(item, "parent"), route) || !go_shown(id) || go_power_copy(id) ||
		    (!*go_jstr(item, "action") && !*go_jstr(item, "desktop") &&
		     !*go_jstr(item, "program") && !*go_jstr(item, "provider")))
			continue;
		if (!headed)
			go_add(rows, GO_HEADING, "", heading, "");
		headed = true;
		go_add_menu(rows, id, "");
	}
	if (depth >= 6)
		return;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(go_jstr(item, "parent"), route) || !go_shown(id) ||
		    *go_jstr(item, "action") || *go_jstr(item, "desktop") ||
		    *go_jstr(item, "program") || *go_jstr(item, "provider"))
			continue;
		g_autofree char *name = *heading ?
			g_strdup_printf("%s › %s", heading, go_jstr(item, "label")) :
			g_strdup(go_jstr(item, "label"));
		go_add_flat(rows, id, name, depth + 1);
	}
}

void go_add_children(GPtrArray *rows, const char *route)
{
	tam_jtree *menu_data = go_catalog_rows();
	if (!menu_data)
		return;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(go_jstr(item, "parent"), route) || !go_quicklaunch_shown(id))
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
	g_string_append_printf(words, " %s %s", go_leaf(id), go_jstr(item, "description"));
	tam_jtree *aliases = go_member(item, "aliases");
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
void go_add_found(GPtrArray *rows, const char *query)
{
	tam_jtree *menu_data = go_catalog_rows();
	for (size_t i = 0; go.apps && i < go.apps->len; i++) {
		struct go_app *app = g_ptr_array_index(go.apps, i);
		int score = go_score(app->label, app->words, query);
		if (score >= 0)
			go_add_app(rows, app, "Program")->score = score * 4 + 1;
	}
	if (menu_data) {
		tam_jtree_object_foreach(menu_data, id, item) {
			if (!strcmp(id, "root") || !strcmp(id, "start") ||
			    !(g_str_has_prefix(id, "quicklaunch.") ? go_quicklaunch_shown(id) : go_shown(id)) ||
			    !strcmp(go_jstr(item, "provider"), "apps"))
				continue;
			bool route = !*go_jstr(item, "action") && !*go_jstr(item, "desktop") &&
				!*go_jstr(item, "program");
			g_autofree char *path = go_path(id);
			g_autofree char *words = go_words(item, id, path);
			int score = go_score(go_jstr(item, "label"), words, query);
			if (score >= 0)
				go_add_menu(rows, id, *path ? path : go_hint(id))->score =
					score * 4 + (g_str_has_prefix(id, "quicklaunch.") ? 0 : route ? 3 : 2);
		}
	}
	g_ptr_array_sort(rows, go_compare); /* stable: equals keep their order */
	if (!rows->len)
		go_add(rows, GO_NOTE, "", "Nothing here has that name.", "");
}
