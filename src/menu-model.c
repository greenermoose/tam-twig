/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "menu-model.h"
#include <tam.h>

#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { FILE_BYTES = 262144, MAX_ROWS = 2048, MAX_DEPTH = 32 };

G_DEFINE_AUTOPTR_CLEANUP_FUNC(tam_jtree, tam_jtree_put)

struct source {
	char *path;
	struct stat stamp;
	bool seen, missing, valid;
	tam_jtree *document;
};

struct menu_model {
	struct source defaults, extension;
	tam_jtree *rows;
	unsigned revision;
	bool sources_merged;
};

tam_jtree *menu_member(tam_jtree *object, const char *key)
{
	tam_jtree *value = NULL;
	tam_jtree_object_get_ex(object, key, &value);
	return value;
}

const char *menu_string(tam_jtree *object, const char *key)
{
	tam_jtree *value = menu_member(object, key);
	return tam_jtree_is_type(value, TAM_JTREE_STRING) ? tam_jtree_get_string(value) : "";
}

/* Remove comments and trailing commas outside quoted strings before strict JSON parsing. */
static bool strip_jsonc(char *bytes)
{
	bool quoted = false;
	for (char *p = bytes; *p; p++) {
		if (quoted && *p == '\\' && p[1]) {
			p++;
		} else if (*p == '"') {
			quoted = !quoted;
		} else if (!quoted && p[0] == '/' && p[1] == '/') {
			while (*p && *p != '\n' && *p != '\r')
				*p++ = ' ';
			if (!*p)
				break;
		} else if (!quoted && p[0] == '/' && p[1] == '*') {
			char *end = strstr(p + 2, "*/");
			if (!end)
				return false;
			memset(p, ' ', (size_t)(end + 2 - p));
			p = end + 1;
		}
	}
	if (quoted)
		return false;
	char previous = 0;
	for (char *p = bytes; *p; p++) {
		if (quoted && *p == '\\' && p[1]) {
			p++;
			continue;
		}
		if (*p == '"')
			quoted = !quoted;
		if (!quoted && *p == ',' && previous && !strchr("{[,:", previous)) {
			const char *next = p + 1;
			while (g_ascii_isspace(*next))
				next++;
			if (*next == '}' || *next == ']')
				*p = ' ';
		}
		if (!g_ascii_isspace(*p))
			previous = *p;
	}
	return true;
}

static bool valid_id(const char *id)
{
	if (!*id || strlen(id) > 256)
		return false;
	const char *part = id;
	for (const char *p = id;; p++) {
		if (*p == '.' || !*p) {
			size_t n = (size_t)(p - part);
			if (!n || (n == 9 && !strncmp(part, "__proto__", n)) ||
			    (n == 11 && !strncmp(part, "constructor", n)) ||
			    (n == 9 && !strncmp(part, "prototype", n)))
				return false;
			if (!*p)
				return true;
			part = p + 1;
		} else if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_') {
			return false;
		}
	}
}

static bool valid_string(tam_jtree *value, size_t limit)
{
	return tam_jtree_is_type(value, TAM_JTREE_STRING) &&
		(size_t)tam_jtree_get_string_len(value) <= limit &&
		strlen(tam_jtree_get_string(value)) == (size_t)tam_jtree_get_string_len(value);
}

bool menu_desktop_id(const char *id)
{
	return id && *id && *id != '-' && !strpbrk(id, "/\r\n\t") &&
		g_str_has_suffix(id, ".desktop") && strlen(id) > strlen(".desktop");
}

static bool valid_row(const char *id, tam_jtree *row)
{
	static const char *const fields[] = {
		"parent", "icon", "iconFont", "label", "title", "target", "description",
		"action", "desktop", "provider", "when", "checked", NULL
	};
	if (!valid_id(id) || !tam_jtree_is_type(row, TAM_JTREE_OBJECT))
		return false;
	tam_jtree_object_foreach(row, field, value) {
		if (strcmp(field, "aliases") == 0 && tam_jtree_is_type(value, TAM_JTREE_ARRAY)) {
			size_t count = tam_jtree_array_length(value);
			if (count > 32)
				return false;
			for (size_t i = 0; i < count; i++)
				if (!valid_string(tam_jtree_array_get_idx(value, i), 256))
					return false;
		} else if (strcmp(field, "aliases") == 0) {
			if (!valid_string(value, 256))
				return false;
		} else if (strcmp(field, "capture") == 0) {
			if (!tam_jtree_is_type(value, TAM_JTREE_BOOL))
				return false;
		} else if (!g_strv_contains(fields, field) || !valid_string(value, 16384)) {
			return false;
		}
	}
	const char *parent = menu_string(row, "parent"), *target = menu_string(row, "target");
	const char *desktop = menu_string(row, "desktop");
	return (!*parent || valid_id(parent)) && (!*target || valid_id(target)) &&
		(!*desktop || menu_desktop_id(desktop)) &&
		(*target != 0) + (*menu_string(row, "action") != 0) +
		(*menu_string(row, "provider") != 0) + (*desktop != 0) <= 1;
}

