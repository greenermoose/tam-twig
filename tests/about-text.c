/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "about-text.h"
#include "menu-model.h"

#include <glib.h>

static void expect(tam_jtree *rows, size_t at, const char *label, const char *glyph, bool heading)
{
	tam_jtree *row = tam_jtree_array_get_idx(rows, at);
	g_assert_cmpstr(menu_string(row, "label"), ==, label);
	g_assert_cmpstr(menu_string(row, "glyph"), ==, glyph);
	g_assert_true((menu_member(row, "heading") != NULL) == heading);
}

int main(void)
{
	/* As tam-launch-about --print writes it, with a logo beside the boxes. */
	tam_jtree *rows = about_text_rows(
		"        \n"
		"  TREE  \033[90m┌────Hardware────┐\n"
		"   ||   \uf109 PC: EffiZen Series (Version 1.0)\n"
		"        │ ├\uf4bc: AMD Ryzen 7 5700U (16) @ 4.37 GHz\n"
		"        └ └\U000f04e1 : 1.60 GiB / 56.26 GiB (3%)\n"
		"        \033[90m└────────────────┘\n"
		"        \n"
		"        \033[90m┌─Age / Uptime / Update─┐\n"
		"        │ ├\U000f0e0c: Gruvbox \033[38m●\033[37m●\033[31m●\n"
		"        │ ├\uf17c Rootstock: Arch Linux (systemd · pacman)\n"
		"        │ ├\uf489: \n");
	g_assert_cmpuint(tam_jtree_array_length(rows), ==, 7);
	expect(rows, 0, "Hardware", "", true);
	expect(rows, 1, "PC: EffiZen Series (Version 1.0)", "\uf109", false);
	expect(rows, 2, "AMD Ryzen 7 5700U (16) @ 4.37 GHz", "\uf4bc", false);
	expect(rows, 3, "1.60 GiB / 56.26 GiB (3%)", "\U000f04e1", false);
	expect(rows, 4, "Age / Uptime / Update", "", true);
	expect(rows, 5, "Gruvbox", "\U000f0e0c", false);
	expect(rows, 6, "Rootstock: Arch Linux (systemd · pacman)", "\uf17c", false);
	tam_jtree_put(rows);

	/* Without fastfetch there are no boxes, logo or glyphs. */
	rows = about_text_rows("Tamlinux:  Newport Beauty 0.9.3\nKernel:    7.3.11\n\033[");
	g_assert_cmpuint(tam_jtree_array_length(rows), ==, 2);
	expect(rows, 0, "Tamlinux:  Newport Beauty 0.9.3", "", false);
	expect(rows, 1, "Kernel:    7.3.11", "", false);
	tam_jtree_put(rows);

	rows = about_text_rows("");
	g_assert_cmpuint(tam_jtree_array_length(rows), ==, 0);
	tam_jtree_put(rows);
	return 0;
}
