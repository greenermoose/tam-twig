/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/keyboard-board.c"

#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static char *locate_test_layouts_dir(void)
{
	static const char *const candidates[] = {
		"../tam-stem/src/desktop/plugins/fred.keyboard/layouts",
		"/usr/share/tamlinux/plugins/fred.keyboard/layouts",
		"/usr/lib/tamlinux/current/share/tamlinux/plugins/fred.keyboard/layouts",
		NULL
	};
	for (size_t i = 0; candidates[i]; i++) {
		g_autofree char *idx = g_build_filename(candidates[i], "index.json", NULL);
		if (g_file_test(idx, G_FILE_TEST_IS_REGULAR))
			return g_strdup(candidates[i]);
	}
	return NULL;
}

static void test_device_parsing(void)
{
	const char *sample =
		"I: Bus=0019 Vendor=0000 Product=0001 Version=0000\n"
		"N: Name=\"Power Button\"\n"
		"H: Handlers=kbd event0\n"
		"B: KEY=10000000000000 0\n"
		"\n"
		"I: Bus=0003 Vendor=17ef Product=608c Version=0111\n"
		"N: Name=\"LiteOn Lenovo Calliope USB Keyboard\"\n"
		"H: Handlers=sysrq kbd leds event5\n"
		"B: KEY=1000000000007 ff9f207ac14057ff febeffdfffefffff fffffffffffffffe\n"
		"\n"
		"I: Bus=0003 Vendor=17ef Product=608c Version=0111\n"
		"N: Name=\"LiteOn Lenovo Calliope USB Keyboard Consumer Control\"\n"
		"H: Handlers=kbd event6\n"
		"B: KEY=ffffffffffffffff ffffffffffffffff ffffffffffffffff ffffffffffffffff\n";
	struct kb_device dev;
	assert(parse_proc_devices(sample, &dev));
	assert(strcmp(dev.vendor, "17ef") == 0);
	assert(strcmp(dev.product, "608c") == 0);
	assert(strcmp(dev.bus_label, "USB") == 0);
	assert(strcmp(dev.short_name, "Lenovo Calliope") == 0);
	assert(dev.event_idx == 5);
	assert(dev.has_leds);

	const char *laptop =
		"I: Bus=0011 Vendor=0001 Product=0001 Version=ab41\n"
		"N: Name=\"AT Translated Set 2 keyboard\"\n"
		"H: Handlers=sysrq kbd leds event3\n"
		"B: KEY=402000000 3803078f800d001 feffffdfffefffff fffffffffffffffe\n";
	assert(parse_proc_devices(laptop, &dev));
	assert(strcmp(dev.bus, "0011") == 0);
	assert(strcmp(dev.bus_label, "PS/2") == 0);
	assert(dev.event_idx == 3);
}