static tam_jtree *document_rows(tam_jtree *document)
{
	tam_jtree *rows;
	return tam_jtree_object_get_ex(document, "items", &rows) ? rows : document;
}

static tam_jtree *parse_source(char *bytes, size_t len)
{
	if (memchr(bytes, 0, len) || !strip_jsonc(bytes))
		return NULL;
	tam_jtree *doc = tam_jtree_parse_n(bytes, len, MAX_DEPTH + 1);
	tam_jtree *rows = document_rows(doc);
	bool valid = tam_jtree_is_type(rows, TAM_JTREE_OBJECT) &&
		tam_jtree_object_length(rows) <= MAX_ROWS;
	if (valid) {
		tam_jtree_object_foreach(rows, id, row) {
			if (!valid_row(id, row)) {
				valid = false;
				break;
			}
		}
	}
	if (valid)
		return doc;
	tam_jtree_put(doc);
	return NULL;
}

static bool refresh_source(struct source *source)
{
	if (!source->path)
		return false;
	int fd = open(source->path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		bool missing = errno == ENOENT || errno == ENOTDIR;
		if (!source->seen && !source->missing && !missing)
			fprintf(stderr, "tam-dock: cannot read menu source %s\n", source->path);
		source->missing = true;
		return false;
	}
	struct stat stamp, after;
	if (fstat(fd, &stamp) != 0 ||
	    (source->seen && !source->missing && tam_fs_unchanged(&stamp, &source->stamp))) {
		close(fd);
		return false;
	}
	source->seen = true;
	source->missing = false;
	source->stamp = stamp;
	g_autofree char *bytes = g_malloc(FILE_BYTES + 2);
	size_t len = 0;
	bool valid = S_ISREG(stamp.st_mode) && stamp.st_size <= FILE_BYTES;
	while (valid && len <= FILE_BYTES) {
		ssize_t n = read(fd, bytes + len, FILE_BYTES + 1 - len);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			valid = n == 0;
			break;
		}
		len += (size_t)n;
	}
	valid = valid && len <= FILE_BYTES && fstat(fd, &after) == 0 && tam_fs_unchanged(&stamp, &after);
	close(fd);
	bytes[len] = 0;
	tam_jtree *doc = valid ? parse_source(bytes, len) : NULL;
	source->valid = doc != NULL;
	if (!doc) {
		fprintf(stderr, "tam-dock: retaining last valid menu source after invalid read of %s\n",
			source->path);
		return false;
	}
	tam_jtree_put(source->document);
	source->document = doc;
	return true;
}

static char *source_parent(const char *id, tam_jtree *row)
{
	if (!strcmp(id, "root"))
		return g_strdup("");
	if (menu_member(row, "parent"))
		return g_strdup(menu_string(row, "parent"));
	const char *dot = strrchr(id, '.');
	return dot ? g_strndup(id, (size_t)(dot - id)) : g_strdup("root");
}

static bool source_quicklaunch_child(tam_jtree *rows, const char *id, int depth)
{
	tam_jtree *row = menu_member(rows, id);
	if (!row || depth >= MAX_DEPTH)
		return false;
	g_autofree char *parent = source_parent(id, row);
	return !strcmp(parent, "quicklaunch") || source_quicklaunch_child(rows, parent, depth + 1);
}

static void copy_rows(tam_jtree *dst, tam_jtree *src, bool skip_quicklaunch)
{
	if (!src)
		return;
	tam_jtree_object_foreach(src, id, row) {
		if (skip_quicklaunch && source_quicklaunch_child(src, id, 0))
			continue;
		tam_jtree *entry = menu_member(dst, id);
		if (!entry) {
			entry = tam_jtree_new_object();
			tam_jtree_object_add(dst, id, entry);
		}
		tam_jtree_object_foreach(row, key, value) {
			tam_jtree_object_add(entry, key, tam_jtree_get(value));
		}
	}
}

