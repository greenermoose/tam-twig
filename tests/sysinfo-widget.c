/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/sysinfo-widget.c"

#include <assert.h>
#include <glib/gstdio.h>
#include <sys/stat.h>

static int close_calls;

static void record_close(void)
{
	close_calls++;
}

static void test_formatters(void)
{
	g_autofree char *u0 = format_uptime(90 * 60);
	g_autofree char *u1 = format_uptime(26 * 3600 + 15 * 60);
	assert(!strcmp(u0, "1h 30m"));
	assert(!strcmp(u1, "1d 2h 15m"));

	assert(!is_copyable_value(NULL));
	assert(!is_copyable_value(""));
	assert(!is_copyable_value("--"));
	assert(is_copyable_value("42.0°C"));
	assert(is_copyable_value("Test CPU"));

	double prev[] = {100, 20, 30, 40, 10, 0, 0};
	double cur[] = {200, 40, 50, 60, 20, 0, 0};
	/* diffs 100+20+20+20+10=170, idle 20+10=30 → ~82.4% */
	double usage = cpu_usage_from_delta(prev, cur, 5);
	assert(usage > 80.0 && usage < 85.0);
	assert(cpu_usage_from_delta(prev, prev, 5) < 0.0);

	dock_json *doc = dock_json_new_object();
	dock_json *system = dock_json_new_object();
	set_str(system, "vendor", "ASRock");
	set_str(system, "product", "B550M");
	dock_json_object_add(doc, "system", system);
	dock_json *cpu = dock_json_new_object();
	set_double(cpu, "usage_percent", 12.5);
	dock_json_object_add(doc, "cpu", cpu);
	dock_json *memory = dock_json_new_object();
	set_double(memory, "avail_gb", 8.0);
	dock_json_object_add(doc, "memory", memory);
	dock_json *storage = dock_json_new_object();
	set_double(storage, "free_gb", 120.5);
	dock_json_object_add(doc, "storage", storage);
	dock_json *network = dock_json_new_object();
	dock_json_object_add(network, "available", dock_json_new_boolean(true));
	set_str(network, "iface", "enp1s0");
	set_double(network, "rx_kbps", 1.5);
	set_double(network, "tx_kbps", 0.5);
	dock_json_object_add(doc, "network", network);
	g_autofree char *tip = build_tooltip(doc);
	assert(strstr(tip, "ASRock B550M"));
	assert(strstr(tip, "CPU 12.5%"));
	assert(strstr(tip, "8.0 GB available"));
	assert(strstr(tip, "120.5 GB free"));
	assert(strstr(tip, "enp1s0"));
	assert(strstr(tip, "fred.sysinfo v" SYSINFO_VERSION));
	dock_json_put(doc);

	/* Unavailable sensors / network fallback in tooltip and temp formatter */
	dock_json *empty = dock_json_new_object();
	dock_json *temps = dock_json_new_object();
	set_null(temps, "cpu");
	set_double(temps, "gpu", 51.2);
	g_autofree char *t_null = format_temp(temps, "cpu");
	g_autofree char *t_miss = format_temp(temps, "nvme");
	g_autofree char *t_gpu = format_temp(temps, "gpu");
	assert(!strcmp(t_null, "--"));
	assert(!strcmp(t_miss, "--"));
	assert(!strcmp(t_gpu, "51.2\xc2\xb0""C"));
	dock_json_put(temps);
	g_autofree char *empty_tip = build_tooltip(empty);
	assert(strstr(empty_tip, "System Hardware"));
	assert(strstr(empty_tip, "CPU --"));
	assert(strstr(empty_tip, "RAM --"));
	assert(strstr(empty_tip, "Disk --"));
	assert(strstr(empty_tip, "net unavailable"));
	dock_json_put(empty);
}

