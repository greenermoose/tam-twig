/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Count the programs the widget starts instead of running them. */
#define tam_exec_start test_exec_start
#define tam_spawn_detached test_spawn_detached
#include "../src/monitor-widget.c"

#include <assert.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <sys/stat.h>

static void test_parse_state_and_align(void)
{
	const char *json =
		"{\"focusedMonitor\":\"DP-1\",\"displays\":["
		"{\"name\":\"HDMI-A-1\",\"description\":\"HP 22cwa\",\"width\":1920,\"height\":1080,"
		"\"refreshRate\":60.0,\"x\":3584,\"y\":72,\"scale\":1.0,\"transform\":0,"
		"\"enabled\":true,\"focused\":false,\"dpmsStatus\":true,\"vrr\":false,"
		"\"workspace\":\"1\",\"brightness\":95,\"brightnessAvailable\":true},"
		"{\"name\":\"DP-2\",\"description\":\"MSI MP161\",\"width\":1920,\"height\":1080,"
		"\"refreshRate\":60.0,\"x\":0,\"y\":288,\"scale\":1.25,\"transform\":0,"
		"\"enabled\":true,\"focused\":false,\"dpmsStatus\":true,\"vrr\":false,"
		"\"workspace\":\"1\",\"brightness\":95,\"brightnessAvailable\":true},"
		"{\"name\":\"DP-1\",\"description\":\"DELL S2725DSM\",\"width\":2560,\"height\":1440,"
		"\"refreshRate\":59.95,\"x\":1536,\"y\":0,\"scale\":1.25,\"transform\":0,"
		"\"enabled\":true,\"focused\":true,\"dpmsStatus\":true,\"vrr\":false,"
		"\"workspace\":\"1\",\"brightness\":71,\"brightnessAvailable\":true}]}";
	assert(parse_state_json(json, strlen(json)));
	assert(live_count == 3);
	/* Sorted left-to-right by x: DP-2, DP-1, HDMI-A-1 */
	assert(strcmp(live_mons[0].name, "DP-2") == 0);
	assert(strcmp(live_mons[1].name, "DP-1") == 0);
	assert(strcmp(live_mons[2].name, "HDMI-A-1") == 0);
	assert(live_mons[1].focused && live_mons[1].brightness == 71);

	recompute_positions(live_mons, live_count, ALIGN_BOTTOM);
	assert(live_mons[0].x == 0 && live_mons[0].y == 288);
	assert(live_mons[1].x == 1536 && live_mons[1].y == 0);
	assert(live_mons[2].x == 3584 && live_mons[2].y == 72);

	g_autofree char *out = serialize_layout_json(live_mons, live_count);
	assert(strstr(out, "\"DP-2\"") && strstr(out, "\"DP-1\"") && strstr(out, "\"HDMI-A-1\""));
}

static void test_parse_profiles_and_text_size(void)
{
	const char *p = "{\"profiles\":[{\"id\":\"user:Default\",\"name\":\"Default\"}],\"ok\":true}";
	assert(parse_profiles_json(p, strlen(p)));
	assert(profile_count == 1);
	assert(strcmp(profiles[0].id, "user:Default") == 0);
	assert(parse_text_size_output("text size: 12 px\ngtk text-scaling-factor: 1.0\n") == 12);
	assert(parse_text_size_output("garbage") == -1);
}

static void test_dpms_argv_and_identify_formatting(void)
{
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-mon-bin-XXXXXX", NULL);
	assert(tmp);
	g_autofree char *pane = g_build_filename(tmp, "tam-pane", NULL);
	assert(g_file_set_contents(pane, "#!/bin/sh\nexit 0\n", -1, NULL));
	assert(g_chmod(pane, 0755) == 0);
	/* A live session exports its own compositor, which would win. */
	g_unsetenv("TAM_PANE_BIN");
	g_setenv("TAMLINUX_BIN", tmp, true);

	GPtrArray *argv = build_dpms_argv("DP-2", false);
	/* Tail of argv before NULL: <pane> msg dispatch dpms off DP-2 */
	assert(argv->len >= 7);
	size_t base = argv->len - 7;
	assert(!strcmp(g_ptr_array_index(argv, base + 0), pane));
	assert(!strcmp(g_ptr_array_index(argv, base + 1), "msg"));
	assert(!strcmp(g_ptr_array_index(argv, base + 2), "dispatch"));
	assert(!strcmp(g_ptr_array_index(argv, base + 3), "dpms"));
	assert(!strcmp(g_ptr_array_index(argv, base + 4), "off"));
	assert(!strcmp(g_ptr_array_index(argv, base + 5), "DP-2"));
	assert(g_ptr_array_index(argv, base + 6) == NULL);
	g_ptr_array_unref(argv);

	argv = build_dpms_argv("DP-2", true);
	base = argv->len - 7;
	assert(!strcmp(g_ptr_array_index(argv, base + 4), "on"));
	assert(!strcmp(g_ptr_array_index(argv, base + 5), "DP-2"));
	g_ptr_array_unref(argv);

	g_autofree char *empty_msg = format_identify_message(NULL, 0);
	assert(!strcmp(empty_msg, "No connected displays to identify."));
	g_autofree char *one_msg = format_identify_message(live_mons, 1);
	assert(!strcmp(one_msg, "Displays: Single = DP-2"));
	g_autofree char *three_msg = format_identify_message(live_mons, 3);
	assert(!strcmp(three_msg, "Displays: Left = DP-2  |  Center = DP-1  |  Right = HDMI-A-1"));

	g_unsetenv("TAMLINUX_BIN");
	g_unlink(pane);
	g_rmdir(tmp);
}