static bool is_menu(tam_jtree *row)
{
	return row && !*menu_string(row, "action") && !*menu_string(row, "target") &&
		!*menu_string(row, "desktop");
}

static bool valid_tree(tam_jtree *rows)
{
	if (tam_jtree_object_length(rows) > MAX_ROWS ||
	    !is_menu(menu_member(rows, "root")) || *menu_string(menu_member(rows, "root"), "provider"))
		return false;
	tam_jtree_object_foreach(rows, id, row) {
		if (!valid_row(id, row))
			return false;
		if (strcmp(id, "root") == 0)
			continue;
		const char *target = menu_string(row, "target");
		if (!is_menu(menu_member(rows, menu_string(row, "parent"))) ||
		    (*target && !is_menu(menu_member(rows, target))))
			return false;
		for (int follow_links = 0; follow_links <= 1; follow_links++) {
			const char *node = id;
			for (int depth = 0; strcmp(node, "root") != 0; depth++) {
				tam_jtree *entry = menu_member(rows, node);
				if (!entry || depth >= MAX_DEPTH)
					return false;
				const char *link = menu_string(entry, "target");
				node = follow_links && *link ? link : menu_string(entry, "parent");
			}
		}
	}
	return true;
}

struct menu_model *menu_model_new(const char *defaults, const char *extension)
{
	struct menu_model *model = g_new0(struct menu_model, 1);
	model->defaults.path = g_strdup(defaults);
	model->extension.path = g_strdup(extension);
	return model;
}

void menu_model_free(struct menu_model *model)
{
	if (!model)
		return;
	tam_jtree_put(model->rows);
	tam_jtree_put(model->defaults.document);
	tam_jtree_put(model->extension.document);
	g_free(model->defaults.path);
	g_free(model->extension.path);
	g_free(model);
}

static tam_jtree *merge_rows(tam_jtree *defaults, tam_jtree *extension)
{
	tam_jtree *next = tam_jtree_new_object();
	copy_rows(next, defaults, menu_member(extension, "quicklaunch") != NULL);
	copy_rows(next, extension, false);
	if (!menu_member(next, "root"))
		tam_jtree_object_add(next, "root", tam_jtree_new_object());
	tam_jtree_object_foreach(next, id, row) {
		bool root = strcmp(id, "root") == 0;
		if (root || !menu_member(row, "parent")) {
			g_autofree char *parent = source_parent(id, row);
			tam_jtree_object_add(row, "parent", tam_jtree_new_string(parent));
		}
		if (!*menu_string(row, "label"))
			tam_jtree_object_add(row, "label", tam_jtree_new_string(root ? "Go" : id));
	}
	if (!valid_tree(next)) {
		tam_jtree_put(next);
		return NULL;
	}
	return next;
}

bool menu_model_refresh(struct menu_model *model)
{
	bool changed = refresh_source(&model->defaults);
	changed |= refresh_source(&model->extension);
	if (!changed || !model->defaults.document)
		return false;
	tam_jtree *next = merge_rows(document_rows(model->defaults.document),
		document_rows(model->extension.document));
	model->sources_merged = next != NULL;
	if (!next) {
		fputs("tam-dock: retaining last valid merged menu after invalid edit\n", stderr);
		return false;
	}
	tam_jtree_put(model->rows);
	model->rows = next;
	model->revision++;
	return true;
}

tam_jtree *menu_model_rows(const struct menu_model *model)
{
	return model->rows;
}

unsigned menu_model_revision(const struct menu_model *model)
{
	return model->revision;
}

static bool source_current(const struct source *source)
{
	struct stat stamp;
	if (stat(source->path, &stamp) == 0)
		return source->valid && !source->missing && tam_fs_unchanged(&stamp, &source->stamp);
	return errno == ENOENT && !source->seen;
}

/* Owning the Quick Launch tree in the extension also lets it be empty. */
static void materialize_shortcuts(tam_jtree *extension, tam_jtree *catalog)
{
	if (menu_member(extension, "quicklaunch"))
		return;
	tam_jtree_object_foreach(catalog, id, row) {
		if (menu_descendant(catalog, id, "quicklaunch"))
			tam_jtree_object_del(extension, id);
	}
	tam_jtree_object_add(extension, "quicklaunch", tam_jtree_new_object());
	tam_jtree_object_foreach(catalog, id, row) {
		if (menu_descendant(catalog, id, "quicklaunch"))
			tam_jtree_object_add(extension, id, tam_jtree_clone(row));
	}
}

