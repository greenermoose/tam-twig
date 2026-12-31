/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "clipboard-history.h"
#include <glib.h>
#include <ctype.h>
#include <limits.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { CLIPBOARD_PREVIEW_MAX = 180 };

/* ---------- formatting & search ---------- */

char *clipboard_decode_file_uri(const char *line)
{
	if (!line)
		return NULL;
	while (*line && isspace((unsigned char)*line))
		line++;
	if (!g_str_has_prefix(line, "file://"))
		return NULL;
	const char *rest = line + 7;
	if (g_str_has_prefix(rest, "localhost/"))
		rest += 9;
	if (*rest != '/')
		return NULL;
	size_t len = strlen(rest);
	while (len > 0 && isspace((unsigned char)rest[len - 1]))
		len--;
	g_autofree char *trimmed = g_strndup(rest, len);
	char *decoded = g_uri_unescape_string(trimmed, NULL);
	return decoded ? decoded : g_steal_pointer(&trimmed);
}

bool clipboard_parse_files_payload(const char *payload, bool is_gnome_copied,
	enum clipboard_file_op *op_out, char ***paths_out, size_t *count_out)
{
	if (op_out)
		*op_out = CLIPBOARD_FILE_COPY;
	if (paths_out)
		*paths_out = NULL;
	if (count_out)
		*count_out = 0;
	if (!payload || !*payload)
		return false;

	enum clipboard_file_op op = CLIPBOARD_FILE_COPY;
	bool need_header = is_gnome_copied;
	GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
	g_auto(GStrv) lines = g_strsplit(payload, "\n", -1);
	for (int i = 0; lines && lines[i]; i++) {
		char *line = g_strstrip(lines[i]);
		if (!*line || line[0] == '#')
			continue;
		if (need_header) {
			if (strcmp(line, "cut") == 0) {
				op = CLIPBOARD_FILE_CUT;
			} else if (strcmp(line, "copy") == 0) {
				op = CLIPBOARD_FILE_COPY;
			} else {
				g_ptr_array_unref(paths);
				return false;
			}
			need_header = false;
			continue;
		}
		char *p = clipboard_decode_file_uri(line);
		if (p)
			g_ptr_array_add(paths, p);
	}
	if (paths->len == 0) {
		g_ptr_array_unref(paths);
		return false;
	}
	size_t n = paths->len;
	g_ptr_array_add(paths, NULL);
	if (op_out)
		*op_out = op;
	if (count_out)
		*count_out = n;
	if (paths_out)
		*paths_out = (char **)g_ptr_array_free(paths, FALSE);
	else
		g_ptr_array_unref(paths);
	return true;
}

char *clipboard_files_format_uri_list(const struct clipboard_entry *entry)
{
	if (!entry || entry->kind != CLIPBOARD_FILES || !entry->paths || entry->path_count == 0)
		return NULL;
	GString *out = g_string_new(NULL);
	for (size_t i = 0; i < entry->path_count; i++) {
		const char *path = entry->paths[i];
		if (!path || !*path)
			continue;
		g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
		if (uri) {
			g_string_append(out, uri);
			g_string_append_c(out, '\n');
		}
	}
	if (out->len == 0) {
		g_string_free(out, TRUE);
		return NULL;
	}
	return g_string_free(out, FALSE);
}

static GPtrArray *extract_file_paths(const struct clipboard_entry *entry)
{
	GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
	if (!entry)
		return paths;
	if (entry->kind == CLIPBOARD_FILES && entry->paths) {
		for (size_t i = 0; i < entry->path_count; i++) {
			if (entry->paths[i])
				g_ptr_array_add(paths, g_strdup(entry->paths[i]));
		}
		return paths;
	}
	if (entry->kind != CLIPBOARD_TEXT || !entry->text)
		return paths;
	if (!strstr(entry->text, "file://"))
		return paths;
	g_auto(GStrv) lines = g_strsplit(entry->text, "\n", -1);
	for (int i = 0; lines && lines[i]; i++) {
		char *p = clipboard_decode_file_uri(lines[i]);
		if (p)
			g_ptr_array_add(paths, p);
	}
	return paths;
}

