/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "go-private.h"

#include <glib/gstdio.h>

/* Atom's offscreen input hooks send events through the same UI dispatch. */
void atom__test_pointer(atom_widget *window, double x, double y);
void atom__test_button(atom_widget *window, bool pressed);
void atom__test_key(atom_widget *window, uint32_t key, bool pressed);

static struct menu_model *model;
static struct go_menu_target target;
static char *launched;
static char *launched_program;
static int closes;

static tam_jtree *catalog_rows(void)
{
	return menu_model_rows(model);
}

static unsigned revision(void)
{
	return menu_model_revision(model);
}

static const char *save_shortcut(unsigned acted_on, const struct menu_shortcut_edit *edit)
{
	const char *error = menu_model_save_shortcut(model, acted_on, edit);
	if (!error) {
		g_assert_true(menu_model_refresh(model));
		go_menu_rebuild(target.owner, atom_entry_text_get(*target.search));
	}
	return error;
}

static const char *move_shortcut(unsigned acted_on, const char *id, int delta)
{
	const char *error = menu_model_move_shortcut(model, acted_on, id, delta);
	if (!error) {
		g_assert_true(menu_model_refresh(model));
		go_menu_rebuild(target.owner, atom_entry_text_get(*target.search));
	}
	return error;
}

static const char *set_follow(unsigned acted_on, bool follow)
{
	const char *error = menu_model_set_follow_workspace(model, acted_on, follow);
	if (!error) {
		g_assert_true(menu_model_refresh(model));
		go_menu_rebuild(target.owner, atom_entry_text_get(*target.search));
	}
	return error;
}

static void run_action(const char *action, bool capture)
{
	(void)capture;
	g_free(launched);
	launched = g_strdup(action);
}

static void run_program(tam_jtree *item)
{
	g_free(launched_program);
	launched_program = g_strdup(menu_string(item, "program"));
	closes++;
}

bool app_launch(const char *id, bool in_session)
{
	(void)in_session;
	run_action(id, false);
	return true;
}

void app_launch_list(GList *apps)
{
	(void)apps;
}

static void close_menu(void)
{
	closes++;
}

static bool popup_key_filter(atom_widget *window, uint32_t key, unsigned mods,
	const char *keysym, bool pressed, void *owner)
{
	(void)window;
	(void)key;
	(void)mods;
	(void)keysym;
	(void)pressed;
	(void)owner;
	return false;
}

static void search_changed(atom_widget *entry, void *owner)
{
	go_menu_rebuild(owner, atom_entry_text_get(entry));
}

static void key(uint32_t keycode)
{
	atom__test_key(target.window, keycode, true);
	atom__test_key(target.window, keycode, false);
	atom_win_render(target.window);
}

static void alt_key(uint32_t keycode)
{
	atom__test_key(target.window, ATOM_KEY_LEFTALT, true);
	atom__test_key(target.window, keycode, true);
	atom__test_key(target.window, keycode, false);
	atom__test_key(target.window, ATOM_KEY_LEFTALT, false);
	atom_win_render(target.window);
}

static void point(atom_widget *canvas, int row)
{
	struct atom_rect r = atom_geometry(canvas);
	atom__test_pointer(target.window, r.x + 24, r.y + (row + 0.5) * GO_ROW_H);
	atom_win_render(target.window);
}

static void click(atom_widget *canvas, int row)
{
	point(canvas, row);
	atom__test_button(target.window, true);
	atom__test_button(target.window, false);
	atom_win_render(target.window);
}

static const char *program_shortcut(tam_jtree *rows, const char *path)
{
	tam_jtree_object_foreach(rows, id, row) {
		if (!strcmp(menu_string(row, "program"), path))
			return id;
	}
	return NULL;
}