const char *menu_model_save_shortcut(struct menu_model *model, unsigned revision,
	const struct menu_shortcut_edit *edit)
{
	if (!model->extension.path)
		return "Quick Launch has no writable menu extension.";
	if (revision != model->revision || !model->sources_merged ||
	    !source_current(&model->defaults) || !source_current(&model->extension))
		return "The menu configuration changed or is invalid. Reopen the editor to try again.";
	tam_jtree *catalog = model->rows;
	if (!is_menu(menu_member(catalog, "quicklaunch")))
		return "Quick Launch is unavailable in this menu configuration.";
	if (edit->id && !menu_descendant(catalog, edit->id, "quicklaunch"))
		return "This item is no longer in Quick Launch.";
	if (!edit->id && (!edit->label || !edit->field))
		return "Choose what the new shortcut should open.";
	g_autofree char *label = edit->label ? g_strstrip(g_strdup(edit->label)) : NULL;
	if (label && (!*label || !g_utf8_validate(label, -1, NULL) || strlen(label) > 16384))
		return "Enter a valid name for the shortcut.";
	if (edit->field) {
		const char *value = edit->destination;
		if (!value || !*value || !g_utf8_validate(value, -1, NULL) || strlen(value) > 16384)
			return "Enter a valid shortcut destination.";
		if (!strcmp(edit->field, "action")) {
			if (value[strspn(value, " \t\r\n")] == '\0')
				return "Enter a command for the shortcut.";
		} else if (!strcmp(edit->field, "desktop")) {
			if (!menu_desktop_id(value))
				return "Choose an installed app for the shortcut.";
		} else if (strcmp(edit->field, "target") || !valid_id(value) ||
		           !is_menu(menu_member(catalog, value))) {
			return "Enter the ID of an existing menu.";
		}
	}

	g_autoptr(tam_jtree) doc = model->extension.document ?
		tam_jtree_clone(model->extension.document) : tam_jtree_new_object();
	tam_jtree *extension = document_rows(doc);
	materialize_shortcuts(extension, catalog);
	if (!label) {
		tam_jtree_object_foreach(catalog, id, row) {
			if (!strcmp(id, edit->id) || menu_descendant(catalog, id, edit->id))
				tam_jtree_object_del(extension, id);
		}
	} else {
		g_autofree char *new_id = NULL;
		tam_jtree *item;
		if (edit->id) {
			item = menu_member(extension, edit->id);
			if (!item)
				return "This item could not be copied into the menu extension.";
		} else {
			g_autofree char *uuid = g_uuid_string_random();
			new_id = g_strconcat("quicklaunch.", uuid, NULL);
			item = tam_jtree_new_object();
			tam_jtree_object_add(extension, new_id, item);
		}
		tam_jtree_object_add(item, "label", tam_jtree_new_string(label));
		if (edit->field)
			tam_jtree_object_add(item, edit->field, tam_jtree_new_string(edit->destination));
	}
	g_autoptr(tam_jtree) merged = merge_rows(document_rows(model->defaults.document), extension);
	if (!merged)
		return "This change would break a menu link. Check which shortcuts use this menu.";
	const char *json = tam_jtree_format(doc, TAM_JTREE_PRETTY);
	if (!json || strlen(json) >= FILE_BYTES)
		return "The menu extension is too large to save.";
	g_autofree char *directory = g_path_get_dirname(model->extension.path);
	if (!tam_fs_mkdir_p(directory, 0700))
		return "Could not create the menu configuration folder.";
	g_autofree char *lock_path = g_strconcat(model->extension.path, ".lock", NULL);
	int lock = tam_fs_lock(lock_path, 0);
	if (lock < 0)
		return "Could not lock the menu extension. Check its permissions or try again.";
	if (!source_current(&model->defaults) || !source_current(&model->extension)) {
		tam_fs_unlock(lock);
		return "The menu configuration changed during the save. Reopen the editor to try again.";
	}
	g_autofree char *content = g_strconcat(json, "\n", NULL);
	int result = tam_fs_write_atomic(model->extension.path, content, strlen(content),
		TAM_FS_KEEP_MODE, 0600);
	if (result > 0)
		g_printerr("tam-dock: could not sync menu extension directory: %s\n", g_strerror(errno));
	tam_fs_unlock(lock);
	if (result < 0)
		return "Could not write the menu extension. Check its permissions and try again.";
	return NULL;
}

static char *route_key(const char *value)
{
	char *key = g_utf8_casefold(value, -1);
	for (char *p = key; *p; p++)
		if (*p == '_')
			*p = '-';
	return key;
}

