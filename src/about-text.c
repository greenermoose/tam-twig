/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fastfetch draws the About message for a terminal: a logo at the left,
 * then boxes with a title, a glyph and a value on each line. The menu has
 * headings and glyphs of its own, so keep the words and drop the drawing. */
#include "about-text.h"

#include <glib.h>
#include <string.h>

enum { MAX_ROWS = 200 };

static bool box_drawing(gunichar c)
{
	return c >= 0x2500 && c <= 0x257f;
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

static tam_jtree *add_row(tam_jtree *rows, const char *label)
{
	tam_jtree *row = tam_jtree_new_object();
	tam_jtree_object_add(row, "label", tam_jtree_new_string(label));
	tam_jtree_array_add(rows, row);
	return row;
}

tam_jtree *about_text_rows(const char *text)
{
	tam_jtree *rows = tam_jtree_new_array();
	g_autofree char *plain = without_escapes(text);
	g_auto(GStrv) lines = g_strsplit(plain, "\n", -1);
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
			tam_jtree_object_add(add_row(rows, all), "heading", tam_jtree_new_boolean(true));
			continue;
		}
		gunichar first = g_utf8_get_char(all);
		if (g_unichar_type(first) != G_UNICODE_PRIVATE_USE) {
			add_row(rows, all);
			continue;
		}
		/* A glyph with a name, "X PC: value", or alone, "X: value". */
		const char *rest = g_utf8_next_char(all);
		g_autofree char *glyph = g_strndup(all, (size_t)(rest - all));
		while (*rest == ' ')
			rest++;
		if (*rest == ':')
			rest++;
		while (*rest == ' ')
			rest++;
		if (*rest)
			tam_jtree_object_add(add_row(rows, rest), "glyph", tam_jtree_new_string(glyph));
	}
	return rows;
}
