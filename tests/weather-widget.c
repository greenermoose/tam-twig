/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Exercise the private model and cache without a display or network. */
#include "../src/weather-widget.c"
#include <assert.h>

static dock_json *fixture(const char *text)
{
	dock_json *object = forecast_parse(text, strlen(text));
	assert(object);
	return object;
}

static void unexpected_reply(tam_exec_result_t *result, void *data)
{
	(void)result;
	(void)data;
	assert(!"Superseded request called back");
}

static bool probe_done;
static char *probe_stdout;

static void capture_reply(tam_exec_result_t *result, void *data)
{
	(void)data;
	assert(result && result->exit_code == 0 && !result->timed_out);
	g_free(probe_stdout);
	probe_stdout = g_strndup(result->stdout_buf ? result->stdout_buf : "", result->stdout_len);
	probe_done = true;
}

static void write_exec(const char *path, const char *body)
{
	assert(tam_fs_write_atomic(path, body, strlen(body), 0, 0700) == 0);
}

static void wait_job(tam_loop_t *loop, enum request kind)
{
	for (int i = 0; i < 200 && jobs[kind]; i++)
		tam_loop_iterate(loop, 20);
	assert(!jobs[kind]);
}

int main(void)
{
	assert(zip_code("04086") && zip_code("04086-1000") && !zip_code("0408x"));
	assert(!coordinates(91, 0) && !coordinates(1, NAN) && coordinates(0, -180));
	assert(forecast_parse("{} extra", 8) == NULL);
	g_autofree char *coords = coordinate_text(0.0, -72.5);
	assert(!strcmp(coords, "0,-72.5"));

	/* Bar glyphs are the stock Nerd Font icons, never plain Unicode
	 * symbols that tam-atom's fonts lack. */
	assert(!strcmp(condition(3, true).day, "") && !strcmp(condition(119, false).day, ""));
	assert(!strcmp(condition(0, true).day, "") && !strcmp(condition(0, true).night, ""));
	assert(!strcmp(condition(2, true).night, "") && !strcmp(condition(95, true).day, ""));
	assert(!strcmp(condition(317, false).day, "") && !strcmp(condition(NAN, true).day, ""));
	for (int code = -1; code <= 400; code++)
		for (int meteo = 0; meteo < 2; meteo++) {
			struct condition c = condition(code, meteo);
			gunichar glyphs[] = {g_utf8_get_char(c.day), g_utf8_get_char(c.night)};
			for (size_t i = 0; i < G_N_ELEMENTS(glyphs); i++)
				assert(glyphs[i] >= 0xe000 && glyphs[i] <= 0xf8ff);
		}

	data[FORECAST] = fixture("{\"utc_offset_seconds\":3600,"
		"\"hourly\":{\"time\":[\"2026-01-01T00:00\",\"2026-01-01T02:00\","
		"\"2026-01-01T01:00\",\"2026-01-03T01:00\"],"
		"\"temperature_2m\":[1,2,3,4]},"
		"\"daily\":{\"sunrise\":[\"2026-01-01T01:30\"]}}");
	assert(valid_payload(FORECAST, data[FORECAST]));
	struct forecast_row rows[260];
	assert(hourly_rows(rows, 1767226800) == 3);
	assert(rows[0].index == 2 && !rows[0].solar && rows[1].solar == 1 && rows[2].index == 1);

	struct panel chart = {0};
	page = &chart;
	populate_panel_data(1767226800);
	assert(chart.hourly_low == 2 && chart.hourly_high == 3);
	assert(chart.hourly_count == 3 && chart.hourly[0].temp_val == 3);
	assert(chart.hourly[1].is_solar && isnan(chart.hourly[1].temp_val));
	assert(chart.hourly[2].temp_val == 2);

	dock_json *hourly = key(data[FORECAST], "hourly");
	dock_json_object_add(hourly, "temperature_2m", dock_json_parse("[null,null,5]"));
	populate_panel_data(1767226800);
	assert(chart.hourly_low == 5 && chart.hourly_high == 5);
	assert(chart.hourly[0].temp_val == 5 && isnan(chart.hourly[2].temp_val));
	dock_json_object_add(hourly, "temperature_2m", NULL);
	populate_panel_data(1767226800);
	assert(!isfinite(chart.hourly_low));
	dock_json_object_add(hourly, "temperature_2m", dock_json_parse("[1,2,3,4]"));
	page = NULL;

	data[REPORT] = fixture("{\"current_condition\":[{\"temp_C\":\"0\"}],"
		"\"nearest_area\":[{\"country\":[{\"value\":\"United States\"}]}]}");
	assert(imperial());
	unit = -1;
	g_autofree char *metric = temperature(0);
	assert(!imperial() && !strcmp(metric, "0°C"));
	unit = 1;
	g_autofree char *fahrenheit = temperature(0);
	assert(!strcmp(fahrenheit, "32°F"));

	g_autofree char *dir = g_dir_make_tmp("dock-weather.XXXXXX", NULL);
	assert(dir);
	native_cache = dir;
	g_autofree char *saved = g_build_filename(dir, CACHE_FILE, NULL);
	location_path = g_build_filename(dir, "location.json", NULL);
	query = g_strdup("0,-72.5");
	offline = true;
	timestamps[REPORT] = timestamps[FORECAST] = g_get_real_time() / 1000 - 3600000;
	assert(strstr(forecast_status(g_get_real_time()), "outdated"));
	save_cache();
	dock_json *old = data[REPORT];
	request_finished(REPORT, NULL);
	assert(data[REPORT] == old && failed[REPORT] && retries[REPORT] == 1);

	g_clear_pointer(&data[REPORT], dock_json_put);
	g_clear_pointer(&data[FORECAST], dock_json_put);
	timestamps[REPORT] = timestamps[FORECAST] = 0;
	load_cache(dir);
	assert(data[REPORT] && data[FORECAST]);
	dock_json *kept = dock_json_get(data[REPORT]);
	assert(chmod(saved, 0644) == 0);
	g_clear_pointer(&data[REPORT], dock_json_put);
	timestamps[REPORT] = 0;
	load_cache(dir);
	assert(!data[REPORT]);

	/* Saving repairs a loose folder and file, which then read again. */
	assert(chmod(dir, 0755) == 0);
	data[REPORT] = kept;
	timestamps[REPORT] = g_get_real_time() / 1000;
	save_cache();
	struct stat st;
	assert(stat(dir, &st) == 0 && (st.st_mode & 0777) == 0700);
	assert(stat(saved, &st) == 0 && (st.st_mode & 0777) == 0600);
	g_clear_pointer(&data[REPORT], dock_json_put);
	timestamps[REPORT] = 0;
	load_cache(dir);
	assert(data[REPORT]);

	const char *location = "{\"name\":\"New city\",\"latitude\":3,\"longitude\":4}";
	assert(tam_fs_write_atomic(location_path, location, strlen(location), 0, 0600) == 0);
	tam_loop_t *loop = atom_main_loop();
	assert(loop);
	const char *args[] = {"/usr/bin/true", NULL};
	jobs[FORECAST] = forecast_start(args, 1000, 4096, false, unexpected_reply, NULL);
	assert(jobs[FORECAST]);
	reload_location();
	assert(!jobs[FORECAST]);
	tam_loop_iterate(loop, 0);
	assert(!strcmp(query, "3,4") && !data[FORECAST] && !failed[REPORT]);
	assert(strstr(weather_tooltip(), "Current conditions unavailable"));

	/* Helper resolution: reject relative TAMLINUX_BIN, resolve staged override,
	 * and resolve installed system binaries when TAMLINUX_BIN is unset. */
	g_autofree char *bin_dir = g_build_filename(dir, "bin", NULL);
	assert(g_mkdir_with_parents(bin_dir, 0700) == 0);
	g_autofree char *notice_log = g_build_filename(dir, "notice.log", NULL);
	g_autofree char *fake_notify = g_build_filename(bin_dir, "tam-notification-send", NULL);
	g_autofree char *notify_body = g_strdup_printf(
		"#!/bin/sh\nprintf '%%s\\n' \"$1\" > '%s'\n", notice_log);
	write_exec(fake_notify, notify_body);

	g_setenv("TAMLINUX_BIN", "relative/bin", true);
	assert(forecast_helper("tam-notification-send") == NULL);

	g_setenv("TAMLINUX_BIN", bin_dir, true);
	g_autofree char *resolved = forecast_helper("tam-notification-send");
	assert(resolved && !strcmp(resolved, fake_notify));

	g_unsetenv("TAMLINUX_BIN");
	g_autofree char *sys_env = forecast_helper("env");
	assert(sys_env && g_path_is_absolute(sys_env) && access(sys_env, X_OK) == 0);

	/* Desktop-helper forecast_start() propagates args[0]'s parent directory
	 * into PATH and TAMLINUX_BIN when TAMLINUX_BIN is unset. */
	g_autofree char *fake_probe = g_build_filename(bin_dir, "probe-helper", NULL);
	write_exec(fake_probe, "#!/bin/sh\nprintf '%s|%s' \"$TAMLINUX_BIN\" \"$PATH\"\n");
	probe_done = false;
	const char *probe_args[] = {fake_probe, NULL};
	tam_exec_proc_t *probe_job = forecast_start(probe_args, 5000, 4096, true, capture_reply, NULL);
	assert(probe_job);
	for (int i = 0; i < 200 && !probe_done; i++)
		tam_loop_iterate(loop, 20);
	assert(probe_done && probe_stdout);
	g_autofree char *expected_prefix = g_strdup_printf("%s|%s:", bin_dir, bin_dir);
	assert(g_str_has_prefix(probe_stdout, expected_prefix));
	g_clear_pointer(&probe_stdout, g_free);

	/* weather_notify() executes tam-notification-send and guards leading '-'. */
	g_setenv("TAMLINUX_BIN", bin_dir, true);
	g_free(notice);
	notice = g_strdup("Fixture City 50°F");
	weather_notify();
	wait_job(loop, NOTICE);
	g_autofree char *recorded = NULL;
	assert(g_file_get_contents(notice_log, &recorded, NULL, NULL));
	assert(!strcmp(recorded, "Fixture City 50°F\n"));
	g_clear_pointer(&recorded, g_free);

	g_free(notice);
	notice = g_strdup("-5°C");
	weather_notify();
	wait_job(loop, NOTICE);
	assert(g_file_get_contents(notice_log, &recorded, NULL, NULL));
	assert(!strcmp(recorded, "Weather · -5°C\n"));
	g_clear_pointer(&recorded, g_free);
	g_unsetenv("TAMLINUX_BIN");

	/* weather_update() switches units, clamps refreshMinutes, and updates
	 * tooltip, notice, hero, hourly precipitation units, and daily range. */
	data[REPORT] = fixture("{\"current_condition\":[{\"temp_C\":\"10\",\"FeelsLikeC\":\"8\","
		"\"weatherCode\":\"119\",\"humidity\":\"70\",\"windspeedKmph\":\"16\",\"winddirDegree\":\"90\"}],"
		"\"nearest_area\":[{\"areaName\":[{\"value\":\"Portland\"}],\"region\":[{\"value\":\"Maine\"}],"
		"\"country\":[{\"value\":\"United States\"}],\"latitude\":\"43.66\",\"longitude\":\"-70.26\"}]}");
	data[FORECAST] = fixture("{\"utc_offset_seconds\":0,"
		"\"current\":{\"temperature_2m\":10,\"apparent_temperature\":8,\"relative_humidity_2m\":70,"
		"\"wind_speed_10m\":16,\"wind_direction_10m\":90,\"weather_code\":3,\"is_day\":1},"
		"\"hourly\":{\"time\":[\"2026-01-01T00:00\"],\"temperature_2m\":[10],"
		"\"weather_code\":[61],\"is_day\":[1],\"precipitation_probability\":[60],\"precipitation\":[2.54]},"
		"\"daily\":{\"time\":[\"2026-01-01\"],\"weather_code\":[61],"
		"\"temperature_2m_max\":[15],\"temperature_2m_min\":[5],\"precipitation_probability_max\":[60]}}");
	g_clear_pointer(&place.name, g_free);
	place.pinned = false;
	g_free(query);
	query = g_strdup("");
	assert(unlink(location_path) == 0);
	struct panel unit_panel = {0};
	page = &unit_panel;

	dock_json *metric_cfg = fixture("{\"unit\":\"metric\",\"refreshMinutes\":0}");
	weather_update(metric_cfg, true);
	assert(unit == -1 && refresh_minutes == 15);
	populate_panel_data(1767225600);
	assert(!strcmp(unit_panel.hero.temp_num, "10") && !strcmp(unit_panel.hero.temp_unit, "°C"));
	assert(strstr(unit_panel.hero.wind, "km/h") && !strcmp(unit_panel.hourly[0].rain_amt, "2.5mm"));
	assert(strstr(weather_tooltip(), "10°C"));
	dock_json_put(metric_cfg);

	dock_json *imp_cfg = fixture("{\"unit\":\"imperial\",\"refreshMinutes\":9999}");
	weather_update(imp_cfg, true);
	assert(unit == 1 && refresh_minutes == 1440);
	populate_panel_data(1767225600);
	assert(!strcmp(unit_panel.hero.temp_num, "50") && !strcmp(unit_panel.hero.temp_unit, "°F"));
	assert(strstr(unit_panel.hero.wind, "mph") && !strcmp(unit_panel.hourly[0].rain_amt, "0.10\""));
	assert(strstr(weather_tooltip(), "50°F"));
	dock_json_put(imp_cfg);
	page = NULL;

	/* Stock cache fallback loads when native cache is absent. */
	g_autofree char *stock_dir = g_build_filename(dir, "stock", NULL);
	assert(g_mkdir_with_parents(stock_dir, 0700) == 0);
	stock_cache = stock_dir;
	assert(unlink(saved) == 0);
	timestamps[REPORT] = timestamps[FORECAST] = g_get_real_time() / 1000;
	g_free(query);
	query = g_strdup("10,20");
	native_cache = stock_dir;
	save_cache();
	native_cache = dir;
	const char *stock_loc = "{\"name\":\"Fallback City\",\"latitude\":10,\"longitude\":20}";
	assert(tam_fs_write_atomic(location_path, stock_loc, strlen(stock_loc), 0, 0600) == 0);
	g_free(query);
	query = g_strdup("0,0");
	reload_location();
	assert(!strcmp(query, "10,20") && data[REPORT] && data[FORECAST]);

	g_autofree char *stock_saved = g_build_filename(stock_dir, CACHE_FILE, NULL);
	assert(unlink(location_path) == 0 && unlink(stock_saved) == 0 && rmdir(stock_dir) == 0);
	assert(unlink(notice_log) == 0 && unlink(fake_notify) == 0 && unlink(fake_probe) == 0 && rmdir(bin_dir) == 0);
	assert(rmdir(dir) == 0);
	native_cache = NULL;
	stock_cache = NULL;
	weather_stop();
	puts("weather model, cache, helper and location checks passed");
}