static bool alias_matches(tam_jtree *aliases, const char *key)
{
	if (tam_jtree_is_type(aliases, TAM_JTREE_STRING)) {
		g_autofree char *alias = route_key(tam_jtree_get_string(aliases));
		return *alias && strcmp(alias, key) == 0;
	}
	if (!tam_jtree_is_type(aliases, TAM_JTREE_ARRAY))
		return false;
	for (size_t i = 0; i < tam_jtree_array_length(aliases); i++) {
		g_autofree char *alias = route_key(tam_jtree_get_string(tam_jtree_array_get_idx(aliases, i)));
		if (*alias && strcmp(alias, key) == 0)
			return true;
	}
	return false;
}

const char *menu_resolve(tam_jtree *rows, const char *input)
{
	g_autofree char *key = route_key(input);
	if (!*key || !strcmp(key, "go") || !strcmp(key, "menu"))
		return "root";
	if (!rows) {
		if (!strcmp(key, "apps"))
			return "apps";
		if (!strcmp(key, "start"))
			return "start";
		if (!strcmp(key, "quicklaunch"))
			return "quicklaunch";
		return "root";
	}
	/* Resolve real IDs before aliases. Return keys owned by the catalog. */
	{
		const char *exact = menu_member(rows, input) ? input : key;
		tam_jtree_object_foreach(rows, id, row) {
			(void)row;
			if (strcmp(id, exact) == 0)
				return id;
		}
	}
	tam_jtree_object_foreach(rows, id, row) {
		if (alias_matches(menu_member(row, "aliases"), key))
			return id;
	}
	return "root";
}

bool menu_descendant(tam_jtree *rows, const char *id, const char *parent)
{
	for (int depth = 0; depth < MAX_DEPTH; depth++) {
		id = menu_string(menu_member(rows, id), "parent");
		if (!*id)
			return false;
		if (strcmp(id, parent) == 0)
			return true;
	}
	return false;
}

static void append_search_token(GString *text, const char *value)
{
	g_string_append_c(text, ' ');
	for (const char *p = value; *p; p++)
		g_string_append_c(text, strchr("._-", *p) ? ' ' : *p);
}

bool menu_matches(tam_jtree *row, const char *id, const char *label, const char *query)
{
	if (!*query)
		return true;
	GString *name = g_string_new(label);
	const char *leaf = strrchr(id, '.');
	append_search_token(name, leaf ? leaf + 1 : id);
	tam_jtree *aliases = menu_member(row, "aliases");
	if (tam_jtree_is_type(aliases, TAM_JTREE_STRING))
		append_search_token(name, tam_jtree_get_string(aliases));
	else if (tam_jtree_is_type(aliases, TAM_JTREE_ARRAY))
		for (size_t i = 0; i < tam_jtree_array_length(aliases); i++)
			append_search_token(name, tam_jtree_get_string(tam_jtree_array_get_idx(aliases, i)));
	g_autofree char *joined = g_string_free(name, FALSE);
	g_autofree char *folded = g_utf8_casefold(joined, -1);
	g_autofree char *description = g_utf8_casefold(menu_string(row, "description"), -1);
	g_auto(GStrv) words = g_strsplit_set(description, " \t\n\r", -1);
	g_auto(GStrv) terms = g_strsplit_set(query, " \t\n\r", -1);
	for (size_t i = 0; terms[i]; i++)
		if (*terms[i] && !strstr(folded, terms[i]) &&
		    !g_strv_contains((const char *const *)words, terms[i]))
			return false;
	return true;
}

static bool visible(tam_jtree *rows, tam_jtree *guards, const char *id, int depth, GHashTable *seen)
{
	tam_jtree *row = menu_member(rows, id);
	tam_jtree *result = menu_member(guards, id);
	if (!row || (result && !tam_jtree_get_boolean(result)))
		return false;
	if (*menu_string(row, "action") || *menu_string(row, "desktop") ||
	    *menu_string(row, "provider") || !strcmp(id, "start") || !strcmp(id, "quicklaunch"))
		return true;
	if (depth >= MAX_DEPTH || !g_hash_table_add(seen, (void *)id))
		return false;
	const char *target = menu_string(row, "target");
	if (!*target)
		target = id;
	tam_jtree_object_foreach(rows, child, item) {
		if (!strcmp(menu_string(item, "parent"), target) && visible(rows, guards, child, depth + 1, seen))
			return true;
	}
	return false;
}

bool menu_visible(tam_jtree *rows, tam_jtree *guards, const char *id)
{
	g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
	return rows && visible(rows, guards, id, 0, seen);
}