bool clipboard_entry_is_file_list(const struct clipboard_entry *entry)
{
	if (entry && entry->kind == CLIPBOARD_FILES && entry->path_count > 0)
		return true;
	GPtrArray *paths = extract_file_paths(entry);
	bool res = paths->len > 0;
	g_ptr_array_unref(paths);
	return res;
}

bool clipboard_entry_is_single_symlink(const struct clipboard_entry *entry)
{
	if (!entry || entry->kind != CLIPBOARD_FILES || entry->path_count != 1 || !entry->paths || !entry->paths[0])
		return false;
	struct stat st;
	return lstat(entry->paths[0], &st) == 0 && S_ISLNK(st.st_mode);
}

static void append_file_status_line(GString *s, const char *path)
{
	struct stat st;
	if (lstat(path, &st) != 0) {
		g_string_append_printf(s, "gone  %s (missing)", path);
		return;
	}
	if (S_ISLNK(st.st_mode)) {
		char target[PATH_MAX];
		ssize_t n = readlink(path, target, sizeof(target) - 1);
		if (n >= 0) {
			target[n] = '\0';
			struct stat resolved;
			bool broken = (stat(path, &resolved) != 0);
			g_string_append_printf(s, "link  %s -> %s%s", path, target,
				broken ? " (broken)" : "");
		} else {
			g_string_append_printf(s, "link  %s", path);
		}
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		g_string_append_printf(s, "dir   %s", path);
		return;
	}
	g_string_append_printf(s, "file  %s", path);
}

char *clipboard_entry_preview(const struct clipboard_entry *entry)
{
	if (!entry)
		return g_strdup("");
	if (entry->kind == CLIPBOARD_IMAGE) {
		const char *label = (g_strcmp0(entry->mime, "image/png") == 0) ? "Screenshot" : "Image";
		if (entry->captured_at && *entry->captured_at)
			return g_strdup_printf("%s from %s", label, entry->captured_at);
		return g_strdup(label);
	}
	if (entry->kind == CLIPBOARD_FILES && entry->path_count > 0 && entry->paths) {
		const char *verb = (entry->file_op == CLIPBOARD_FILE_CUT) ? "Cut" : "Copy";
		g_autofree char *first = g_path_get_basename(entry->paths[0]);
		if (entry->path_count == 1)
			return g_strdup_printf("%s · %s", verb, first);
		return g_strdup_printf("%s · %zu files (%s, …)", verb, entry->path_count, first);
	}
	GPtrArray *paths = extract_file_paths(entry);
	if (paths->len > 0) {
		char *res = (paths->len == 1)
			? g_path_get_basename(g_ptr_array_index(paths, 0))
			: g_strdup_printf("%u files", paths->len);
		g_ptr_array_unref(paths);
		return res;
	}
	g_ptr_array_unref(paths);

	GString *out = g_string_sized_new(64);
	bool in_ws = true;
	const char *p = entry->text ? entry->text : "";
	while (*p && out->len < CLIPBOARD_PREVIEW_MAX) {
		unsigned char c = (unsigned char)*p;
		if (isspace(c)) {
			if (!in_ws && out->len > 0) {
				g_string_append_c(out, ' ');
				in_ws = true;
			}
			p++;
			continue;
		}
		in_ws = false;
		const char *next = g_utf8_next_char(p);
		size_t step = (size_t)(next - p);
		if (out->len + step > CLIPBOARD_PREVIEW_MAX)
			break;
		g_string_append_len(out, p, (gssize)step);
		p = next;
	}
	while (out->len > 0 && out->str[out->len - 1] == ' ')
		g_string_truncate(out, out->len - 1);
	return g_string_free(out, FALSE);
}