static void test_secure_cache(void)
{
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-sysinfo-XXXXXX", NULL);
	assert(tmp != NULL);
	g_free(cache_override);
	cache_override = g_build_filename(tmp, "cache", NULL);
	const char *payload = "{\"ok\":true}";
	assert(write_private_file("static_cache.json", payload, strlen(payload)));

	struct stat dir_st = {0}, file_st = {0};
	g_autofree char *cache_file = g_build_filename(cache_override, "static_cache.json", NULL);
	assert(stat(cache_override, &dir_st) == 0 && (dir_st.st_mode & 0777) == 0700);
	assert(stat(cache_file, &file_st) == 0 && (file_st.st_mode & 0777) == 0600);

	size_t len = 0;
	g_autofree char *bytes = read_private_file("static_cache.json", STATIC_CACHE_TTL, &len);
	assert(bytes != NULL);
	assert(len == strlen(payload));
	assert(!memcmp(bytes, payload, len));

	/* Path traversal & invalid names rejected */
	assert(!write_private_file("../escape", payload, strlen(payload)));
	assert(!read_private_file("../escape", -1, &len));
	assert(!write_private_file("sub/file", payload, strlen(payload)));
	assert(!write_private_file(".", payload, strlen(payload)));
	assert(!write_private_file("..", payload, strlen(payload)));
	assert(!write_private_file("", payload, strlen(payload)));

	/* Oversized payload rejected */
	g_autofree char *big = malloc(MAX_CACHE_BYTES + 2);
	assert(big != NULL);
	memset(big, 'x', MAX_CACHE_BYTES + 1);
	big[MAX_CACHE_BYTES + 1] = '\0';
	assert(!write_private_file("oversized.json", big, MAX_CACHE_BYTES + 1));

	/* Expired cache rejected when max_age is exceeded */
	struct timespec old_times[2] = {
		{ .tv_sec = time(NULL) - 120, .tv_nsec = 0 },
		{ .tv_sec = time(NULL) - 120, .tv_nsec = 0 }
	};
	assert(utimensat(AT_FDCWD, cache_file, old_times, 0) == 0);
	assert(read_private_file("static_cache.json", 30.0, &len) == NULL);

	/* World/group-readable file rejected */
	assert(write_private_file("static_cache.json", payload, strlen(payload)));
	assert(chmod(cache_file, 0644) == 0);
	assert(read_private_file("static_cache.json", -1, &len) == NULL);
	assert(g_unlink(cache_file) == 0);

	/* Symlink file rejected (O_NOFOLLOW) */
	g_autofree char *target = g_build_filename(tmp, "target.json", NULL);
	assert(g_file_set_contents(target, payload, -1, NULL));
	assert(chmod(target, 0600) == 0);
	assert(symlink(target, cache_file) == 0);
	assert(read_private_file("static_cache.json", -1, &len) == NULL);
	assert(g_unlink(cache_file) == 0);
	assert(g_unlink(target) == 0);

	/* Group/world-readable cache directory rejected */
	assert(chmod(cache_override, 0755) == 0);
	assert(!write_private_file("static_cache.json", payload, strlen(payload)));
	assert(chmod(cache_override, 0700) == 0);

	g_autofree char *cache_dir = g_strdup(cache_override);
	g_free(cache_override);
	cache_override = NULL;
	assert(g_rmdir(cache_dir) == 0);
	assert(g_rmdir(tmp) == 0);
}

