/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "about-text.h"
#include "menu-model.h"

#include <glib.h>

static void expect(tam_jtree *rows, size_t at, const char *label, const char *key,
	const char *value, const char *glyph, bool heading, bool continuation)
{
	tam_jtree *row = tam_jtree_array_get_idx(rows, at);
	g_assert_cmpstr(menu_string(row, "label"), ==, label);
	g_assert_cmpstr(menu_string(row, "key"), ==, key);
	g_assert_cmpstr(menu_string(row, "value"), ==, value);
	g_assert_cmpstr(menu_string(row, "glyph"), ==, glyph);
	g_assert_true((menu_member(row, "heading") != NULL) == heading);
	g_assert_true((menu_member(row, "continuation") != NULL) == continuation);
}

int main(void)
{
	/* Both explicit fastfetch keys and glyph-only fallback lines. */
	tam_jtree *rows = about_text_rows(
		"        \n"
		"  TREE  \033[90m┌────Hardware────┐\n"
		"   ||   \uf109 PC: EffiZen Series (Version 1.0)\n"
		"        │ ├\uf4bc: AMD Ryzen 7 5700U (16) @ 4.37 GHz\n"
		"        │ ├\U000f1104 Display: 1920x1080 in 22\"\n"
		"        │ ├\U000f1104 Display: 2560x1440 in 27\"\n"
		"        │ ├\U000f02ca: 220 GiB / 649 GiB - btrfs\n"
		"        │ ├\U000f02ca: 33 GiB / 59 GiB - ext4\n"
		"        └ └\U000f04e1 : 1.60 GiB / 56.26 GiB (3%)\n"
		"        \033[90m└────────────────┘\n"
		"        \n"
		"        \033[90m┌─Software─┐\n"
		"        │ ├\U000f02ca Disk: 10 GiB\n"
		"        │ ├\U000f0e0c: Gruvbox \033[38m●\033[37m●\033[31m●\n"
		"        │ ├\uf17c Rootstock: Arch Linux (systemd · pacman)\n"
		"        │ ├\uf489: \n");
	g_assert_cmpuint(tam_jtree_array_length(rows), ==, 12);
	expect(rows, 0, "Hardware", "", "", "", true, false);
	expect(rows, 1, "System: EffiZen Series (Version 1.0)", "System",
		"EffiZen Series (Version 1.0)", "\uf109", false, false);
	expect(rows, 2, "CPU: AMD Ryzen 7 5700U (16) @ 4.37 GHz", "CPU",
		"AMD Ryzen 7 5700U (16) @ 4.37 GHz", "\uf4bc", false, false);
	expect(rows, 3, "Display: 1920x1080 in 22\"", "Display",
		"1920x1080 in 22\"", "\U000f1104", false, false);
	expect(rows, 4, "Display: 2560x1440 in 27\"", "",
		"2560x1440 in 27\"", "", false, true);
	expect(rows, 5, "Disk: 220 GiB / 649 GiB - btrfs", "Disk",
		"220 GiB / 649 GiB - btrfs", "\U000f02ca", false, false);
	expect(rows, 6, "Disk: 33 GiB / 59 GiB - ext4", "",
		"33 GiB / 59 GiB - ext4", "", false, true);
	expect(rows, 7, "Swap: 1.60 GiB / 56.26 GiB (3%)", "Swap",
		"1.60 GiB / 56.26 GiB (3%)", "\U000f04e1", false, false);
	expect(rows, 8, "Software", "", "", "", true, false);
	/* Heading resets continuation tracking. */
	expect(rows, 9, "Disk: 10 GiB", "Disk", "10 GiB", "\U000f02ca", false, false);
	expect(rows, 10, "Theme: Gruvbox", "Theme", "Gruvbox", "\U000f0e0c", false, false);
	expect(rows, 11, "Rootstock: Arch Linux (systemd · pacman)", "Rootstock",
		"Arch Linux (systemd · pacman)", "\uf17c", false, false);
	tam_jtree_put(rows);

	/* Without fastfetch there are no boxes, logo or glyphs. */
	rows = about_text_rows("Tamlinux:  Newport Beauty 0.9.3\nKernel:    7.3.11\nNote\n\033[");
	g_assert_cmpuint(tam_jtree_array_length(rows), ==, 3);
	expect(rows, 0, "Tamlinux: Newport Beauty 0.9.3", "Tamlinux", "Newport Beauty 0.9.3", "", false, false);
	expect(rows, 1, "Kernel: 7.3.11", "Kernel", "7.3.11", "", false, false);
	expect(rows, 2, "Note", "", "Note", "", false, false);
	tam_jtree_put(rows);

	rows = about_text_rows("");
	g_assert_cmpuint(tam_jtree_array_length(rows), ==, 0);
	tam_jtree_put(rows);
	return 0;
}
