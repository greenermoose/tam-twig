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

static void run_action(const char *action, bool capture)
{
	(void)capture;
	g_free(launched);
	launched = g_strdup(action);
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

static const char *desktop_shortcut(tam_jtree *rows)
{
	tam_jtree_object_foreach(rows, id, row) {
		if (!strcmp(menu_string(row, "desktop"), "test-app.desktop"))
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
		.catalog = catalog_rows, .catalog_revision = revision, .save_shortcut = save_shortcut,
		.run_action = run_action, .close_menu = close_menu, .search_changed = search_changed,
		.popup_key_filter = popup_key_filter,
	});
	atom_widget *win = atom_win_offscreen(400, 420, 120);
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

	/* Add Item, filter the Apps picker, choose the app, and save. */
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_T);
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_ENTER);
	g_autofree char *saved_app = g_strdup(desktop_shortcut(catalog_rows()));
	g_assert_nonnull(saved_app);
	key(ATOM_KEY_ESC);
	g_assert_false(go_menu_editing());
	click(go.list, 1);
	g_assert_cmpstr(launched, ==, "test-app.desktop");
	g_assert_cmpint(closes, ==, 1);

	/* Enter the editor by keyboard, select the command, and replace it. */
	key(ATOM_KEY_TAB);
	key(ATOM_KEY_ENTER);
	g_assert_true(go_menu_editing());
	key(ATOM_KEY_TAB); /* Done */
	key(ATOM_KEY_TAB); /* Custom */
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_TAB); /* Command */
	key(ATOM_KEY_END);
	key(ATOM_KEY_SPACE);
	key(ATOM_KEY_A);
	key(ATOM_KEY_ENTER);
	g_assert_cmpstr(menu_string(menu_member(catalog_rows(), "quicklaunch.custom"), "action"), ==, "true a");

	/* A new custom command appears beside the existing app and command. */
	key(ATOM_KEY_ENTER); /* Add Item */
	key(ATOM_KEY_TAB); /* Apps list */
	key(ATOM_KEY_TAB); /* Custom Command */
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_X);
	key(ATOM_KEY_TAB); /* Command */
	key(ATOM_KEY_Y);
	key(ATOM_KEY_ENTER);
	g_assert_cmpuint(tam_jtree_object_length(catalog_rows()), ==, 6);

	/* Remove the command using the editor's confirmation. */
	key(ATOM_KEY_TAB);
	key(ATOM_KEY_TAB);
	key(ATOM_KEY_ENTER);
	for (int i = 0; i < 4; i++)
		key(ATOM_KEY_TAB);
	key(ATOM_KEY_ENTER);
	key(ATOM_KEY_TAB);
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
	g_assert_cmpstr(desktop_shortcut(catalog_rows()), ==, saved_app);
	g_assert_null(menu_member(catalog_rows(), "quicklaunch.custom"));
	menu_model_free(model);
	g_free(launched);
	g_autofree char *lock_path = g_strconcat(extension, ".lock", NULL);
	g_assert_cmpint(g_unlink(lock_path), ==, 0);
	g_assert_cmpint(g_unlink(extension), ==, 0);
	g_assert_cmpint(g_unlink(defaults), ==, 0);
	g_assert_cmpint(g_unlink(app), ==, 0);
	g_assert_cmpint(g_rmdir(apps), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
	return 0;
}
