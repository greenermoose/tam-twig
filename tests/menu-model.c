/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "menu-model.h"
#include "menu-runtime.h"

#include <atom/atom.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

static void write_file(const char *path, const char *content)
{
	GError *error = NULL;
	g_assert_true(g_file_set_contents(path, content, -1, &error));
	g_assert_no_error(error);
}

static void test_catalog(void)
{
	GError *error = NULL;
	g_autofree char *dir = g_dir_make_tmp("dock-menu.XXXXXX", &error);
	g_assert_no_error(error);
	g_autofree char *path = g_build_filename(dir, "default", NULL);
	g_autofree char *extension = g_build_filename(dir, "extension", NULL);
	write_file(path, "/* default */ {"
		"\"quicklaunch\": {\"label\":\"Quick Launch\"},"
		"\"quicklaunch.stock\": {\"action\":\"true\"},"
		"\"other\": {\"action\":\"printf //literal\",\"aliases\":[\"pick\",\"open-tools\"]},"
		"\"pick\": {\"action\":\"true\"},}");
	struct menu_model *model = menu_model_new(path, extension);
	g_assert_true(menu_model_refresh(model));
	g_assert_false(menu_model_refresh(model));
	tam_jtree *rows = menu_model_rows(model);
	g_assert_cmpstr(menu_resolve(rows, "pick"), ==, "pick");
	g_assert_cmpstr(menu_resolve(rows, "OPEN_TOOLS"), ==, "other");
	g_assert_cmpstr(menu_resolve(rows, "missing"), ==, "root");
	g_assert_true(menu_visible(rows, NULL, "quicklaunch"));
	g_assert_true(menu_descendant(rows, "quicklaunch.stock", "root"));
	g_assert_true(menu_matches(menu_member(rows, "other"), "other", "Other", "open tools"));

	write_file(extension, "{\"items\":{\"quicklaunch\":{},"
		"\"personal\":{\"parent\":\"quicklaunch\",\"action\":\"true\"},"
		"\"other\":{\"label\":\"New\"}}}");
	g_assert_true(menu_model_refresh(model));
	rows = menu_model_rows(model);
	g_assert_null(menu_member(rows, "quicklaunch.stock"));
	g_assert_true(menu_descendant(rows, "personal", "quicklaunch"));
	g_assert_cmpstr(menu_string(menu_member(rows, "other"), "action"), ==, "printf //literal");
	write_file(extension, "{\"other\": {\"label\": 1}}");
	g_assert_false(menu_model_refresh(model));
	g_assert_true(rows == menu_model_rows(model));
	write_file(extension, "{\"other\": {\"parent\": \"absent\"}}");
	g_assert_false(menu_model_refresh(model));
	g_assert_true(rows == menu_model_rows(model));
	g_assert_cmpint(g_unlink(extension), ==, 0);
	g_assert_false(menu_model_refresh(model));
	write_file(extension, "{}");
	g_assert_true(menu_model_refresh(model));
	g_assert_nonnull(menu_member(menu_model_rows(model), "quicklaunch.stock"));
	menu_model_free(model);
	g_assert_cmpint(g_unlink(extension), ==, 0);
	g_assert_cmpint(g_unlink(path), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void assert_catalog(const char *path, const char *route)
{
	struct menu_model *model = menu_model_new(path, NULL);
	g_assert_true(menu_model_refresh(model));
	tam_jtree *rows = menu_model_rows(model);
	g_assert_cmpstr(menu_resolve(rows, "quick"), ==, route);
	g_assert_true(menu_visible(rows, NULL, route));
	menu_model_free(model);
}

static int changes;

static void changed(void)
{
	changes++;
}

/* Let the checks run again. They answer well within this time. */
static int changes_after_evaluate(void)
{
	int before = changes;
	menu_runtime_evaluate();
	while (menu_runtime_pending())
		atom_loop_iterate(atom_main_loop(), 20);
	return changes - before;
}

static void wait_for(bool (*condition)(void), unsigned milliseconds)
{
	uint64_t until = atom_now_ms() + milliseconds;
	while (!condition() && atom_now_ms() < until)
		atom_loop_iterate(atom_main_loop(), 20);
	g_assert_true(condition());
}

static bool guards_ready(void)
{
	return menu_runtime_guards() != NULL;
}

static bool providers_ready(void)
{
	return menu_runtime_provider_rows("fonts") && menu_runtime_provider_rows("text-sizes") &&
		menu_runtime_provider_rows("about");
}

static bool first_font_is(const char *label)
{
	tam_jtree *rows = menu_runtime_provider_rows("fonts");
	return rows && !strcmp(menu_string(tam_jtree_array_get_idx(rows, 0), "label"), label);
}

static bool fonts_refreshed(void)
{
	return first_font_is("New font");
}

static bool fonts_after_deadline(void)
{
	return first_font_is("Later font");
}

static void test_runtime(void)
{
	atom_loop_init(atom_main_loop());
	g_assert_true(g_setenv("BASH_FUNC_tam-font-list%%",
		"() { printf '%s\\n' \"Fred's font\" 'Other-font'; }", TRUE));
	g_assert_true(g_setenv("BASH_FUNC_tam-font-current%%", "() { printf %s \"Fred's font\"; }", TRUE));
	g_assert_true(g_setenv("BASH_FUNC_tam-display-text-size%%", "() { printf 'text size: 12 px\\n'; }", TRUE));
	menu_runtime_start(changed);
	tam_jtree *rows = tam_jtree_parse("{\"yes\":{\"action\":\"true\",\"checked\":\"true\"},"
		"\"group\":{\"label\":\"Group\"},"
		"\"no\":{\"parent\":\"group\",\"action\":\"true\",\"when\":\"[ -n \\\"$TAM_MENU_TEST\\\" ]\"}}");
	menu_runtime_catalog(rows);
	menu_runtime_provider("fonts", true);
	menu_runtime_provider("text-sizes", true);
	g_assert_true(g_setenv("BASH_FUNC_tam-launch-about%%",
		"() { test \"$1\" = --print && printf 'Kernel: 7\\n'; }", TRUE));
	menu_runtime_provider("about", true);
	wait_for(guards_ready, 3000);
	g_assert_false(menu_visible(rows, menu_runtime_guards(), "no"));
	/* A group goes with its last visible item. */
	g_assert_false(menu_visible(rows, menu_runtime_guards(), "group"));
	g_assert_true(menu_runtime_checked("yes"));
	wait_for(providers_ready, 4000);
	tam_jtree *about = menu_runtime_provider_rows("about");
	g_assert_cmpuint(tam_jtree_array_length(about), ==, 1);
	g_assert_cmpstr(menu_string(tam_jtree_array_get_idx(about, 0), "label"), ==, "Kernel: 7");
	g_assert_cmpstr(menu_string(tam_jtree_array_get_idx(about, 0), "key"), ==, "Kernel");
	g_assert_cmpstr(menu_string(tam_jtree_array_get_idx(about, 0), "value"), ==, "7");
	tam_jtree *fonts = menu_runtime_provider_rows("fonts");
	g_assert_cmpuint(tam_jtree_array_length(fonts), ==, 2);
	tam_jtree *font = tam_jtree_array_get_idx(fonts, 0);
	g_assert_true(tam_jtree_get_boolean(menu_member(font, "checked")));
	g_assert_cmpstr(menu_string(font, "action"), ==, "tam-font-set 'Fred'\\''s font'");
	tam_jtree *sizes = menu_runtime_provider_rows("text-sizes");
	g_assert_cmpuint(tam_jtree_array_length(sizes), ==, 13);
	g_assert_true(tam_jtree_get_boolean(menu_member(tam_jtree_array_get_idx(sizes, 3), "checked")));
	g_assert_true(g_setenv("BASH_FUNC_tam-font-list%%", "() { printf 'New font\\n'; }", TRUE));
	menu_runtime_provider("fonts", true);
	wait_for(fonts_refreshed, 3000);
	/* The same answers again are no change; a new answer is one. */
	int before = changes;
	menu_runtime_provider("fonts", true);
	g_assert_cmpint(changes_after_evaluate(), ==, 0);
	g_assert_cmpint(changes, ==, before);
	g_assert_true(g_setenv("TAM_MENU_TEST", "1", TRUE));
	g_assert_cmpint(changes_after_evaluate(), ==, 1);
	g_assert_true(menu_visible(rows, menu_runtime_guards(), "no"));
	g_assert_true(menu_visible(rows, menu_runtime_guards(), "group"));
	g_unsetenv("TAM_MENU_TEST");

	tam_jtree *slow = tam_jtree_parse("{\"stale\":{\"when\":\"sleep 10; true\"}}");
	menu_runtime_catalog(slow);
	atom_loop_iterate(atom_main_loop(), 40);
	uint64_t start = atom_now_ms();
	menu_runtime_catalog(rows);
	wait_for(guards_ready, 3000);
	g_assert_cmpuint(atom_now_ms() - start, <, 3000);
	g_assert_null(menu_member(menu_runtime_guards(), "stale"));

	/* A check that never answers ends at the deadline (1 s in this build).
	 * The fonts wait behind it, so their arrival shows that it ended. */
	g_assert_true(g_setenv("BASH_FUNC_tam-font-list%%", "() { printf 'Later font\\n'; }", TRUE));
	start = atom_now_ms();
	menu_runtime_catalog(slow);
	menu_runtime_provider("fonts", true);
	wait_for(fonts_after_deadline, 5000);
	g_assert_cmpuint(atom_now_ms() - start, >=, 1000);
	g_assert_false(guards_ready());
	menu_runtime_stop();
	tam_jtree_put(slow);
	tam_jtree_put(rows);
}

int main(int argc, char **argv)
{
	test_catalog();
	assert_catalog("tests/menu.jsonc", "quicklaunch");
	if (argc > 1)
		assert_catalog(argv[1], "quicklaunch");
	test_runtime();
	return 0;
}