static void test_layout_resolution_and_no_checkout_fallback(const char *src_layouts)
{
	/* With TAMLINUX_PLUGINS_DIR set to an empty dir and TAMLINUX_KEYBOARD_LAYOUTS
	 * unset, find_layouts_dir() must return NULL rather than falling back to a checkout. */
	char empty_tmpl[] = "/tmp/tam-kb-empty-XXXXXX";
	char *empty_dir = mkdtemp(empty_tmpl);
	assert(empty_dir != NULL);
	g_unsetenv("TAMLINUX_KEYBOARD_LAYOUTS");
	assert(g_setenv("TAMLINUX_PLUGINS_DIR", empty_dir, TRUE));
	assert(find_layouts_dir() == NULL);
	g_unsetenv("TAMLINUX_PLUGINS_DIR");
	rmdir(empty_dir);

	/* Explicit TAMLINUX_KEYBOARD_LAYOUTS resolves directly. */
	assert(g_setenv("TAMLINUX_KEYBOARD_LAYOUTS", src_layouts, TRUE));
	g_autofree char *found = find_layouts_dir();
	assert(found && strcmp(found, src_layouts) == 0);
	g_unsetenv("TAMLINUX_KEYBOARD_LAYOUTS");

	struct kb_board board;

	/* 1. USB vendor:product -> lenovo-calliope */
	memset(&cur_dev, 0, sizeof(cur_dev));
	g_strlcpy(cur_dev.vendor, "17ef", sizeof(cur_dev.vendor));
	g_strlcpy(cur_dev.product, "608c", sizeof(cur_dev.product));
	g_strlcpy(cur_dev.bus, "0003", sizeof(cur_dev.bus));
	g_strlcpy(cur_dev.name, "LiteOn Lenovo Calliope USB Keyboard", sizeof(cur_dev.name));
	has_dev = true;
	assert(resolve_board_from_dir(src_layouts, NULL, NULL, &board));
	assert(strcmp(board.layout_id, "lenovo-calliope") == 0);
	assert(board.exact && strcmp(board.match_kind, "usb-id") == 0);
	assert(board.cell_count > 80);
	assert(board.width_units > 18.0 && board.height_units >= 6.0);

	/* 2. Laptop system SKU + bus + name -> hp-15-f233wm-us */
	memset(&cur_dev, 0, sizeof(cur_dev));
	g_strlcpy(cur_dev.vendor, "0001", sizeof(cur_dev.vendor));
	g_strlcpy(cur_dev.product, "0001", sizeof(cur_dev.product));
	g_strlcpy(cur_dev.bus, "0011", sizeof(cur_dev.bus));
	g_strlcpy(cur_dev.name, "AT Translated Set 2 keyboard", sizeof(cur_dev.name));
	has_dev = true;
	assert(resolve_board_from_dir(src_layouts, "HP", "L0T33UA#ABA", &board));
	assert(strcmp(board.layout_id, "hp-15-f233wm-us") == 0);
	assert(board.exact && strcmp(board.match_kind, "system-sku") == 0);

	/* 3. Unknown device -> pc104-standin fallback */
	memset(&cur_dev, 0, sizeof(cur_dev));
	g_strlcpy(cur_dev.vendor, "ffff", sizeof(cur_dev.vendor));
	g_strlcpy(cur_dev.product, "ffff", sizeof(cur_dev.product));
	g_strlcpy(cur_dev.bus, "0003", sizeof(cur_dev.bus));
	g_strlcpy(cur_dev.name, "Mystery Generic Board", sizeof(cur_dev.name));
	has_dev = true;
	assert(resolve_board_from_dir(src_layouts, "Acme", "SKU-999", &board));
	assert(!board.exact && strcmp(board.match_kind, "fallback") == 0);
	assert(board.cell_count > 80);
}

