/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "app-launch.h"
#include "launch-notice.h"

#include <gio/gdesktopappinfo.h>
#include <tam.h>

/* A word of the Exec line without its field codes: no files are passed. "%%"
 * is a percent sign and "%c" the program's name. NULL when nothing is left of
 * a word that was only a code. */
static char *exec_word(const char *word, const char *name)
{
	GString *out = g_string_new(NULL);
	bool code = false;
	for (const char *p = word; *p; p++) {
		if (*p != '%' || !p[1]) {
			g_string_append_c(out, *p);
			continue;
		}
		p++;
		if (*p == '%') {
			g_string_append_c(out, '%');
		} else {
			code = true;
			if (*p == 'c')
				g_string_append(out, name);
		}
	}
	bool empty = code && !out->len;
	char *text = g_string_free(out, FALSE);
	if (empty)
		g_clear_pointer(&text, g_free);
	return text;
}

/* The words of the Exec line, or NULL. */
static GPtrArray *exec_words(GDesktopAppInfo *app)
{
	const char *exec = g_app_info_get_commandline(G_APP_INFO(app));
	char **words = NULL;
	if (!exec || !g_shell_parse_argv(exec, NULL, &words, NULL))
		return NULL;
	GPtrArray *argv = g_ptr_array_new_with_free_func(g_free);
	for (char **word = words; *word; word++) {
		char *text = exec_word(*word, g_app_info_get_name(G_APP_INFO(app)));
		if (text)
			g_ptr_array_add(argv, text);
	}
	g_strfreev(words);
	if (!argv->len)
		g_clear_pointer(&argv, g_ptr_array_unref);
	return argv;
}

/* The command as it would be typed. A program behind one that runs others has
 * the name of its desktop entry. */
static char *command_name(GDesktopAppInfo *app, GPtrArray *words)
{
	static const char *const runners[] = {"sh", "bash", "flatpak", "gio",
		"python", "python3", "java", "electron", NULL};
	const char *id = g_app_info_get_id(G_APP_INFO(app));
	guint at = 0;
	if (words && !strcmp(words->pdata[0], "env"))
		for (at = 1; at < words->len && strchr(words->pdata[at], '='); at++)
			;
	char *name = words && at < words->len ? g_path_get_basename(words->pdata[at]) : NULL;
	if (!name || g_strv_contains(runners, name) || g_str_has_prefix(name, "tam-launch-") ||
	    name[strcspn(name, " \t")]) {
		g_free(name);
		name = g_strndup(id, strlen(id) - strlen(".desktop"));
	}
	return name;
}

/* The application ID that the program's window is expected to have. */
static char *window_app_id(GDesktopAppInfo *app)
{
	const char *id = g_app_info_get_id(G_APP_INFO(app));
	const char *class = g_desktop_app_info_get_startup_wm_class(app);
	return class && *class ? g_strdup(class) :
		g_strndup(id, strlen(id) - strlen(".desktop"));
}

/* Like tam_spawn_detached, with the launch's ID in the environment. */
static bool start(GPtrArray *argv, const struct launch_notice *notice)
{
	tam_proc_opts_t opts = {.env = notice->id[0] ? notice->env : NULL};
	return tam_spawn_detached_opts((const char *const *)argv->pdata, &opts) == 0;
}

/* A terminal program's command runs in the chosen Tamlinux terminal: GIO only
 * knows other projects' terminals. tam-launch-terminal adds the scope itself.
 * Another program runs as its Exec line says. GIO would ask D-Bus to start
 * some of them, and then nobody knows which process it is. */
