/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../src/keyboard-widget.c"

#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>

#define ROW(name, layouts, active, index) \
	"keyboard\tname=" name "\tlayout=" layouts "\tactive_keymap=" active \
	"\tactive_layout_index=" index "\tmain=0\n"

static void test_pane_helper_resolution(void)
{
	char tmpl[] = "/tmp/tam-kb-bin-XXXXXX";
	char *dir = mkdtemp(tmpl);
	assert(dir != NULL);
	g_autofree char *fake_pane = g_build_filename(dir, "tam-pane", NULL);
	assert(g_file_set_contents(fake_pane, "#!/bin/sh\nexit 0\n", -1, NULL));
	assert(chmod(fake_pane, 0755) == 0);
	g_autofree char *session_pane = g_build_filename(dir, "session-tam-pane", NULL);
	assert(g_file_set_contents(session_pane, "#!/bin/sh\nexit 0\n", -1, NULL));
	assert(chmod(session_pane, 0755) == 0);
	g_unsetenv("TAM_PANE_BIN");

	assert(g_setenv("TAMLINUX_BIN", dir, TRUE));
	char *resolved = keyboard_pane_bin();
	assert(resolved && strcmp(resolved, fake_pane) == 0);
	free(resolved);

	/* The session's compositor binary wins over TAMLINUX_BIN, so the
	 * widget talks to tam-pane with the same build that is running. */
	assert(g_setenv("TAM_PANE_BIN", session_pane, TRUE));
	char *session = keyboard_pane_bin();
	assert(session && strcmp(session, session_pane) == 0);
	free(session);

	/* A relative or missing TAM_PANE_BIN falls back to the helper search. */
	assert(g_setenv("TAM_PANE_BIN", "relative/tam-pane", TRUE));
	char *relative = keyboard_pane_bin();
	assert(relative && strcmp(relative, fake_pane) == 0);
	free(relative);
	assert(g_setenv("TAM_PANE_BIN", "/nonexistent/tam-pane", TRUE));
	char *missing = keyboard_pane_bin();
	assert(missing && strcmp(missing, fake_pane) == 0);
	free(missing);
	g_unsetenv("TAM_PANE_BIN");

	/* Relative TAMLINUX_BIN must be rejected rather than resolving cwd. */
	assert(g_setenv("TAMLINUX_BIN", "relative/bin", TRUE));
	char *rejected = keyboard_pane_bin();
	assert(rejected == NULL);

	g_unsetenv("TAMLINUX_BIN");
	unlink(fake_pane);
	unlink(session_pane);
	rmdir(dir);
}

int main(void)
{
	assert(!parse_keyboards(""));
	assert(!parse_keyboards("not a keyboard\n"));
	assert(!parse_keyboards("keyboard\tname=Keyboard\tlayout=English (US),German\tactive_keymap=German\tactive_layout_index=1"));
	assert(!parse_keyboards(ROW("Keyboard", "English (US)", "English (US)", "0")));
	assert(!parse_keyboards(ROW("Keyboard", "One, with comma", "One, with comma", "0")));
	assert(!parse_keyboards(ROW("Keyboard", "English (US),German", "German", "-1")));
	assert(!parse_keyboards(ROW("Power Button", "English (US),German", "German", "1")));
	assert(!parse_keyboards(ROW("Lid Switch", "English (US),German", "German", "1")));
	assert(!parse_keyboards(ROW("Video Bus", "English (US),German", "German", "1")));
	assert(!parse_keyboards(ROW("virtual-keyboard", "English (US),German", "German", "1")));
	assert(!parse_keyboards(ROW("hl-virtual-keyboard-test", "English (US),German", "German", "1")));

	g_autofree char *layout = parse_keyboards(
		ROW("Keyboard", "English (US),German", "English (US)", "0")
		ROW("Other Keyboard", "English (US),German", "German", "1")
		ROW("Sleep Button", "English (US),German", "English (US)", "2"));
	assert(layout && !strcmp(layout, "German"));
	g_autofree char *fallback = short_label("Portuguese (Brazil)");
	assert(!strcmp(fallback, "POR"));

	briefs = parse_briefs("- name: bogus\n  brief: zzz\n  description: German\n"
		"- layout: 'us'\n  variant: ''\n  brief: 'en'\n  description: English (US)\n"
		"- layout: 'mm'\n  variant: 'zawgyi'\n  brief: 'my-zwg'\n"
		"  description: Burmese (Zawgyi)\n");
	assert(g_hash_table_size(briefs) == 2);
	g_autofree char *en = short_label("English (US)");
	g_autofree char *my = short_label("Burmese (Zawgyi)");
	assert(!strcmp(en, "EN") && !strcmp(my, "MY"));
	g_hash_table_unref(briefs);

	test_pane_helper_resolution();
	puts("keyboard layout snapshot, helper and label checks passed");
}