char *clipboard_entry_full_text(const struct clipboard_entry *entry)
{
	if (!entry)
		return g_strdup("");
	if (entry->kind == CLIPBOARD_IMAGE)
		return clipboard_entry_preview(entry);
	if (entry->kind == CLIPBOARD_FILES && entry->paths && entry->path_count > 0) {
		GString *s = g_string_new(entry->file_op == CLIPBOARD_FILE_CUT ? "Cut to move:\n" : "Copy:\n");
		for (size_t i = 0; i < entry->path_count; i++) {
			if (i > 0)
				g_string_append_c(s, '\n');
			append_file_status_line(s, entry->paths[i]);
		}
		return g_string_free(s, FALSE);
	}
	GPtrArray *paths = extract_file_paths(entry);
	if (paths->len > 0) {
		GString *s = g_string_new(NULL);
		for (guint i = 0; i < paths->len; i++) {
			if (i > 0)
				g_string_append_c(s, '\n');
			g_string_append(s, g_ptr_array_index(paths, i));
		}
		g_ptr_array_unref(paths);
		return g_string_free(s, FALSE);
	}
	g_ptr_array_unref(paths);
	return g_strdup(entry->text ? entry->text : "");
}

bool clipboard_entry_matches(const struct clipboard_entry *entry, const char *folded_query)
{
	if (!entry)
		return false;
	if (!folded_query || !*folded_query)
		return true;
	if (entry->kind == CLIPBOARD_IMAGE) {
		g_autofree char *hay = g_strdup_printf("image screenshot %s %s",
			entry->mime ? entry->mime : "",
			entry->captured_at ? entry->captured_at : "");
		g_autofree char *folded = g_utf8_casefold(hay, -1);
		return strstr(folded, folded_query) != NULL;
	}
	if (entry->kind == CLIPBOARD_FILES && entry->paths) {
		GString *hay = g_string_new(entry->file_op == CLIPBOARD_FILE_CUT ? "file files cut move " : "file files copy ");
		for (size_t i = 0; i < entry->path_count; i++) {
			const char *p = entry->paths[i];
			if (!p)
				continue;
			struct stat st;
			if (lstat(p, &st) == 0 && S_ISLNK(st.st_mode))
				g_string_append(hay, "symlink link ");
			g_string_append(hay, p);
			g_string_append_c(hay, ' ');
		}
		g_autofree char *folded = g_utf8_casefold(hay->str, -1);
		g_string_free(hay, TRUE);
		return strstr(folded, folded_query) != NULL;
	}
	g_autofree char *preview = clipboard_entry_preview(entry);
	g_autofree char *folded_preview = g_utf8_casefold(preview, -1);
	if (strstr(folded_preview, folded_query) != NULL)
		return true;
	if (entry->text) {
		/* Limit search scan to first 8 KiB for snappy live filtering. */
		size_t len = strlen(entry->text);
		if (len > 8192)
			len = 8192;
		g_autofree char *folded = g_utf8_casefold(entry->text, (gssize)len);
		return strstr(folded, folded_query) != NULL;
	}
	return false;
}

char *clipboard_entry_first_url(const struct clipboard_entry *entry)
{
	if (!entry || entry->kind != CLIPBOARD_TEXT || !entry->text)
		return NULL;
	for (const char *p = entry->text; (p = strstr(p, "http")); p += 4) {
		size_t scheme = g_str_has_prefix(p, "https://") ? 8 : 7;
		if (scheme == 7 && !g_str_has_prefix(p, "http://"))
			continue;
		const char *end = p + scheme;
		while (*end && !isspace((unsigned char)*end) &&
		       *end != '"' && *end != '\'' && *end != '<' && *end != '>')
			end++;
		if (end > p + scheme)
			return g_strndup(p, (gsize)(end - p));
	}
	/* Bare domain like example.com/path */
	g_autofree char *trimmed = g_strstrip(g_strdup(entry->text));
	if (*trimmed && !strpbrk(trimmed, " \t\r\n\"'<>") && strchr(trimmed, '.')) {
		const char *slash = strchr(trimmed, '/');
		size_t host_len = slash ? (size_t)(slash - trimmed) : strlen(trimmed);
		const char *dot = memrchr(trimmed, '.', host_len);
		if (dot && dot > trimmed && host_len - (size_t)(dot - trimmed) >= 3) {
			bool valid = true;
			for (size_t i = 0; i < host_len; i++) {
				unsigned char c = (unsigned char)trimmed[i];
				if (!(isalnum(c) || c == '.' || c == '-')) {
					valid = false;
					break;
				}
			}
			if (valid)
				return g_strconcat("https://", trimmed, NULL);
		}
	}
	return NULL;
}
