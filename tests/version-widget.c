/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/components-panel.c"
#include "version-widget.h"

#include <atom/atom.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

static void check(char *actual, const char *expected)
{
	g_assert_cmpstr(actual, ==, expected);
	g_free(actual);
}

static void noop_cb(atom_widget *w, void *data)
{
	(void)w;
	(void)data;
}

static void write_file(const char *path, const char *body)
{
	g_assert_true(g_file_set_contents(path, body, -1, NULL));
}

static void unexpected_close(void)
{
	g_error("the component panel closed unexpectedly");
}

static void check_components(const char *dir)
{
	g_autofree char *path = g_build_filename(dir, "components.json", NULL);
	write_file(path, "{\"version\":\"0.9.4\",\"components\":["
		"{\"name\":\"Tamlinux\",\"version\":\"0.9.4\",\"more\":false},"
		"{\"name\":\"tam-pane\",\"version\":\"0.9.35\",\"more\":false,"
		"\"about\":\"The desktop: windows, workspaces, displays and keys.\"},"
		"{\"name\":\"tam-lets\",\"version\":\"0.4.4\",\"more\":true},"
		"{\"name\":\"tam knowledge\",\"version\":\"0.191.3\"}]}");
	g_setenv("TAM_DOCK_COMPONENTS", path, true);
	for (int pass = 0; pass < 2; pass++) {
		atom_widget *win = atom_win_offscreen(800, 600, 120);
		atom_widget *col = atom_box_add(win, ATOM_VERTICAL);
		atom_expand(col, 1, 1);
		g_assert_true(components_panel(col, win, "0.9.4", 500, unexpected_close, NULL, NULL));
		g_assert_nonnull(atom_win_render(win));
		g_assert_true(ui.system_open);
		g_assert_false(ui.apps_open);
		g_assert_nonnull(ui.system_heading);
		g_assert_nonnull(ui.apps_heading);
		g_assert_cmpint(ui.entries[0].section, ==, SEC_TAMLINUX);
		g_assert_cmpint(ui.entries[1].section, ==, SEC_TAMLINUX);
		g_assert_cmpint(ui.entries[2].section, ==, SEC_SYSTEM);
		g_assert_cmpint(ui.entries[3].section, ==, SEC_APPS);
		g_assert_true(ui.entries[2].visible);
		g_assert_false(ui.entries[3].visible);
		struct atom_canvas_input toggle_apps = { .type = ATOM_CANVAS_PRESS,
			.button = ATOM_POINTER_LEFT, .inside = true };
		g_assert_true(components_heading_input(
		    ui.apps_heading, &toggle_apps, GINT_TO_POINTER(SEC_APPS)));
		g_assert_true(ui.apps_open);
		g_assert_true(ui.entries[3].visible);
		g_assert_true(components_heading_input(
		    ui.apps_heading, &toggle_apps, GINT_TO_POINTER(SEC_APPS)));
		g_assert_false(ui.apps_open);
		g_assert_false(ui.entries[3].visible);
		g_assert_false(ui.reading);
		g_assert_nonnull(guide.toggle);
		g_assert_cmpint(guide.split, >, 0);
		struct atom_canvas_input click = { .type = ATOM_CANVAS_PRESS,
			.button = ATOM_POINTER_LEFT, .x = guide.split + 2, .inside = true };
		g_assert_true(toggle_input(guide.toggle, &click, NULL));
		click.type = ATOM_CANVAS_RELEASE;
		g_assert_true(toggle_input(guide.toggle, &click, NULL));
		g_assert_true(ui.reading);
		char text[80];
		components_panel_point(1, text, sizeof(text));
		g_assert_cmpstr(text, ==, "User Guide 0.191.3");
		g_assert_null(guide.toggle);
		components_panel_point(2, text, sizeof(text));
		g_assert_true(ui.reading);
		g_assert_nonnull(guide.toggle);
		g_assert_true(guide_key(ATOM_KEY_G, ATOM_MOD_CTRL));
		g_assert_false(ui.reading);
		atom_entry_text_set(ui.find, "Wayland compositor");
		g_assert_true(guide.searching);
		g_assert_cmpuint(guide.hits, ==, 1);
		g_assert_cmpuint(guide.first, ==, 2);
		atom_entry_text_set(ui.find, "wifi");
		g_assert_cmpuint(guide.hits, ==, 0);
		g_assert_nonnull(atom_win_render(win));
		atom_del(win);
		g_assert_cmpint(guide.delay, ==, 0);
		g_assert_null(guide.job);
	}
	g_unsetenv("TAM_DOCK_COMPONENTS");
	g_unlink(path);
}