static void test_binds_search_chords_and_capture(const char *src_layouts)
{
	struct kb_board board;
	g_autofree char *path = g_build_filename(src_layouts, "lenovo-calliope.json", NULL);
	assert(load_board_json(path, &board, true, "usb-id"));

	cur_board = board;
	parse_binds_text(
		"bind\tmods=Meta\tkey=q\tlocked=0\taction=close\tdesc=Close window\n"
		"bind\tmods=Meta+Shift\tkey=k\tlocked=0\taction=keys\tdesc=Keybindings\n"
		"bind\tmods=Meta\tkey=code:10\tlocked=0\taction=tag view 1\tdesc=Switch to tag 1\n"
		"bind\tmods=none\tkey=XF86AudioRaiseVolume\tlocked=0\taction=vol up\tdesc=Volume up\n"
		"bind\tmods=Meta\tkey=mouse:272\tlocked=0\taction=move\tdesc=Move window\n");
	assert(bind_count == 5);
	assert(binds[0].evdev == 16 && binds[0].on_board);  /* KEY_Q */
	assert(binds[1].evdev == 37 && binds[1].on_board);  /* KEY_K */
	assert(binds[2].evdev == 2 && binds[2].on_board);   /* KEY_1 */
	assert(binds[3].evdev == 115 && !binds[3].on_board); /* KEY_VOLUMEUP (orphan) */
	assert(binds[4].evdev == -1 && !binds[4].on_board);  /* mouse bind */

	/* Search matches description, action, compact chord, and spaced chord ("meta + q"). */
	assert(bind_matches_query(&binds[0], "close"));
	assert(bind_matches_query(&binds[0], "Meta+q"));
	assert(bind_matches_query(&binds[0], "meta + q"));
	assert(bind_matches_query(&binds[1], "meta + shift + k"));
	assert(bind_matches_query(&binds[3], "volume"));
	assert(!bind_matches_query(&binds[0], "screenshot"));

	/* Find Q cell, dead Fn cell, and LED cell to check marking and tooltips. */
	const struct kb_cell *q_cell = NULL, *dead_cell = NULL, *led_cell = NULL;
	for (size_t i = 0; i < cur_board.cell_count; i++) {
		if (cur_board.cells[i].code == 16)
			q_cell = &cur_board.cells[i];
		else if (cur_board.cells[i].is_dead)
			dead_cell = &cur_board.cells[i];
		else if (cur_board.cells[i].is_led)
			led_cell = &cur_board.cells[i];
	}
	assert(q_cell && cell_is_bound(q_cell));
	assert(cell_is_marked(q_cell, "meta + q"));
	assert(!cell_is_marked(q_cell, "volume"));

	g_autofree char *q_tip = cell_tooltip_text(q_cell);
	assert(q_tip && strstr(q_tip, "Meta+q") && strstr(q_tip, "Close window"));
	assert(dead_cell != NULL);
	g_autofree char *dead_tip = cell_tooltip_text(dead_cell);
	assert(dead_tip && strstr(dead_tip, "Firmware-local"));
	assert(led_cell != NULL && cell_tooltip_text(led_cell) == NULL);

	/* Chord readback formatting and exact bind matching. */
	char chord[128];
	format_pressed_chord(ATOM_MOD_META, 16, "q", chord, sizeof(chord));
	assert(strcmp(chord, "Meta + Q") == 0);
	const struct kb_bind *hit = find_exact_bind(ATOM_MOD_META, 16);
	assert(hit && strcmp(hit->desc, "Close window") == 0);

	format_pressed_chord(ATOM_MOD_META | ATOM_MOD_SHIFT, 37, "k", chord, sizeof(chord));
	assert(strcmp(chord, "Meta + Shift + K") == 0);
	hit = find_exact_bind(ATOM_MOD_META | ATOM_MOD_SHIFT, 37);
	assert(hit && strcmp(hit->desc, "Keybindings") == 0);

	assert(find_exact_bind(ATOM_MOD_CTRL, 16) == NULL);

	/* Capture mode state transitions and Esc release (without live Wayland win). */
	struct kb_panel_view view;
	memset(&view, 0, sizeof(view));
	view.hover_idx = view.selected_idx = view.pressed_code = -1;
	open_panel = &view;

	/* Esc when capture is off returns false (lets popup close). */
	assert(!kb_key_filter(NULL, ATOM_KEY_ESC, 0, "Escape", true, NULL));

	/* Turning capture on consumes keys and records chord readback. */
	set_capture_mode(true);
	assert(view.capture_on);
	assert(kb_key_filter(NULL, 16, ATOM_MOD_META, "q", true, NULL));
	assert(view.held[16] && view.has_pressed_chord);
	assert(strcmp(view.pressed_chord, "Meta + Q") == 0);
	assert(kb_key_filter(NULL, 16, ATOM_MOD_META, "q", false, NULL));
	assert(!view.held[16]);

	/* Plain Esc leaves capture mode and consumes the key so the panel stays open. */
	assert(kb_key_filter(NULL, ATOM_KEY_ESC, 0, "Escape", true, NULL));
	assert(!view.capture_on);
	/* Second Esc now returns false so the popup can close. */
	assert(!kb_key_filter(NULL, ATOM_KEY_ESC, 0, "Escape", true, NULL));

	open_panel = NULL;
}

int main(void)
{
	g_autofree char *src_layouts = locate_test_layouts_dir();
	assert(src_layouts != NULL);
	test_device_parsing();
	test_layout_resolution_and_no_checkout_fallback(src_layouts);
	test_binds_search_chords_and_capture(src_layouts);
	puts("keyboard-board: ok");
	return 0;
}
