/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "app-launch.h"

#include <gio/gdesktopappinfo.h>
#include <tam.h>

/* A terminal program's command runs in the chosen Tamlinux terminal: GIO only
 * knows other projects' terminals. tam-launch-terminal adds the scope itself.
 * No files are passed, so the Exec line's field codes are dropped. */
static bool launch_in_terminal(GDesktopAppInfo *app)
{
	const char *exec = g_app_info_get_commandline(G_APP_INFO(app));
	char **words = NULL;
	if (!exec || !g_shell_parse_argv(exec, NULL, &words, NULL))
		return false;
	char *path = g_desktop_app_info_get_string(app, "Path");
	char *dir = g_strdup_printf("--dir=%s", path && *path ? path : g_get_home_dir());
	GPtrArray *argv = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(argv, g_strdup("tam-launch-terminal"));
	g_ptr_array_add(argv, g_strdup(dir));
	g_ptr_array_add(argv, g_strdup("-e"));
	for (char **word = words; *word; word++) {
		if ((*word)[0] == '%' && (*word)[1] != '%' && (*word)[1] && !(*word)[2])
			continue;
		/* "%%" is a literal percent sign wherever it stands. */
		char **parts = g_strsplit(*word, "%%", -1);
		g_ptr_array_add(argv, g_strjoinv("%", parts));
		g_strfreev(parts);
	}
	g_ptr_array_add(argv, NULL);
	bool started = tam_spawn_detached((const char *const *)argv->pdata) == 0;
	g_ptr_array_unref(argv);
	g_strfreev(words);
	g_free(dir);
	g_free(path);
	return started;
}

/* gio comes with GLib, so it is there on systems without GTK, which have no
 * gtk-launch. It takes a desktop file's path rather than its id. */
bool app_launch(const char *id, bool in_session)
{
	GDesktopAppInfo *app = g_desktop_app_info_new(id);
	const char *file = app ? g_desktop_app_info_get_filename(app) : NULL;
	bool started = false;
	if (file && g_desktop_app_info_get_boolean(app, "Terminal")) {
		started = launch_in_terminal(app);
	} else if (file) {
		const char *argv[] = {"tam-app", "--", "/usr/bin/gio", "launch", file, NULL};
		started = tam_spawn_detached(in_session ? argv : argv + 2) == 0;
	}
	g_clear_object(&app);
	return started;
}
