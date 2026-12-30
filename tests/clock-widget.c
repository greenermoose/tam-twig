/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "clock-widget.h"
#include "clock-private.h"
#include "dock-data.h"

#include <assert.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <tam.h>
#include <unistd.h>

static void expect_format(GDateTime *date, const char *pattern, const char *expected)
{
	g_autofree char *result = clock_format(date, pattern);
	assert(!strcmp(result, expected));
}


static void clock_helpers(const char *dir)
{
	g_autofree char *file = g_build_filename(dir, "settings.json", NULL);
	tam_jtree *doc = tam_jtree_parse("{\"version\":1,\"entries\":{\"fred.clock\":"
		"{\"id\":\"fred.clock\",\"format\":\"HH:mm\"},\"other\":{\"kept\":true}}}");
	tam_jtree *values = tam_jtree_parse("{\"birthYear\":1980,\"lifeExpectancy\":85,"
		"\"weekStartDay\":\"sunday\",\"showYearBar\":false,\"showLifeBar\":true,"
		"\"showWeekNumbers\":false,\"id\":\"evil\"}");
	assert(dock_save_settings(file, doc, "fred.clock", values));
	assert(!dock_save_settings(file, doc, "fred.clock", NULL));
	tam_jtree_put(values);
	tam_jtree_put(doc);
	tam_jtree *saved = tam_jtree_from_file(file);
	tam_jtree *entries = NULL, *entry = NULL, *field = NULL;
	assert(tam_jtree_object_get_ex(saved, "entries", &entries) &&
		tam_jtree_object_get_ex(entries, "fred.clock", &entry));
	assert(tam_jtree_object_get_ex(entry, "birthYear", &field) && tam_jtree_get_int(field) == 1980);
	assert(tam_jtree_object_get_ex(entry, "showYearBar", &field) && !tam_jtree_get_boolean(field));
	assert(tam_jtree_object_get_ex(entry, "showLifeBar", &field) && tam_jtree_get_boolean(field));
	assert(tam_jtree_object_get_ex(entry, "showWeekNumbers", &field) && !tam_jtree_get_boolean(field));
	assert(tam_jtree_object_get_ex(entry, "format", &field) && !strcmp(tam_jtree_get_string(field), "HH:mm"));
	assert(tam_jtree_object_get_ex(entry, "id", &field) && !strcmp(tam_jtree_get_string(field), "fred.clock"));
	assert(tam_jtree_object_get_ex(entries, "other", &field));
	tam_jtree_put(saved);
	assert(g_unlink(file) == 0);

	/* Helper resolution honors TAMLINUX_PLUGINS_DIR and TAMLINUX_BIN and rejects relative paths. */
	g_autofree char *plugins_root = g_build_filename(dir, "plugins", NULL);
	g_autofree char *plugin_dir = g_build_filename(plugins_root, "fred.clock", NULL);
	g_autofree char *fetch_lua = g_build_filename(plugin_dir, "fetch-events.lua", NULL);
	assert(g_mkdir_with_parents(plugin_dir, 0700) == 0);
	assert(tam_fs_write_atomic(fetch_lua, "#!/usr/bin/lua5.5\n", 18, 0, 0700) == 0);
	g_setenv("TAMLINUX_PLUGINS_DIR", plugins_root, true);
	g_autofree char *found_plugin = clock_plugin_helper("fetch-events.lua");
	assert(found_plugin && !strcmp(found_plugin, fetch_lua));
	assert(!clock_plugin_helper("missing.py"));
	g_setenv("TAMLINUX_PLUGINS_DIR", "relative/plugins", true);
	assert(!clock_plugin_helper("fetch-events.lua"));
	g_unsetenv("TAMLINUX_PLUGINS_DIR");
	assert(g_unlink(fetch_lua) == 0 && g_rmdir(plugin_dir) == 0 && g_rmdir(plugins_root) == 0);

	g_autofree char *bin_dir = g_build_filename(dir, "bin", NULL);
	g_autofree char *journal_bin = g_build_filename(bin_dir, "tam-launch-journal", NULL);
	assert(g_mkdir_with_parents(bin_dir, 0700) == 0);
	assert(tam_fs_write_atomic(journal_bin, "#!/bin/sh\n", 10, 0, 0700) == 0);
	assert(chmod(journal_bin, 0700) == 0);
	g_setenv("TAMLINUX_BIN", bin_dir, true);
	g_autofree char *found_bin = clock_tam_helper("tam-launch-journal");
	assert(found_bin && !strcmp(found_bin, journal_bin));
	g_setenv("TAMLINUX_BIN", "relative/bin", true);
	assert(!clock_tam_helper("tam-launch-journal"));
	g_unsetenv("TAMLINUX_BIN");
	assert(g_unlink(journal_bin) == 0 && g_rmdir(bin_dir) == 0);
}