static void test_installed_helper_resolution_no_checkout_fallback(void)
{
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-mon-stage-XXXXXX", NULL);
	assert(tmp);
	g_autofree char *plug_dir = g_build_filename(tmp, "plugins", "fred.monitor", NULL);
	g_autofree char *host_dir = g_build_filename(tmp, "host", NULL);
	assert(g_mkdir_with_parents(plug_dir, 0755) == 0);
	assert(g_mkdir_with_parents(host_dir, 0755) == 0);
	g_autofree char *layout_bin = g_build_filename(plug_dir, "fred-monitor-layout", NULL);
	assert(g_file_set_contents(layout_bin, "#!/bin/sh\nexit 0\n", -1, NULL));
	assert(g_chmod(layout_bin, 0755) == 0);

	g_autofree char *plugins_root = g_build_filename(tmp, "plugins", NULL);
	g_setenv("TAMLINUX_PLUGINS_DIR", plugins_root, true);
	g_setenv("TAMLINUX_COMPOSITOR_COMMANDS", host_dir, true);

	g_autofree char *found_helper = find_monitor_helper("fred-monitor-layout");
	assert(found_helper && !strcmp(found_helper, layout_bin));
	g_autofree char *missing_helper = find_monitor_helper("fred-monitor-nonexistent");
	assert(missing_helper == NULL);
	g_autofree char *found_host = find_compositor_commands_dir();
	assert(found_host && !strcmp(found_host, host_dir));

	/* Pointing TAMLINUX_PLUGINS_DIR to an empty dir must not fall back to a checkout. */
	g_setenv("TAMLINUX_PLUGINS_DIR", host_dir, true);
	g_autofree char *no_fallback = find_monitor_helper("fred-monitor-layout");
	assert(no_fallback == NULL);

	g_unsetenv("TAMLINUX_PLUGINS_DIR");
	g_unsetenv("TAMLINUX_COMPOSITOR_COMMANDS");
	g_unlink(layout_bin);
	g_rmdir(plug_dir);
	g_rmdir(plugins_root);
	g_rmdir(host_dir);
	g_rmdir(tmp);
}

static int starts;

tam_exec_proc_t *test_exec_start(struct tam_loop *loop, const char *const argv[],
	const tam_exec_opts_t *opts, tam_exec_done_fn done, void *data)
{
	(void)loop; (void)argv; (void)opts; (void)done;
	starts++;
	g_free(data);
	return NULL;
}

int test_spawn_detached(const char *const argv[])
{
	(void)argv;
	starts++;
	return 1;
}

static int start_everything(void)
{
	char name[] = "DP-9";
	starts = 0;
	monitor_refresh();
	set_text_size(14);
	set_brightness(name, 40);
	run_dpms(name, false);
	reset_mon_cb(NULL, name);
	run_layout_cmd("preview", NULL, "{}");
	identify_cb(NULL, NULL);
	return starts;
}

static void test_offline_starts_no_program(void)
{
	static const char *const helpers[] = {
		"fred-monitor-state", "fred-monitor-layout", "fred-monitor-reset",
		"tam-display-text-size", "tam-notification-send", "tam-pane"
	};
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-mon-offline-XXXXXX", NULL);
	assert(tmp);
	g_autofree char *dir = g_build_filename(tmp, "fred.monitor", NULL);
	assert(g_mkdir_with_parents(dir, 0755) == 0);
	for (size_t i = 0; i < G_N_ELEMENTS(helpers); i++) {
		g_autofree char *path = g_build_filename(i < 3 ? dir : tmp, helpers[i], NULL);
		assert(g_file_set_contents(path, "#!/bin/sh\nexit 0\n", -1, NULL));
		assert(g_chmod(path, 0755) == 0);
	}
	g_autofree char *fixture = g_build_filename(tmp, "state.json", NULL);
	assert(g_file_set_contents(fixture,
		"{\"displays\":[{\"name\":\"DP-9\",\"width\":800,\"height\":600,"
		"\"scale\":1.0,\"enabled\":true,\"brightness\":55}]}", -1, NULL));
	g_setenv("TAMLINUX_PLUGINS_DIR", tmp, true);
	g_setenv("TAMLINUX_BIN", tmp, true);

	/* Three polls and one program for each of the six actions. */
	assert(start_everything() == 9);

	g_setenv("TAMLINUX_MONITOR_OFFLINE", "1", true);
	g_setenv("TAMLINUX_MONITOR_FIXTURE", fixture, true);
	assert(start_everything() == 0);
	assert(live_count == 1 && !strcmp(live_mons[0].name, "DP-9"));
	assert(live_mons[0].brightness == 40);

	g_unsetenv("TAMLINUX_MONITOR_OFFLINE");
	g_unsetenv("TAMLINUX_MONITOR_FIXTURE");
	g_unsetenv("TAMLINUX_PLUGINS_DIR");
	g_unsetenv("TAMLINUX_BIN");
	for (size_t i = 0; i < G_N_ELEMENTS(helpers); i++) {
		g_autofree char *path = g_build_filename(i < 3 ? dir : tmp, helpers[i], NULL);
		g_unlink(path);
	}
	g_unlink(fixture);
	g_rmdir(dir);
	g_rmdir(tmp);
}

int main(void)
{
	test_parse_state_and_align();
	test_parse_profiles_and_text_size();
	test_dpms_argv_and_identify_formatting();
	test_installed_helper_resolution_no_checkout_fallback();
	test_offline_starts_no_program();
	puts("monitor-widget: ok");
	return 0;
}