static void test_offline_panel_and_actions(void)
{
	g_autofree char *tmp = g_dir_make_tmp("tam-dock-sysinfo-off-XXXXXX", NULL);
	assert(tmp != NULL);
	g_autofree char *fixture = g_build_filename(tmp, "fixture.json", NULL);
	const char *body =
		"{\"system\":{\"vendor\":\"Test\",\"product\":\"Box\",\"board\":\"MB\","
		"\"bios_version\":\"1\",\"bios_date\":\"2026\",\"ec_version\":\"--\","
		"\"chassis\":\"Desktop (x86_64)\",\"kernel\":\"Linux 7.3\",\"uptime\":\"1h 0m\"},"
		"\"cpu\":{\"model\":\"Test CPU\",\"topology\":\"8C / 16T\",\"usage_percent\":3.0,"
		"\"load_avg\":\"0.1, 0.2, 0.3\",\"governor\":\"performance\",\"cache\":\"32K / 1M\","
		"\"avg_freq_mhz\":3000,\"min_limit_mhz\":400,\"max_limit_mhz\":4500,"
		"\"power_profile\":\"balanced\",\"temp_c\":42.0},"
		"\"gpu\":{\"model\":\"GPU\",\"power_w\":12.0,\"clock_mhz\":1000,\"voltage_v\":1.0},"
		"\"temperatures\":{\"cpu\":42.0,\"gpu\":40.0,\"nvme\":null,\"wifi\":null,\"lan1\":null,\"lan2\":null},"
		"\"memory\":{\"total_gb\":32.0,\"used_gb\":10.0,\"avail_gb\":22.0,\"used_percent\":31.0,"
		"\"swap_total_gb\":8.0,\"swap_used_gb\":0.0,\"swap_used_percent\":0.0},"
		"\"storage\":{\"model\":\"SSD\",\"total_gb\":500.0,\"used_gb\":100.0,\"free_gb\":400.0,\"used_percent\":20.0},"
		"\"network\":{\"iface\":\"eth0\",\"rx_kbps\":0.0,\"tx_kbps\":0.0,\"available\":true},"
		"\"io\":{\"ethernet\":\"NIC\",\"wifi\":\"--\",\"graphics\":\"GPU\",\"audio\":\"HD Audio\","
		"\"usb_peripherals\":[\"Keyboard\"]}}";
	assert(g_file_set_contents(fixture, body, -1, NULL));
	g_setenv("TAMLINUX_SYSINFO_OFFLINE", "1", true);
	g_setenv("TAMLINUX_SYSINFO_FIXTURE", fixture, true);

	dock_json *settings = dock_json_new_object();
	sysinfo_start(NULL);
	sysinfo_update(settings, true);
	const char *tip = sysinfo_tooltip();
	assert(strstr(tip, "Test Box"));
	assert(strstr(tip, "CPU 3.0%"));

	/* Render full panel in an offscreen window */
	atom_widget *win = atom_win_offscreen(620, 720, 120);
	assert(win != NULL);
	close_calls = 0;
	assert(sysinfo_panel(win, record_close));
	assert(sysinfo_panel(NULL, NULL));

	/* Unavailable-sensors & integer urgent-threshold fixture */
	const char *minimal =
		"{\"system\":{\"vendor\":\"\",\"product\":\"\",\"board\":\"--\","
		"\"bios_version\":\"--\",\"bios_date\":\"--\",\"ec_version\":\"--\","
		"\"chassis\":\"Desktop (x86_64)\",\"kernel\":\"Linux 7.3\",\"uptime\":\"0h 5m\"},"
		"\"cpu\":{\"model\":\"Generic CPU\",\"topology\":\"4C / 4T\",\"usage_percent\":92,"
		"\"load_avg\":\"1.0, 0.8, 0.5\",\"governor\":\"powersave\",\"cache\":\"--\","
		"\"avg_freq_mhz\":null,\"min_limit_mhz\":400,\"max_limit_mhz\":null,"
		"\"power_profile\":\"power-saver\",\"temp_c\":null},"
		"\"gpu\":{\"model\":\"Integrated Graphics\",\"power_w\":null,\"clock_mhz\":null,\"voltage_v\":null},"
		"\"temperatures\":{\"cpu\":85,\"gpu\":null,\"nvme\":null,\"wifi\":null,\"lan1\":null,\"lan2\":null},"
		"\"memory\":{\"total_gb\":16.0,\"used_gb\":4.0,\"avail_gb\":12.0,\"used_percent\":25.0,"
		"\"swap_total_gb\":0.0,\"swap_used_gb\":0.0,\"swap_used_percent\":0.0},"
		"\"storage\":{\"model\":\"System Drive\",\"total_gb\":100.0,\"used_gb\":20.0,\"free_gb\":80.0,\"used_percent\":20.0},"
		"\"network\":{\"iface\":null,\"rx_kbps\":null,\"tx_kbps\":null,\"available\":false},"
		"\"io\":{\"ethernet\":\"--\",\"wifi\":\"--\",\"graphics\":\"Integrated Graphics\",\"audio\":\"HD Audio\","
		"\"usb_peripherals\":[]}}";
	assert(g_file_set_contents(fixture, minimal, -1, NULL));
	sysinfo_refresh();
	tip = sysinfo_tooltip();
	assert(strstr(tip, "System Hardware"));
	assert(strstr(tip, "CPU 92.0%"));
	assert(strstr(tip, "net unavailable"));

	/* Power profile helper checks when no daemon list is populated */
	assert(!profile_supported(NULL));
	assert(!profile_supported(""));
	assert(profile_supported("balanced"));

	/* Staged tam-launch-terminal btop launch succeeds and invokes close_cb */
	g_autofree char *bin_dir = g_build_filename(tmp, "bin", NULL);
	assert(g_mkdir_with_parents(bin_dir, 0700) == 0);
	g_autofree char *btop_log = g_build_filename(tmp, "btop.log", NULL);
	g_autofree char *term_bin = g_build_filename(bin_dir, "tam-launch-terminal", NULL);
	g_autofree char *script = g_strdup_printf("#!/bin/sh\nprintf '%%s\\n' \"$*\" > '%s'\n", btop_log);
	assert(g_file_set_contents(term_bin, script, -1, NULL));
	assert(chmod(term_bin, 0755) == 0);
	const char *old_bin = getenv("TAMLINUX_BIN");
	g_autofree char *saved_bin = old_bin ? g_strdup(old_bin) : NULL;
	const char *old_path = getenv("PATH");
	g_autofree char *saved_path = old_path ? g_strdup(old_path) : NULL;

	g_setenv("TAMLINUX_BIN", bin_dir, true);
	open_btop(win, NULL);
	assert(close_calls == 1);
	g_autofree char *logged = NULL;
	for (int i = 0; i < 50; i++) {
		if (g_file_get_contents(btop_log, &logged, NULL, NULL) && logged && *logged)
			break;
		struct timespec ts = { .tv_sec = 0, .tv_nsec = 20 * 1000 * 1000 };
		nanosleep(&ts, NULL);
		g_clear_pointer(&logged, g_free);
	}
	assert(logged && strstr(logged, "btop") != NULL);

	/* Failed btop launch keeps panel open (does not invoke close_cb) */
	g_setenv("TAMLINUX_BIN", "relative/invalid", true);
	g_setenv("PATH", "/nonexistent", true);
	open_btop(win, NULL);
	assert(close_calls == 1);

	if (saved_bin)
		g_setenv("TAMLINUX_BIN", saved_bin, true);
	else
		g_unsetenv("TAMLINUX_BIN");
	if (saved_path)
		g_setenv("PATH", saved_path, true);
	else
		g_unsetenv("PATH");

	atom_del(win);
	assert(!sysinfo_panel(NULL, NULL));

	/* Disable and re-enable lifecycle with settings object */
	sysinfo_update(settings, false);
	sysinfo_update(settings, true);
	sysinfo_stop();
	dock_json_put(settings);

	g_unsetenv("TAMLINUX_SYSINFO_OFFLINE");
	g_unsetenv("TAMLINUX_SYSINFO_FIXTURE");
	g_unlink(btop_log);
	g_unlink(term_bin);
	g_rmdir(bin_dir);
	g_unlink(fixture);
	g_rmdir(tmp);
}

int main(void)
{
	assert(atom_init() == 0);
	test_formatters();
	test_secure_cache();
	test_offline_panel_and_actions();
	puts("sysinfo-widget: ok");
	return 0;
}