int main(void)
{
	g_autoptr(GDateTime) date = g_date_time_new_utc(2021, 1, 1, 13, 7, 0);
	expect_format(date, "dddd HH:mm", "Friday 13:07");
	expect_format(date, "ddd d MMM h:mm AP", "Fri 1 Jan 1:07 PM");
	expect_format(date, "d MMMM 'W'ww yyyy", "1 January W53 2021");
	expect_format(date, "'Year:' yyyy, ''yy hh:mm 'AP'", "Year: 2021, '21 13:07 AP");

	tam_jtree *doc = tam_jtree_parse(
		"{\"version\":1,\"entries\":{\"fred.clock\":{\"format\":\"yyyy-MM-dd HH:mm\","
		"\"formatAlt\":\"'Custom' HH:mm\",\"weekStartDay\":\"Sun\"},\"other\":{\"kept\":true}}}");
	tam_jtree *entries = NULL, *entry = NULL;
	assert(tam_jtree_object_get_ex(doc, "entries", &entries));
	assert(tam_jtree_object_get_ex(entries, "fred.clock", &entry));
	assert(!strcmp(clock_next_format(entry), "'Custom' HH:mm"));

	tam_jtree *events = tam_jtree_parse("["
		"{\"allDay\":true,\"startTs\":0,\"endTs\":9999},"
		"{\"summary\":\"Later\",\"startTs\":2200,\"endTs\":2800},"
		"{\"summary\":\"Soon\",\"startTs\":1600,\"endTs\":1800,"
		"\"dateKey\":\"2020-12-31\",\"endDateKey\":\"2021-01-02\"},"
		"{\"summary\":\"\",\"startTs\":5000,\"endTs\":5300}]");
	g_autofree char *soon = clock_countdown(events, 1000, 10);
	g_autofree char *now = clock_countdown(events, 1650, 60);
	g_autofree char *disabled = clock_countdown(events, 1650, 0);
	g_autofree char *neg = clock_countdown(events, 1650, -5);
	g_autofree char *too_far = clock_countdown(events, 1000, 5);
	g_autofree char *untitled = clock_countdown(events, 5050, 60);
	assert(!strcmp(soon, "Soon in 10m"));
	assert(!strcmp(now, "Soon now") && !*disabled && !*neg && !*too_far);
	assert(!strcmp(untitled, "Event now"));
	tam_jtree_put(events);

	g_autofree char *dir = g_dir_make_tmp("tam-dock-clock-XXXXXX", NULL);
	assert(dir);
	g_autofree char *file = g_build_filename(dir, "events.json", NULL);
	assert(!clock_read_cache(dir));
	assert(tam_fs_write_atomic(file, "{", 1, 0, 0600) == 0);
	assert(!clock_read_cache(dir));
	assert(tam_fs_write_atomic(file, "{\"events\":[]}", 13, 0, 0600) == 0);
	tam_jtree *cache = clock_read_cache(dir);
	assert(cache);
	tam_jtree_put(cache);
	int fd = open(file, O_WRONLY);
	assert(fd >= 0 && ftruncate(fd, 4 * 1024 * 1024 + 1) == 0);
	close(fd);
	assert(!clock_read_cache(dir));
	assert(clock_save_format(file, doc, clock_next_format(entry)));
	tam_jtree_put(doc);
	/* Replace malformed entries before storing clock settings. */
	tam_jtree *bad = tam_jtree_parse("{\"version\":1,\"entries\":[]}");
	assert(clock_save_format(file, bad, "12h"));
	tam_jtree_put(bad);
	g_autofree char *saved_bad = tam_fs_read(file, 4096, NULL);
	assert(saved_bad && strstr(saved_bad, "\"fred.clock\""));
	/* Restore the normal save check. */
	doc = tam_jtree_parse("{\"version\":1,\"entries\":{\"preview.other\":{\"kept\":true},"
		"\"fred.clock\":{\"format\":\"24h\",\"customFormat\":\"'Custom' HH:mm\","
		"\"weekStartDay\":\"Sun\"}}}");
	entry = tam_jtree_object_get(tam_jtree_object_get(doc, "entries"), "fred.clock");
	assert(clock_save_format(file, doc, clock_next_format(entry)));
	tam_jtree_put(doc);
	g_autofree char *saved = tam_fs_read(file, 4096, NULL);
	assert(saved && strstr(saved, "'Custom' HH:mm") && strstr(saved, "\"kept\":true") &&
		strstr(saved, "\"weekStartDay\":\"Sun\""));
	clock_helpers(dir);
	assert(g_unlink(file) == 0 && g_rmdir(dir) == 0);
	return 0;
}