int main(void)
{
	check(version_display(NULL, "0.7.8"), "unknown");
	check(version_display("", NULL), "unknown");
	check(version_display("unknown", "0.7.22"), "unknown");
	check(version_display("0.7.8-a", NULL), "0.7.8a");
	check(version_display("0.7.8-ab", "0.7.8"), "0.7.8");
	check(version_display("0.7.22", "0.7.22"), "0.7.22");
	check(version_display("0.7.22", "0.7.21"), "0.7.22");
	check(version_display("0.7.8-a", "0.7.9"), "0.7.8a");
	check(version_display("0.7.8-a", "0.7.8\n"), "0.7.8a");
	check(version_display("0.7.8-rc.1", "0.7.8"), "0.7.8-rc.1");

	check(version_notes("0.7.8-a", "0.7.8a",
		"Tamlinux 0.7.8-a version notes\r\n\r\n  - Fixture notes.\r\n"),
		"Tamlinux 0.7.8-a version notes\n\n\xe2\x80\xa2 Fixture notes.");
	check(version_notes("0.7.8-a", "0.7.8",
		"Tamlinux 0.7.8 version notes\n\n"
		"- First item wrapped\n"
		"  across two lines.\n"
		"* Second item using asterisk\n"
		"  with continuation.\n\n"
		"- Separate group item.\n"),
		"Tamlinux 0.7.8 version notes\n\n"
		"\xe2\x80\xa2 First item wrapped across two lines.\n"
		"\xe2\x80\xa2 Second item using asterisk with continuation.\n\n"
		"\xe2\x80\xa2 Separate group item.");
	check(version_notes("0.7.8", "0.7.8", "Tamlinux 0.7.7 version notes\nStale."),
		"Tamlinux 0.7.8 version notes\n\nNo version notes recorded for this version.");
	check(version_notes("unknown", "unknown", "Tamlinux unknown version notes\nStale."),
		"Tamlinux unknown version notes\n\nNo version notes recorded for this version.");
	check(version_notes("0.7.8", NULL, "Tamlinux 0.7.8 version notes\n- Body.\n"),
		"Tamlinux 0.7.8 version notes\n\n\xe2\x80\xa2 Body.");

	g_assert_cmpint(atom_init(), ==, 0);

	g_autofree char *tmp = g_dir_make_tmp("tam-version-test-XXXXXX", NULL);
	g_assert_nonnull(tmp);
	check_components(tmp);
	g_autofree char *cfg = g_build_filename(tmp, "config", NULL);
	g_autofree char *tam_cfg = g_build_filename(cfg, "tamlinux", NULL);
	g_assert_cmpint(g_mkdir_with_parents(tam_cfg, 0700), ==, 0);
	g_autofree char *cultivar = g_build_filename(tam_cfg, "cultivar", NULL);
	g_autofree char *notes_file = g_build_filename(tmp, "version-notes.txt", NULL);
	write_file(cultivar, "Northern Torch\n");

	g_setenv("XDG_CONFIG_HOME", cfg, TRUE);
	g_unsetenv("TAMLINUX_CULTIVAR");
	g_setenv("TAMLINUX_OS_NAME", "Arch Linux", TRUE);
	g_setenv("TAMLINUX_KERNEL_RELEASE", "6.14.2-arch1-1", TRUE);
	g_setenv("TAMLINUX_COMPOSITOR", "tam-pane", TRUE);
	g_setenv("TAMLINUX_COMPOSITOR_VERSION", "0.4.14", TRUE);

	/* Matching milestoneVersion enables milestone-headed notes; non-matching or
	 * malformed settings revert to full display version and fallback notes. */
	g_setenv("TAMLINUX_VERSION", "0.7.22-a", TRUE);
	write_file(notes_file, "Tamlinux 0.7.22 version notes\n\n- Milestone note.\n");
	g_setenv("TAMLINUX_VERSION_NOTES", notes_file, TRUE);
	version_widget_start();

	check(version_widget_notes(),
		"Tamlinux 0.7.22a version notes\n\nNo version notes recorded for this version.");

	tam_jtree *s_match = tam_jtree_parse("{\"milestoneVersion\":\"0.7.22\"}");
	g_assert_nonnull(s_match);
	version_widget_settings(s_match);
	tam_jtree_put(s_match);
	check(version_widget_notes(),
		"Tamlinux 0.7.22 version notes\n\n\xe2\x80\xa2 Milestone note.");

	tam_jtree *s_other = tam_jtree_parse("{\"milestoneVersion\":\"0.7.21\"}");
	g_assert_nonnull(s_other);
	version_widget_settings(s_other);
	tam_jtree_put(s_other);
	check(version_widget_notes(),
		"Tamlinux 0.7.22a version notes\n\nNo version notes recorded for this version.");

	tam_jtree *s_bad = tam_jtree_parse("{\"milestoneVersion\":722}");
	g_assert_nonnull(s_bad);
	version_widget_settings(s_bad);
	tam_jtree_put(s_bad);
	check(version_widget_notes(),
		"Tamlinux 0.7.22a version notes\n\nNo version notes recorded for this version.");

	version_widget_settings(NULL);

	/* Preferred width scaling across compact, base, wide, and height-constrained notes. */
	g_setenv("TAMLINUX_VERSION_NOTES", "/nonexistent-version-notes.txt", TRUE);
	g_assert_cmpint(version_notes_preferred_width(1920, 1020), ==, 400);
	g_assert_cmpint(version_notes_preferred_width(360, 400), ==, 328);

	GString *medium = g_string_new("Tamlinux 0.7.22-a version notes\n\n");
	for (int i = 0; i < 6; i++)
		g_string_append(medium, "- Medium release note entry with enough words to exceed compact.\n");
	write_file(notes_file, medium->str);
	g_string_free(medium, TRUE);
	g_setenv("TAMLINUX_VERSION_NOTES", notes_file, TRUE);
	g_assert_cmpint(version_notes_preferred_width(1920, 1020), ==, 680);

	GString *long_notes = g_string_new("Tamlinux 0.7.22-a version notes\n\n");
	for (int i = 0; i < 20; i++)
		g_string_append(long_notes,
			"- Long release note entry describing multiple verified changes across components.\n");
	write_file(notes_file, long_notes->str);
	g_string_free(long_notes, TRUE);
	g_assert_cmpint(version_notes_preferred_width(1920, 1020), >, 680);
	g_assert_cmpint(version_notes_preferred_width(1920, 220), ==, 960);

	/* Hover tooltip creation and cultivar file refresh. */
	atom_widget *bar = atom_win_offscreen(300, 34, 120);
	g_assert_nonnull(bar);
	atom_widget *row = atom_box_add(bar, ATOM_HORIZONTAL);
	atom_widget *btn = version_widget_add(row, noop_cb, NULL, true);
	g_assert_nonnull(btn);
	g_assert_nonnull(atom_win_render(bar));
	write_file(cultivar, "Northern Torch Updated\n");
	version_widget_refresh();
	g_assert_nonnull(atom_win_render(bar));
	atom_del(bar);

	/* Unknown identity ignores matching-looking notes and milestoneVersion. */
	version_widget_stop();
	g_unsetenv("TAMLINUX_VERSION");
	write_file(notes_file, "Tamlinux unknown version notes\n\n- Should not show.\n");
	version_widget_start();
	tam_jtree *s_unknown = tam_jtree_parse("{\"milestoneVersion\":\"0.7.22\"}");
	version_widget_settings(s_unknown);
	tam_jtree_put(s_unknown);
	check(version_widget_notes(),
		"Tamlinux unknown version notes\n\nNo version notes recorded for this version.");

	const char *sample =
		"Tamlinux 0.7.15 version notes\n\n"
		"Changes:\n"
		"- Item one wrapped\n"
		"  onto a second line.\n"
		"* Item two.\n";
	atom_widget *narrow = atom_win_offscreen(360, 400, 120);
	atom_widget *ncol = atom_box_add(narrow, ATOM_VERTICAL);
	atom_expand(ncol, 1, 1);
	g_assert_true(version_notes_panel_for(ncol, "0.7.15", "0.7.15", sample));
	g_assert_nonnull(atom_win_render(narrow));
	atom_del(narrow);

	atom_widget *wide = atom_win_offscreen(720, 400, 120);
	atom_widget *wcol = atom_box_add(wide, ATOM_VERTICAL);
	atom_expand(wcol, 1, 1);
	g_assert_true(version_notes_panel_for(wcol, "0.7.15", "0.7.15", "Stale\n- nope"));
	g_assert_nonnull(atom_win_render(wide));
	atom_del(wide);

	version_widget_stop();
	atom_shutdown();

	g_unlink(notes_file);
	g_unlink(cultivar);
	g_rmdir(tam_cfg);
	g_rmdir(cfg);
	g_rmdir(tmp);
	return 0;
}
