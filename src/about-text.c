/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fastfetch draws the About message for a terminal: a logo at the left,
 * then boxes with a title, a glyph, a key and a value on each line. The menu
 * keeps structured key/value pairs and glyphs for aligned two-column display,
 * leaving continuation rows blank when consecutive entries share the same key. */
#include "about-text.h"

#include <glib.h>
#include <string.h>

enum { MAX_ROWS = 200, MAX_KEY_LEN = 24 };

static bool box_drawing(gunichar c)
{
	return c >= 0x2500 && c <= 0x257f;
}

/* Fallback key names for older fastfetch configs that emit glyph-only keys. */
static const char *glyph_key(const char *glyph)
{
	static const struct {
		const char *glyph, *key;
	} map[] = {
		{ "\uf109",       "System" },
		{ "\uf4bc",       "CPU" },
		{ "\ue266",       "GPU" },
		{ "\U000f1104",   "Display" },
		{ "\U000f02ca",   "Disk" },
		{ "\uefc5",       "Memory" },
		{ "\U000f04e1",   "Swap" },
		{ "\U000f032a",   "Tamlinux" },
		{ "\uf17c",       "Rootstock" },
		{ "\uf013",       "Kernel" },
		{ "\uf488",       "Compositor" },
		{ "\uf489",       "Terminal" },
		{ "\U000f03d6",   "Packages" },
		{ "\U000f027c",   "WM Theme" },
		{ "\U000f0e0c",   "Theme" },
		{ "\uf031",       "Font" },
		{ "\U000f199f",   "OS Age" },
		{ "\U000f1ad0",   "Uptime" },
	};
	for (size_t i = 0; i < G_N_ELEMENTS(map); i++)
		if (strcmp(glyph, map[i].glyph) == 0)
			return map[i].key;
	return "";
}

/* Colours and other terminal sequences: ESC [ ... and a final letter. */
static char *without_escapes(const char *text)
{
	GString *plain = g_string_new(NULL);
	for (const char *p = text; *p; p++) {
		if (*p != '\033') {
			g_string_append_c(plain, *p);
			continue;
		}
		if (p[1] != '[')
			continue;
		p += 2;
		while (*p && (*p < '@' || *p > '~'))
			p++;
		if (!*p)
			break;
	}
	return g_string_free(plain, FALSE);
}

/* Where the boxes start: what is left of them is the logo. */
static long box_column(char *const *lines)
{
	for (size_t i = 0; lines[i]; i++) {
		const char *corner = strstr(lines[i], "┌");
		if (corner)
			return g_utf8_pointer_to_offset(lines[i], corner);
	}
	return 0;
}

static const char *skip_drawing(const char *p)
{
	while (*p && (*p == ' ' || box_drawing(g_utf8_get_char(p))))
		p = g_utf8_next_char(p);
	return p;
}

static const char *skip_spaces(const char *p)
{
	while (*p == ' ' || *p == '\t')
		p++;
	return p;
}

/* Without the spaces, lines and colour dots that end a line. */
static char *trimmed(const char *from)
{
	const char *end = from + strlen(from);
	while (end > from) {
		const char *last = g_utf8_prev_char(end);
		gunichar c = g_utf8_get_char(last);
		if (!g_unichar_isspace(c) && !box_drawing(c) && c != 0x25cf)
			break;
		end = last;
	}
	return g_strndup(from, (size_t)(end - from));
}

static bool is_key_prefix(const char *start, const char *colon)
{
	size_t len = (size_t)(colon - start);
	if (len == 0 || len > MAX_KEY_LEN)
		return false;
	bool alpha = false;
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)start[i];
		if (g_ascii_isalpha(c))
			alpha = true;
		else if (c != ' ')
			return false;
	}
	return alpha;
}

static const char *normalize_key(const char *key)
{
	return strcmp(key, "PC") == 0 ? "System" : key;
}

static tam_jtree *add_heading(tam_jtree *rows, const char *label)
{
	tam_jtree *row = tam_jtree_new_object();
	tam_jtree_object_add(row, "label", tam_jtree_new_string(label));
	tam_jtree_object_add(row, "heading", tam_jtree_new_boolean(true));
	tam_jtree_array_add(rows, row);
	return row;
}

static void add_fact(tam_jtree *rows, const char *glyph, const char *key,
	const char *value, bool continuation)
{
	g_autofree char *label = (key && *key) ?
		g_strdup_printf("%s: %s", key, value) : g_strdup(value);
	tam_jtree *row = tam_jtree_new_object();
	tam_jtree_object_add(row, "label", tam_jtree_new_string(label));
	tam_jtree_object_add(row, "value", tam_jtree_new_string(value));
	if (continuation) {
		tam_jtree_object_add(row, "continuation", tam_jtree_new_boolean(true));
	} else {
		if (key && *key)
			tam_jtree_object_add(row, "key", tam_jtree_new_string(key));
		if (glyph && *glyph)
			tam_jtree_object_add(row, "glyph", tam_jtree_new_string(glyph));
	}
	tam_jtree_array_add(rows, row);
}

tam_jtree *about_text_rows(const char *text)
{
	tam_jtree *rows = tam_jtree_new_array();
	g_autofree char *plain = without_escapes(text);
	g_auto(GStrv) lines = g_strsplit(plain, "\n", -1);
	g_autofree char *last_key = NULL;
	long column = box_column(lines);
	for (size_t i = 0; lines[i] && tam_jtree_array_length(rows) < MAX_ROWS; i++) {
		if (g_utf8_strlen(lines[i], -1) <= column)
			continue;
		const char *line = g_utf8_offset_to_pointer(lines[i], column);
		const char *words = skip_drawing(line);
		g_autofree char *all = trimmed(words);
		if (!*all)
			continue;
		if (g_str_has_prefix(line, "┌")) {
			add_heading(rows, all);
			g_clear_pointer(&last_key, g_free);
			continue;
		}
		gunichar first = g_utf8_get_char(all);
		g_autofree char *glyph = NULL;
		g_autofree char *parsed_key = NULL;
		const char *value = all;
		if (g_unichar_type(first) == G_UNICODE_PRIVATE_USE) {
			const char *rest = g_utf8_next_char(all);
			glyph = g_strndup(all, (size_t)(rest - all));
			rest = skip_spaces(rest);
			if (*rest == ':') {
				parsed_key = g_strdup(glyph_key(glyph));
				value = skip_spaces(rest + 1);
			} else {
				const char *colon = strchr(rest, ':');
				if (colon && is_key_prefix(rest, colon)) {
					parsed_key = g_strstrip(g_strndup(rest, (size_t)(colon - rest)));
					value = skip_spaces(colon + 1);
				} else {
					parsed_key = g_strdup(glyph_key(glyph));
					value = rest;
				}
			}
		} else {
			const char *colon = strchr(all, ':');
			if (colon && is_key_prefix(all, colon)) {
				parsed_key = g_strstrip(g_strndup(all, (size_t)(colon - all)));
				value = skip_spaces(colon + 1);
			}
		}
		if (!*value)
			continue;
		const char *key = (parsed_key && *parsed_key) ? normalize_key(parsed_key) : "";
		bool continuation = *key && last_key && strcmp(key, last_key) == 0;
		add_fact(rows, glyph, key, value, continuation);
		if (!continuation) {
			g_free(last_key);
			last_key = *key ? g_strdup(key) : NULL;
		}
	}
	return rows;
}
