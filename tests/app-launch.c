/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A menu button starts its desktop entry without gtk-launch. */
#define _POSIX_C_SOURCE 200809L
#include "app-launch.h"

#include <assert.h>
#include <glib.h>
#include <glib/gstdio.h>

static char *wait_for(const char *path)
{
	char *text = NULL;
	for (int i = 0; i < 500; i++) {
		if (g_file_get_contents(path, &text, NULL, NULL) && strchr(text, '\n'))
			return text;
		g_clear_pointer(&text, g_free);
		g_usleep(10000);
	}
	return NULL;
}

int main(void)
{
	char *root = g_dir_make_tmp("tam-app-launch-XXXXXX", NULL);
	assert(root);
	char *apps = g_build_filename(root, "applications", NULL);
	char *entry = g_build_filename(apps, "probe.desktop", NULL);
	char *wrapper = g_build_filename(root, "tam-app", NULL);
	char *ran = g_build_filename(root, "ran", NULL);
	char *wrapped = g_build_filename(root, "wrapped", NULL);
	assert(g_mkdir(apps, 0700) == 0);
	char *text = g_strdup_printf("[Desktop Entry]\nType=Application\nName=Probe\n"
		"Exec=sh -c 'echo ran >%s'\n", ran);
	assert(g_file_set_contents(entry, text, -1, NULL));
	g_free(text);
	/* A stand-in tam-app that records its arguments, then runs them. */
	text = g_strdup_printf("#!/bin/sh\necho \"$*\" >%s\nshift\nexec \"$@\"\n", wrapped);
	assert(g_file_set_contents(wrapper, text, -1, NULL));
	g_free(text);
	assert(g_chmod(wrapper, 0700) == 0);
	char *path = g_strdup_printf("%s:%s", root, g_getenv("PATH"));
	g_setenv("PATH", path, TRUE);
	g_setenv("XDG_DATA_HOME", root, TRUE);

	char *tui = g_build_filename(apps, "tui.desktop", NULL);
	assert(g_file_set_contents(tui, "[Desktop Entry]\nType=Application\nName=Tui\n"
		"Terminal=true\nPath=/usr\nExec=sh \"two words\" 100%% %F\n", -1, NULL));
	assert(!app_launch("no-such-entry.desktop", false));

	assert(app_launch("probe.desktop", false));
	char *got = wait_for(ran);
	assert(got && strcmp(got, "ran\n") == 0);
	assert(!g_file_test(wrapped, G_FILE_TEST_EXISTS));
	g_free(got);
	assert(g_unlink(ran) == 0);

	assert(app_launch("probe.desktop", true));
	got = wait_for(ran);
	assert(got);
	g_free(got);
	got = wait_for(wrapped);
	char *want = g_strdup_printf("-- /usr/bin/gio launch %s\n", entry);
	assert(got && strcmp(got, want) == 0);
	g_free(got);
	g_free(want);

	/* A terminal program goes to the Tamlinux terminal, without field codes. */
	char *terminal = g_build_filename(root, "tam-launch-terminal", NULL);
	text = g_strdup_printf("#!/bin/sh\necho \"$*\" >%s\n", wrapped);
	assert(g_file_set_contents(terminal, text, -1, NULL));
	g_free(text);
	assert(g_chmod(terminal, 0700) == 0);
	assert(g_unlink(wrapped) == 0);
	assert(app_launch("tui.desktop", true));
	got = wait_for(wrapped);
	assert(got && strcmp(got, "--dir=/usr -e sh two words 100%\n") == 0);
	g_free(got);
	g_unlink(terminal);
	g_unlink(tui);
	g_free(terminal);
	g_free(tui);

	g_unlink(ran);
	g_unlink(wrapped);
	g_unlink(wrapper);
	g_unlink(entry);
	g_rmdir(apps);
	g_rmdir(root);
	g_free(path);
	g_free(root);
	g_free(apps);
	g_free(entry);
	g_free(wrapper);
	g_free(ran);
	g_free(wrapped);
	return 0;
}