bool app_launch(const char *id, bool in_session)
{
	GDesktopAppInfo *app = g_desktop_app_info_new(id);
	const char *file = app ? g_desktop_app_info_get_filename(app) : NULL;
	bool started = false;
	if (file) {
		bool terminal = g_desktop_app_info_get_boolean(app, "Terminal");
		GPtrArray *words = exec_words(app);
		char *path = g_desktop_app_info_get_string(app, "Path");
		GPtrArray *argv = g_ptr_array_new_with_free_func(g_free);
		if (terminal) {
			g_ptr_array_add(argv, g_strdup("tam-launch-terminal"));
			g_ptr_array_add(argv, g_strdup_printf("--dir=%s",
				path && *path ? path : g_get_home_dir()));
			g_ptr_array_add(argv, g_strdup("-e"));
		} else if (in_session) {
			g_ptr_array_add(argv, g_strdup("tam-app"));
			g_ptr_array_add(argv, g_strdup("--"));
		}
		if (words && path && *path && !terminal) {
			g_ptr_array_add(argv, g_strdup("/usr/bin/env"));
			g_ptr_array_add(argv, g_strdup("-C"));
			g_ptr_array_add(argv, g_strdup(path));
		}
		for (guint i = 0; words && i < words->len; i++)
			g_ptr_array_add(argv, g_strdup(words->pdata[i]));
		if (!words && !terminal) { /* started over D-Bus only */
			g_ptr_array_add(argv, g_strdup("/usr/bin/gio"));
			g_ptr_array_add(argv, g_strdup("launch"));
			g_ptr_array_add(argv, g_strdup(file));
		}
		g_ptr_array_add(argv, NULL);
		struct launch_notice notice = {0};
		if (words && in_session) {
			/* The window is the terminal's: typed at a prompt, the same
			 * command opens none, so it is not known by its own name. */
			char *name = terminal ? g_strdup(id) : command_name(app, words);
			char *app_id = terminal ? NULL : window_app_id(app);
			launch_notice_send(&notice, name, app_id,
				g_app_info_get_display_name(G_APP_INFO(app)));
			g_free(app_id);
			g_free(name);
		}
		if (words || !terminal)
			started = start(argv, &notice);
		if (!started)
			launch_notice_end(&notice);
		g_ptr_array_unref(argv);
		if (words)
			g_ptr_array_unref(words);
		g_free(path);
	}
	g_clear_object(&app);
	return started;
}

/* One line for each program that opens a window of its own. Of several entries
 * with one command, the plainest names it. */
void app_launch_list(GList *apps)
{
	GHashTable *lines = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	GHashTable *lengths = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (GList *it = apps; it; it = it->next) {
		if (!G_IS_DESKTOP_APP_INFO(it->data))
			continue;
		GDesktopAppInfo *app = it->data;
		const char *id = g_app_info_get_id(it->data);
		const char *label = g_app_info_get_display_name(it->data);
		if (!id || !g_str_has_suffix(id, ".desktop") || !label ||
		    strpbrk(label, "\t\r\n") || !g_app_info_should_show(it->data) ||
		    g_desktop_app_info_get_boolean(app, "Terminal"))
			continue;
		GPtrArray *words = exec_words(app);
		if (!words)
			continue;
		char *name = command_name(app, words), *app_id = window_app_id(app);
		guint had = GPOINTER_TO_UINT(g_hash_table_lookup(lengths, name));
		if ((!had || words->len < had) && !strpbrk(app_id, " \t\r\n")) {
			g_hash_table_replace(lengths, g_strdup(name), GUINT_TO_POINTER(words->len));
			g_hash_table_replace(lines, g_strdup(name),
				g_strdup_printf("%s\t%s\t%s\n", name, app_id, label));
		}
		g_free(name);
		g_free(app_id);
		g_ptr_array_unref(words);
	}
	GList *names = g_list_sort(g_hash_table_get_keys(lines), (GCompareFunc)g_strcmp0);
	GString *text = g_string_new(NULL);
	for (GList *it = names; it; it = it->next)
		g_string_append(text, g_hash_table_lookup(lines, it->data));
	launch_programs_save(text->str);
	g_string_free(text, TRUE);
	g_list_free(names);
	g_hash_table_unref(lines);
	g_hash_table_unref(lengths);
}

void app_launch_first_list(void *unused)
{
	(void)unused;
	if (launch_programs_saved())
		return;
	GList *apps = g_app_info_get_all();
	app_launch_list(apps);
	g_list_free_full(apps, g_object_unref);
}
