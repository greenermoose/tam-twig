/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "go-private.h"

#include <assert.h>
#include <glib/gstdio.h>

struct go_state go;
struct go_menu_host go_host;

/* Keep the test catalog out of the session's launch cache. */
void app_launch_list(GList *apps)
{
	(void)apps;
}

int main(void)
{
	g_autofree char *root = g_dir_make_tmp("tam-go-XXXXXX", NULL);
	assert(root);
	g_autofree char *dir = g_build_filename(root, "applications", NULL);
	assert(g_mkdir(dir, 0700) == 0);
	g_setenv("XDG_DATA_HOME", root, TRUE);
	g_setenv("XDG_DATA_DIRS", root, TRUE);

	/* Case-insensitive sorting interleaves the two exact matches. */
	const char *names[] = {"Probe", "probe", "Probe", "Probe"};
	const char *commands[] = {"true", "false", "echo", "echo"};
	for (size_t i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree char *file = g_strdup_printf("%s/%zu.desktop", dir, i);
		g_autofree char *text = g_strdup_printf(
			"[Desktop Entry]\nType=Application\nName=%s\nExec=/usr/bin/%s\n",
			names[i], commands[i]);
		assert(g_file_set_contents(file, text, -1, NULL));
	}

	go_load_apps();
	g_autoptr(GPtrArray) rows = g_ptr_array_new_with_free_func(go_row_free);
	go_add_found(rows, "probe");
	assert(rows->len == 3);
	assert(!strcmp(go_at(rows, 0)->where, "true"));
	assert(!strcmp(go_at(rows, 1)->where, "Program"));
	assert(!strcmp(go_at(rows, 2)->where, "echo"));
	g_clear_pointer(&go.apps, g_ptr_array_unref);
	for (size_t i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree char *file = g_strdup_printf("%s/%zu.desktop", dir, i);
		assert(g_unlink(file) == 0);
	}
	assert(g_rmdir(dir) == 0);
	assert(g_rmdir(root) == 0);
	return 0;
}
