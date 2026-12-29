/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "clipboard-history.h"
#include <glib.h>
#include <ctype.h>
#include <string.h>

enum { CLIPBOARD_PREVIEW_MAX = 180 };

/* ---------- formatting & search ---------- */

static char *decode_file_uri(const char *line)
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

static GPtrArray *extract_file_paths(const struct clipboard_entry *entry)
{
	GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
	if (!entry || entry->kind != CLIPBOARD_TEXT || !entry->text)
		return paths;
	if (!strstr(entry->text, "file://"))
		return paths;
	g_auto(GStrv) lines = g_strsplit(entry->text, "\n", -1);
	for (int i = 0; lines && lines[i]; i++) {
		char *p = decode_file_uri(lines[i]);
		if (p)
			g_ptr_array_add(paths, p);
	}
	return paths;
}

bool clipboard_entry_is_file_list(const struct clipboard_entry *entry)
{
	GPtrArray *paths = extract_file_paths(entry);
	bool res = paths->len > 0;
	g_ptr_array_unref(paths);
	return res;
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