int main(void)
{
	g_autofree char *dir = g_dir_make_tmp("test-quicklaunch.XXXXXX", NULL);
	g_assert_nonnull(dir);
	g_autofree char *apps = g_build_filename(dir, "applications", NULL);
	g_assert_cmpint(g_mkdir(apps, 0700), ==, 0);
	g_autofree char *app = g_build_filename(apps, "test-app.desktop", NULL);
	g_assert_true(g_file_set_contents(app, "[Desktop Entry]\nType=Application\n"
		"Name=Test Application\nExec=/usr/bin/true\n", -1, NULL));
	g_setenv("XDG_DATA_HOME", dir, TRUE);
	g_setenv("XDG_DATA_DIRS", dir, TRUE);
	g_autofree char *defaults = g_build_filename(dir, "default.jsonc", NULL);
	g_autofree char *extension = g_build_filename(dir, "extension.jsonc", NULL);
	g_assert_true(g_file_set_contents(defaults, "{\"quicklaunch\":{\"label\":\"Quick Launch\"},"
		"\"quicklaunch.custom\":{\"label\":\"Custom\",\"action\":\"true\"},"
		"\"apps\":{\"label\":\"Apps\",\"provider\":\"apps\"}}", -1, NULL));
	model = menu_model_new(defaults, extension);
	g_assert_true(menu_model_refresh(model));
	go_menu_init(&(struct go_menu_host){
		.catalog = catalog_rows, .catalog_revision = revision,
		.save_shortcut = save_shortcut, .move_shortcut = move_shortcut,
		.set_follow_workspace = set_follow, .run_action = run_action,
		.run_program = run_program, .close_menu = close_menu,
		.search_changed = search_changed, .popup_key_filter = popup_key_filter,
	});
	atom_widget *win = atom_win_offscreen(680, 580, 120);
	atom_widget *body = NULL, *search = NULL, *scroller = NULL;
	g_autofree char *route = NULL;
	target = (struct go_menu_target){
		.owner = win, .window = win, .parent = win, .body = &body,
		.search = &search, .scroller = &scroller, .route = &route,
	};
	go_menu_open(&target, "apps");
	atom_win_render(win);
	g_assert_nonnull(go.close_btn);
	struct atom_rect close_r = atom_geometry(go.close_btn);
	g_assert_cmpint(close_r.w, >, 0);
	g_assert_cmpint(close_r.h, >, 0);
	point(go.side, 1);
	point(go.side, 0);
	g_assert_cmpstr(route, ==, "quicklaunch");
	g_assert_false(go_menu_editing());
	click(go.list, 0);
	g_assert_cmpstr(launched, ==, "true");

	click(go.side, 0);
	g_assert_true(go_menu_editing());
	point(go.side, 1);
	g_assert_true(go_menu_editing());
	g_assert_cmpstr(route, ==, "quicklaunch");

	/* Toggle "Switch to workspace on launch" via keyboard. */
	key(ATOM_KEY_TAB); /* Done */
	key(ATOM_KEY_TAB); /* Follow toggle */
	key(ATOM_KEY_ENTER);
	g_assert_false(tam_jtree_get_boolean(menu_member(menu_member(catalog_rows(), "quicklaunch"), "followWorkspace")));

	/* Shift+Tab back to Add Item, open modal, pick installed app, set workspace 3, and save. */
	atom__test_key(target.window, ATOM_KEY_LEFTSHIFT, true);
	key(ATOM_KEY_TAB);
	key(ATOM_KEY_TAB);
	atom__test_key(target.window, ATOM_KEY_LEFTSHIFT, false);
	key(ATOM_KEY_ENTER); /* Add Item -> opens modal */
	for (int i = 0; i < 7; i++)
		key(ATOM_KEY_TAB); /* Choose Installed App… (after Visibility toggle) */
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_T);
	key(ATOM_KEY_ENTER); /* picks Test Application -> reopens modal */
	key(ATOM_KEY_TAB); /* Program */
	key(ATOM_KEY_HOME);
	/* Keep the program name but give it a missing absolute path. */
	key(ATOM_KEY_SLASH);
	key(ATOM_KEY_X);
	unsigned before_invalid = revision();
	key(ATOM_KEY_ENTER);
	g_assert_cmpuint(revision(), ==, before_invalid);
	g_assert_null(program_shortcut(catalog_rows(), "/x/usr/bin/true"));
	key(ATOM_KEY_TAB); /* Find Program… */
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_ENTER); /* "true" is prefilled and /usr/bin/true is selected. */
	key(ATOM_KEY_TAB); /* Program */
	key(ATOM_KEY_HOME);
	for (size_t i = 0; i < strlen("/usr/bin/"); i++)
		key(ATOM_KEY_DELETE); /* A bare program name should save the same absolute path. */
	for (int i = 0; i < 4; i++)
		key(ATOM_KEY_TAB); /* Workspace Tag */
	key(ATOM_KEY_3);
	key(ATOM_KEY_ENTER); /* Save */
	g_autofree char *saved_app = g_strdup(program_shortcut(catalog_rows(), "/usr/bin/true"));
	g_assert_nonnull(saved_app);
	g_assert_cmpint(tam_jtree_get_int64(menu_member(menu_member(catalog_rows(), saved_app), "workspace")), ==, 3);

	/* Search ranks Quick Launch entry ahead of raw Apps entry on equal match. */
	key(ATOM_KEY_ESC);
	g_assert_false(go_menu_editing());
	go_menu_rebuild(win, "test application");
	g_assert_cmpuint(go.rows->len, >=, 2);
	g_assert_cmpstr(((struct go_row *)g_ptr_array_index(go.rows, 0))->id, ==, saved_app);
	go_menu_rebuild(win, "");

	/* Clicking the structured item invokes run_program. */
	click(go.list, 1);
	g_assert_cmpstr(launched_program, ==, "/usr/bin/true");
	g_assert_cmpint(closes, ==, 1);

	/* Enter the editor by keyboard, edit Custom's legacy command in the modal. */
	key(ATOM_KEY_TAB);
	key(ATOM_KEY_ENTER);
	g_assert_true(go_menu_editing());
	key(ATOM_KEY_TAB); /* Done */
	key(ATOM_KEY_TAB); /* Follow toggle */
	key(ATOM_KEY_TAB); /* row 0 down (up disabled) */
	key(ATOM_KEY_TAB); /* row 0 edit */
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_TAB); /* Command */
	key(ATOM_KEY_END);
	key(ATOM_KEY_SPACE);
	key(ATOM_KEY_A);
	key(ATOM_KEY_ENTER);
	g_assert_cmpstr(menu_string(menu_member(catalog_rows(), "quicklaunch.custom"), "action"), ==, "true a");

	/* Alt+Down moves row 0 (Custom) below row 1 (Test Application), then Alt+Up restores it. */
	alt_key(ATOM_KEY_DOWN);
	tam_jtree *doc = tam_jtree_from_file(extension);
	const char *first_key = NULL;
	tam_jtree *first_val = NULL;
	tam_jtree_member_at(doc, 1, &first_key, &first_val);
	g_assert_cmpstr(first_key, ==, saved_app);
	tam_jtree_put(doc);

	alt_key(ATOM_KEY_UP);
	doc = tam_jtree_from_file(extension);
	tam_jtree_member_at(doc, 1, &first_key, &first_val);
	g_assert_cmpstr(first_key, ==, "quicklaunch.custom");
	tam_jtree_put(doc);

	/* Delete Custom using its row Delete button + confirmation modal. */
	key(ATOM_KEY_TAB); /* Delete */
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_TAB); /* Remove */
	key(ATOM_KEY_ENTER);
	g_assert_null(menu_member(catalog_rows(), "quicklaunch.custom"));

	click(go.side, 1);
	g_assert_false(go_menu_editing());
	g_assert_cmpstr(route, ==, "apps");

	/* Clicking the header close X dismisses the menu. */
	close_r = atom_geometry(go.close_btn);
	atom__test_pointer(win, close_r.x + close_r.w / 2.0, close_r.y + close_r.h / 2.0);
	atom__test_button(win, true);
	atom__test_button(win, false);
	atom_win_render(win);
	g_assert_cmpint(closes, ==, 2);

	atom_del(win);
	go_menu_closed(win);
	atom_loop_iterate(atom_main_loop(), 0);

	menu_model_free(model);
	model = menu_model_new(defaults, extension);
	g_assert_true(menu_model_refresh(model));
	g_assert_cmpstr(program_shortcut(catalog_rows(), "/usr/bin/true"), ==, saved_app);
	g_assert_null(menu_member(catalog_rows(), "quicklaunch.custom"));
	g_assert_false(tam_jtree_get_boolean(menu_member(menu_member(catalog_rows(), "quicklaunch"), "followWorkspace")));
	menu_model_free(model);
	g_free(launched);
	g_free(launched_program);
	g_autofree char *lock_path = g_strconcat(extension, ".lock", NULL);
	g_assert_cmpint(g_unlink(lock_path), ==, 0);
	g_assert_cmpint(g_unlink(extension), ==, 0);
	g_assert_cmpint(g_unlink(defaults), ==, 0);
	g_assert_cmpint(g_unlink(app), ==, 0);
	g_assert_cmpint(g_rmdir(apps), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
	return 0;
}
