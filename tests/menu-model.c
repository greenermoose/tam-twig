/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "menu-model.h"
#include "menu-runtime.h"

#include <atom/atom.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <tam.h>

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

static void test_quicklaunch_edits(void)
{
	g_autofree char *dir = g_dir_make_tmp("dock-shortcuts.XXXXXX", NULL);
	g_assert_nonnull(dir);
	g_autofree char *defaults = g_build_filename(dir, "default", NULL);
	g_autofree char *extension = g_build_filename(dir, "extension", NULL);
	g_autofree char *lock_path = g_strconcat(extension, ".lock", NULL);
	write_file(defaults, "{\"quicklaunch\":{\"label\":\"Quick Launch\"},"
		"\"quicklaunch.stock\":{\"label\":\"Starter\",\"action\":\"true\"},"
		"\"shortcut\":{\"parent\":\"quicklaunch\",\"action\":\"true\","
		"\"when\":\"false\",\"capture\":true},"
		"\"somewhere\":{\"label\":\"Somewhere\",\"action\":\"true\"}}");
	struct menu_model *model = menu_model_new(defaults, extension);
	g_assert_true(menu_model_refresh(model));
	unsigned old_revision = menu_model_revision(model);
	struct menu_shortcut_edit add = { .label = "Test app", .field = "desktop", .destination = "test.desktop" };
	int lock = tam_fs_lock(lock_path, 0);
	g_assert_cmpint(lock, >=, 0);
	g_assert_nonnull(menu_model_save_shortcut(model, old_revision, &add));
	g_assert_false(g_file_test(extension, G_FILE_TEST_EXISTS));
	tam_fs_unlock(lock);
	g_assert_null(menu_model_save_shortcut(model, old_revision, &add));
	g_assert_true(menu_model_refresh(model));
	tam_jtree *rows = menu_model_rows(model);
	g_assert_nonnull(menu_member(rows, "quicklaunch.stock"));
	g_assert_nonnull(menu_member(rows, "shortcut"));
	g_autofree char *app_id = NULL;
	tam_jtree_object_foreach(rows, id, row) {
		if (!strcmp(menu_string(row, "desktop"), "test.desktop"))
			app_id = g_strdup(id);
	}
	g_assert_nonnull(app_id);
	g_assert_true(menu_visible(rows, NULL, app_id));
	g_assert_true(menu_descendant(rows, app_id, "quicklaunch"));

	/* Rename and edit a guarded item while preserving its other fields. */
	struct menu_shortcut_edit edit = {
		.id = "shortcut", .label = "Renamed", .field = "action", .destination = "printf '%s' '// literal'",
	};
	g_assert_nonnull(menu_model_save_shortcut(model, old_revision, &edit));
	g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &edit));
	g_assert_true(menu_model_refresh(model));
	tam_jtree *row = menu_member(menu_model_rows(model), "shortcut");
	g_assert_cmpstr(menu_string(row, "label"), ==, "Renamed");
	g_assert_cmpstr(menu_string(row, "action"), ==, edit.destination);
	g_assert_cmpstr(menu_string(row, "when"), ==, "false");
	g_assert_true(tam_jtree_get_boolean(menu_member(row, "capture")));

	const char *ids[] = { "quicklaunch.stock", "shortcut", app_id };
	for (size_t i = 0; i < G_N_ELEMENTS(ids); i++) {
		struct menu_shortcut_edit remove = { .id = ids[i] };
		g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &remove));
		g_assert_true(menu_model_refresh(model));
		g_assert_null(menu_member(menu_model_rows(model), ids[i]));
	}
	menu_model_free(model);
	model = menu_model_new(defaults, extension);
	g_assert_true(menu_model_refresh(model));
	rows = menu_model_rows(model);
	g_assert_true(menu_visible(rows, NULL, "quicklaunch"));
	g_assert_null(menu_member(rows, "quicklaunch.stock"));
	g_assert_null(menu_member(rows, "shortcut"));
	g_assert_nonnull(menu_member(rows, "somewhere"));

	/* A personal tree and unrelated extension settings survive the edit. */
	const char *personal = "{\"description\":\"wrapper metadata\",\"items\":{\"quicklaunch\":{},"
		"\"quicklaunch.first\":{\"action\":\"true\",\"aliases\":[\"first\"]},"
		"\"quicklaunch.second\":{\"action\":\"true\"},\"somewhere\":{\"label\":\"Personal\"}}}";
	write_file(extension, personal);
	g_assert_true(menu_model_refresh(model));
	edit = (struct menu_shortcut_edit){ .id = "quicklaunch.first", .label = "Custom" };
	g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &edit));
	g_assert_true(menu_model_refresh(model));
	rows = menu_model_rows(model);
	g_assert_cmpstr(menu_resolve(rows, "first"), ==, "quicklaunch.first");
	g_assert_cmpstr(menu_string(menu_member(rows, "somewhere"), "label"), ==, "Personal");
	tam_jtree *doc = tam_jtree_from_file(extension);
	g_assert_cmpstr(menu_string(doc, "description"), ==, "wrapper metadata");
	const char *key = NULL;
	g_assert_true(tam_jtree_member_at(menu_member(doc, "items"), 1, &key, &row));
	g_assert_cmpstr(key, ==, "quicklaunch.first");
	tam_jtree_put(doc);

	/* An outside edit is detected both before and after the periodic refresh. */
	const char *invalid = "{\"items\":{\"quicklaunch\":2}}";
	write_file(extension, invalid);
	g_assert_nonnull(menu_model_save_shortcut(model, menu_model_revision(model), &add));
	g_assert_false(menu_model_refresh(model));
	g_assert_nonnull(menu_model_save_shortcut(model, menu_model_revision(model), &add));
	g_autofree char *contents = NULL;
	g_assert_true(g_file_get_contents(extension, &contents, NULL, NULL));
	g_assert_cmpstr(contents, ==, invalid);

	menu_model_free(model);
	g_assert_cmpint(g_unlink(defaults), ==, 0);
	g_assert_cmpint(g_unlink(extension), ==, 0);
	g_assert_cmpint(g_unlink(lock_path), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void test_quicklaunch_structured(void)
{
	g_autofree char *dir = g_dir_make_tmp("dock-structured.XXXXXX", NULL);
	g_assert_nonnull(dir);
	g_autofree char *defaults = g_build_filename(dir, "default", NULL);
	g_autofree char *extension = g_build_filename(dir, "extension", NULL);
	g_autofree char *lock_path = g_strconcat(extension, ".lock", NULL);
	write_file(defaults, "{\"quicklaunch\":{\"label\":\"Quick Launch\"},"
		"\"quicklaunch.a\":{\"label\":\"Alpha\",\"action\":\"tam-app -- true\"},"
		"\"quicklaunch.b\":{\"label\":\"Beta\",\"action\":\"tam-app -- false\"},"
		"\"quicklaunch.c\":{\"label\":\"Gamma\",\"action\":\"tam-app -- true\"}}");
	struct menu_model *model = menu_model_new(defaults, extension);
	g_assert_true(menu_model_refresh(model));

	const char *flags[] = { "--new-window", "--flag=a b", NULL };
	const char *env[] = { "FOO=bar", "BAZ=1=2", NULL };
	struct menu_shortcut_edit bad_prog = {
		.id = "quicklaunch.a", .label = "Browser", .field = "program",
		.destination = "chromium", .flags = flags, .env = env, .workspace = 3,
	};
	g_assert_nonnull(menu_model_save_shortcut(model, menu_model_revision(model), &bad_prog));

	const char *bad_env[] = { "1BAD=x", NULL };
	struct menu_shortcut_edit bad_env_edit = {
		.id = "quicklaunch.a", .label = "Browser", .field = "program",
		.destination = "/usr/bin/true", .flags = flags, .env = bad_env, .workspace = 3,
	};
	g_assert_nonnull(menu_model_save_shortcut(model, menu_model_revision(model), &bad_env_edit));

	struct menu_shortcut_edit bad_ws = {
		.id = "quicklaunch.a", .label = "Browser", .field = "program",
		.destination = "/usr/bin/true", .flags = flags, .env = env, .workspace = 10,
	};
	g_assert_nonnull(menu_model_save_shortcut(model, menu_model_revision(model), &bad_ws));

	struct menu_shortcut_edit good = {
		.id = "quicklaunch.a", .label = "Browser", .field = "program",
		.destination = "/usr/bin/true", .flags = flags, .env = env, .workspace = 3,
	};
	g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &good));
	g_assert_true(menu_model_refresh(model));
	tam_jtree *row = menu_member(menu_model_rows(model), "quicklaunch.a");
	g_assert_cmpstr(menu_string(row, "label"), ==, "Browser");
	g_assert_cmpstr(menu_string(row, "program"), ==, "/usr/bin/true");
	g_assert_cmpstr(menu_string(row, "action"), ==, "");
	g_assert_cmpuint(tam_jtree_array_length(menu_member(row, "flags")), ==, 2);
	g_assert_cmpstr(tam_jtree_get_string(tam_jtree_array_get_idx(menu_member(row, "flags"), 1)), ==, "--flag=a b");
	g_assert_cmpstr(menu_string(menu_member(row, "env"), "BAZ"), ==, "1=2");
	g_assert_cmpint(tam_jtree_get_int64(menu_member(row, "workspace")), ==, 3);
	g_assert_true(menu_visible(menu_model_rows(model), NULL, "quicklaunch.a"));

	/* Move quicklaunch.c up one slot -> order becomes a, c, b */
	g_assert_null(menu_model_move_shortcut(model, menu_model_revision(model), "quicklaunch.c", -1));
	g_assert_true(menu_model_refresh(model));
	tam_jtree *doc = tam_jtree_from_file(extension);
	const char *k1 = NULL, *k2 = NULL, *k3 = NULL;
	tam_jtree *v = NULL;
	tam_jtree_member_at(doc, 1, &k1, &v);
	tam_jtree_member_at(doc, 2, &k2, &v);
	tam_jtree_member_at(doc, 3, &k3, &v);
	g_assert_cmpstr(k1, ==, "quicklaunch.a");
	g_assert_cmpstr(k2, ==, "quicklaunch.c");
	g_assert_cmpstr(k3, ==, "quicklaunch.b");
	tam_jtree_put(doc);

	/* Move quicklaunch.a down one slot -> order becomes c, a, b */
	g_assert_null(menu_model_move_shortcut(model, menu_model_revision(model), "quicklaunch.a", 1));
	g_assert_true(menu_model_refresh(model));
	doc = tam_jtree_from_file(extension);
	tam_jtree_member_at(doc, 1, &k1, &v);
	tam_jtree_member_at(doc, 2, &k2, &v);
	g_assert_cmpstr(k1, ==, "quicklaunch.c");
	g_assert_cmpstr(k2, ==, "quicklaunch.a");
	tam_jtree_put(doc);

	/* followWorkspace toggle persists */
	g_assert_null(menu_model_set_follow_workspace(model, menu_model_revision(model), false));
	g_assert_true(menu_model_refresh(model));
	g_assert_false(tam_jtree_get_boolean(menu_member(menu_member(menu_model_rows(model), "quicklaunch"), "followWorkspace")));

	/* Clearing workspace tag (0) removes the field */
	good.workspace = 0;
	g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &good));
	g_assert_true(menu_model_refresh(model));
	g_assert_null(menu_member(menu_member(menu_model_rows(model), "quicklaunch.a"), "workspace"));

	/* Invalid JSON shapes are rejected */
	const char *bad_docs[] = {
		"{\"quicklaunch.x\":{\"program\":\"relative\"}}",
		"{\"quicklaunch.x\":{\"program\":\"/bin/true\",\"workspace\":0}}",
		"{\"quicklaunch.x\":{\"program\":\"/bin/true\",\"workspace\":10}}",
		"{\"quicklaunch.x\":{\"program\":\"/bin/true\",\"env\":{\"1BAD\":\"x\"}}}",
		"{\"quicklaunch.x\":{\"program\":\"/bin/true\",\"action\":\"true\"}}",
		"{\"quicklaunch.x\":{\"program\":\"/bin/true\",\"followWorkspace\":true}}",
		"{\"quicklaunch.x\":{\"program\":\"/bin/true\",\"hidden\":\"yes\"}}",
	};
	for (size_t i = 0; i < G_N_ELEMENTS(bad_docs); i++) {
		write_file(extension, bad_docs[i]);
		g_assert_false(menu_model_refresh(model));
	}

	/* Manual hidden flag: hide removes from menu_visible; show clears on normal items
	 * and writes explicit hidden:false on power-copy items to override default hiding. */
	write_file(extension, "{\"quicklaunch\":{\"label\":\"Quick Launch\"},"
		"\"quicklaunch.a\":{\"label\":\"Alpha\",\"program\":\"/usr/bin/true\"},"
		"\"quicklaunch.suspend\":{\"label\":\"Suspend\",\"action\":\"true\"}}");
	g_assert_true(menu_model_refresh(model));
	struct menu_shortcut_edit hide_a = {
		.id = "quicklaunch.a", .label = "Alpha", .hidden = MENU_HIDDEN_HIDE,
	};
	g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &hide_a));
	g_assert_true(menu_model_refresh(model));
	g_assert_false(menu_visible(menu_model_rows(model), NULL, "quicklaunch.a"));

	struct menu_shortcut_edit show_a = {
		.id = "quicklaunch.a", .label = "Alpha", .hidden = MENU_HIDDEN_SHOW,
	};
	g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &show_a));
	g_assert_true(menu_model_refresh(model));
	g_assert_true(menu_visible(menu_model_rows(model), NULL, "quicklaunch.a"));
	g_assert_null(menu_member(menu_member(menu_model_rows(model), "quicklaunch.a"), "hidden"));

	struct menu_shortcut_edit show_suspend = {
		.id = "quicklaunch.suspend", .label = "Suspend", .hidden = MENU_HIDDEN_SHOW,
	};
	g_assert_null(menu_model_save_shortcut(model, menu_model_revision(model), &show_suspend));
	g_assert_true(menu_model_refresh(model));
	tam_jtree *susp_hidden = menu_member(menu_member(menu_model_rows(model), "quicklaunch.suspend"), "hidden");
	g_assert_true(tam_jtree_is_type(susp_hidden, TAM_JTREE_BOOL));
	g_assert_false(tam_jtree_get_boolean(susp_hidden));

	menu_model_free(model);
	g_assert_cmpint(g_unlink(defaults), ==, 0);
	g_assert_cmpint(g_unlink(extension), ==, 0);
	g_assert_cmpint(g_unlink(lock_path), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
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
	test_quicklaunch_edits();
	test_quicklaunch_structured();
	assert_catalog("tests/menu.jsonc", "quicklaunch");
	if (argc > 1)
		assert_catalog(argv[1], "quicklaunch");
	test_runtime();
	return 0;
}
