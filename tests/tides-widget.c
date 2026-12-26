/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Exercise the tide model, cache and location without a display or network. */
#include "../src/tides-widget.c"
#include <assert.h>

/* The weather widget is not linked; this stands in for its report. */
static bool fake_area;
bool weather_area(const char **name, const char **region, double *lat, double *lon)
{
	if (!fake_area) return false;
	*name = "Fixture Harbor";
	*region = "Maine";
	*lat = 43.9;
	*lon = -69.9;
	return true;
}

static void unexpected_reply(tam_exec_result_t *result, void *data)
{
	(void)result;
	(void)data;
	assert(!"Superseded request called back");
}

/* A payload of n hourly samples from t0 (UTC), as Open-Meteo would send
 * for a place offset seconds east of UTC. */
static dock_json *marine(gint64 t0, int offset, size_t n, double (*level)(size_t))
{
	dock_json *times = dock_json_new_array(), *levels = dock_json_new_array();
	for (size_t i = 0; i < n; i++) {
		GDateTime *wall = g_date_time_new_from_unix_utc(t0 + (gint64)i * HOUR + offset);
		g_autofree char *text = g_date_time_format(wall, "%Y-%m-%dT%H:%M");
		dock_json_array_add(times, dock_json_new_string(text));
		g_date_time_unref(wall);
		double v = level(i);
		dock_json_array_add(levels, isnan(v) ? NULL : dock_json_new_double(v));
	}
	dock_json *hourly = dock_json_new_object(), *payload = dock_json_new_object();
	dock_json_object_add(hourly, "time", times);
	dock_json_object_add(hourly, "sea_level_height_msl", levels);
	dock_json_object_add(payload, "utc_offset_seconds", dock_json_new_int(offset));
	dock_json_object_add(payload, "hourly", hourly);
	return payload;
}

/* A semidiurnal tide: period 12 h 25 min, amplitude 1.5 m. */
static double wave(size_t i)
{
	return 1.5 * cos(2 * G_PI * (double)i / 12.4167);
}

static double nothing(size_t i)
{
	(void)i;
	return NAN;
}

/* The nearest station within reach wins; NOAA's turns drive the model. */
static void noaa_checks(void)
{
	query = g_strdup("43.99591,-69.8731");
	source = SOURCE_UNKNOWN;
	offline = true;
	dock_json *none = forecast_parse("{}", 2);
	stations_finished(none);
	assert(source == SOURCE_UNKNOWN && failed);
	dock_json_put(none);
	const char *far = "{\"stations\":[{\"id\":\"1\",\"name\":\"Far\",\"lat\":41,\"lng\":-70}]}";
	dock_json *list = forecast_parse(far, strlen(far));
	stations_finished(list);
	assert(source == SOURCE_MODEL && !failed);
	dock_json_put(list);
	const char *near = "{\"stations\":["
		"{\"id\":\"8417271\",\"name\":\"Sturgeon Island\",\"lat\":43.9817,\"lng\":-69.835},"
		"{\"id\":\"8417391\",\"name\":\"Cathance River\",\"lat\":44.0083,\"lng\":-69.895},"
		"{\"id\":\"a&b\",\"name\":\"Bad\",\"lat\":43.99591,\"lng\":-69.8731}]}";
	source = SOURCE_UNKNOWN;
	list = forecast_parse(near, strlen(near));
	stations_finished(list);
	assert(source == SOURCE_NOAA && !strcmp(station_id, "8417391"));
	dock_json_put(list);

	const char *turns = "{\"predictions\":["
		"{\"t\":\"2026-12-26 07:43\",\"v\":\"2.0\",\"type\":\"H\"},"
		"{\"t\":\"2026-12-26 13:43\",\"v\":\"0.0\",\"type\":\"L\"}]}";
	dock_json *payload = forecast_parse(turns, strlen(turns));
	assert(valid_payload(payload));
	gint64 high;
	assert(sample_time("2026-12-26T07:43", 0, &high));
	apply_report(payload, high * 1000);
	assert(event_count == 2 && events[0].t == high && events[0].high && !events[1].high);
	assert(fabs(height_at(high) - 2.0) < 1e-9 && fabs(height_at(high + 3 * HOUR) - 1.0) < 1e-9);
	assert(isnan(height_at(high - 60)) && has_heights());
	place.set = true;
	assert(!strcmp(status_text(high + STALE + HOUR - 2 * HOUR), ""));
	g_autofree char *origin = origin_text();
	assert(strstr(origin, "NOAA predictions for Cathance River"));
	dock_json_put(payload);
	const char *error = "{\"error\":{\"message\":\"No data\"}}";
	payload = forecast_parse(error, strlen(error));
	assert(!valid_payload(payload));
	dock_json_put(payload);

	/* The cache brings back the station with its predictions. */
	g_autofree char *dir = g_dir_make_tmp("dock-noaa.XXXXXX", NULL);
	native_cache = g_build_filename(dir, "fred.tides", NULL);
	g_autofree char *saved = g_build_filename(native_cache, CACHE_FILE, NULL);
	save_cache();
	clear_report();
	source = SOURCE_UNKNOWN;
	set_station("", "");
	load_cache();
	assert(source == SOURCE_NOAA && !strcmp(station_id, "8417391") && event_count == 2);
	assert(unlink(saved) == 0 && rmdir(native_cache) == 0 && rmdir(dir) == 0);
	clear_report();
	source = SOURCE_UNKNOWN;
	place.set = offline = failed = false;
	due = 0;
	g_clear_pointer(&native_cache, g_free);
	g_clear_pointer(&query, g_free);
}

static void write_text(const char *path, const char *text)
{
	assert(tam_fs_write_atomic(path, text, strlen(text), 0, 0600) == 0);
}

int main(void)
{
	noaa_checks();

	struct panel panel = { .scrubbing = true, .scrub = 123 };
	const struct atom_canvas_input scroll = { .type = ATOM_CANVAS_SCROLL };
	page = &panel;
	assert(!curve_input(NULL, &scroll, NULL));
	assert(panel.scrubbing && panel.scrub == 123);

	/* Keyboard scrub: Right/Left step 15 min clamped to window, Home resets,
	 * modifiers and unknown keys are ignored, Leave resets, Release consumes. */
	gint64 t_now = g_get_real_time() / G_USEC_PER_SEC;
	gint64 win_from = window_start(t_now);
	gint64 win_to = win_from + SPAN;
	panel.scrubbing = false;
	panel.scrub = 0;
	const struct atom_canvas_input mod_key = { .type = ATOM_CANVAS_KEY, .key = ATOM_KEY_RIGHT, .mods = 1 };
	assert(!curve_input(NULL, &mod_key, NULL) && !panel.scrubbing);
	const struct atom_canvas_input other_key = { .type = ATOM_CANVAS_KEY, .key = ATOM_KEY_ESC };
	assert(!curve_input(NULL, &other_key, NULL) && !panel.scrubbing);
	const struct atom_canvas_input key_right = { .type = ATOM_CANVAS_KEY, .key = ATOM_KEY_RIGHT };
	assert(curve_input(NULL, &key_right, NULL) && panel.scrubbing);
	assert(panel.scrub >= t_now && panel.scrub <= t_now + STEP && panel.scrub % STEP == 0);
	gint64 stepped = panel.scrub;
	assert(curve_input(NULL, &key_right, NULL) && panel.scrub == stepped + STEP);
	const struct atom_canvas_input key_left = { .type = ATOM_CANVAS_KEY, .key = ATOM_KEY_LEFT };
	assert(curve_input(NULL, &key_left, NULL) && panel.scrub == stepped);
	/* Clamp at upper and lower window bounds. */
	panel.scrub = win_to;
	assert(curve_input(NULL, &key_right, NULL) && panel.scrub <= win_to + 2 && panel.scrub >= win_to);
	panel.scrub = win_from;
	assert(curve_input(NULL, &key_left, NULL) && panel.scrub >= win_from && panel.scrub <= win_from + 2);
	const struct atom_canvas_input key_home = { .type = ATOM_CANVAS_KEY, .key = ATOM_KEY_HOME };
	assert(curve_input(NULL, &key_home, NULL) && !panel.scrubbing);
	panel.scrubbing = true;
	const struct atom_canvas_input leave = { .type = ATOM_CANVAS_LEAVE };
	assert(curve_input(NULL, &leave, NULL) && !panel.scrubbing);
	const struct atom_canvas_input release = { .type = ATOM_CANVAS_RELEASE };
	assert(curve_input(NULL, &release, NULL));
	page = NULL;

	/* Times convert from the place's wall clock to instants. */
	gint64 t;
	assert(sample_time("2026-01-01T05:00", -18000, &t) && t == 1767261600);
	assert(!sample_time("2026-01-01T05:00Z", 0, &t) && !sample_time("2026-1-1T5:00", 0, &t));

	gint64 now = g_get_real_time() / G_USEC_PER_SEC;
	gint64 t0 = (now / HOUR) * HOUR - 12 * HOUR;
	dock_json *payload = marine(t0, -18000, 72, wave);
	assert(valid_payload(payload));
	apply_report(payload, now * 1000);
	assert(start == t0 && samples == 72);

	/* Turning points land within a minute of the true ones. */
	assert(event_count >= 10);
	for (size_t i = 0; i < event_count; i++) {
		double cycles = (double)(events[i].t - t0) / HOUR / 12.4167;
		double nearest = round(cycles * 2) / 2;
		assert(fabs(cycles - nearest) * 12.4167 * 60 < 1.0);
		assert(events[i].high == (fmod(nearest, 1.0) == 0));
		assert(fabs(fabs(events[i].h) - 1.5) < 0.01);
	}
	assert(fabs(height_at(t0) - 1.5) < 1e-9 && isnan(height_at(t0 - 60)));
	assert(fabs(smooth_at((double)t0 + 2 * HOUR) - wave(2)) < 1e-9);
	assert(fabs(today_range(now) - 3.0) < 0.02);
	const struct tide *next[2];
	assert(upcoming(now, next, 2) == 2 && next[0]->t > now && next[1]->t > next[0]->t);
	assert(!strcmp(trend(now), next[0]->high ? "Rising" : "Falling"));
	const struct tide *cards[4];
	bool tomorrow;
	assert(four_tides(now, cards, &tomorrow) == 4);
	for (int i = 1; i < 4; i++) assert(cards[i]->t > cards[i - 1]->t);
	double high, low;
	chart_extrema(now - BEFORE, now - BEFORE + SPAN, &high, &low);
	assert(fabs(high - 1.5) < 0.01 && fabs(low + 1.5) < 0.01);

	/* chart_extrema() falls back to spline sampling when no turning points fall in the window. */
	size_t saved_events = event_count;
	event_count = 0;
	chart_extrema(now - BEFORE, now - BEFORE + SPAN, &high, &low);
	assert(isfinite(high) && isfinite(low) && high > 1.3 && low < -1.3);
	event_count = saved_events;

	/* four_tides() rolls over to tomorrow once today's last tide has passed. */
	gint64 last_today = 0;
	int today_ymd = local_day(now);
	for (size_t i = 0; i < event_count; i++)
		if (local_day(events[i].t) == today_ymd)
			last_today = events[i].t;
	if (last_today > 0 && local_day(last_today + 60) == today_ymd) {
		const struct tide *next_cards[4];
		bool rolled = false;
		size_t nc = four_tides(last_today + 60, next_cards, &rolled);
		assert(nc > 0 && rolled);
		assert(local_day(next_cards[0]->t) == local_day_offset(now, 1));
	}

	/* Heights: sign, the zero rule and feet. */
	place.feet = false;
	g_autofree char *up = height_text(1.234, true, true), *zero = height_text(-0.04, true, true);
	g_autofree char *down = height_text(-0.5, true, false), *range = height_text(-2.0, false, true);
	assert(!strcmp(up, "+1.2m") && !strcmp(zero, "0.0m") && !strcmp(down, "-0.5"));
	assert(!strcmp(range, "2.0m"));
	place.feet = true;
	g_autofree char *feet = height_text(1.0, true, true);
	assert(!strcmp(feet, "+3.3ft"));
	place.feet = false;

	/* Rejected payloads: uneven arrays, gaps in time, wild offsets. */
	dock_json *bad = marine(t0, 0, 10, wave);
	dock_json_array_del_idx(key(key(bad, "hourly"), "sea_level_height_msl"), 9, 1);
	assert(!valid_payload(bad));
	dock_json_put(bad);
	bad = marine(t0, 0, 10, wave);
	dock_json_array_put_idx(key(key(bad, "hourly"), "time"), 4,
		dock_json_new_string("2000-01-01T00:00"));
	assert(!valid_payload(bad));
	dock_json_put(bad);
	bad = marine(t0, 0, 10, wave);
	dock_json_object_add(bad, "utc_offset_seconds", dock_json_new_int(90000));
	assert(!valid_payload(bad));
	dock_json_put(bad);
	/* An inland place is valid but has no heights; status_text() reports edge states. */
	dock_json *inland = marine(t0, 0, 10, nothing);
	assert(valid_payload(inland));
	place.set = true;
	apply_report(inland, now * 1000);
	assert(!strcmp(status_text(now), "No sea-level forecast here. Choose a coastal location."));
	dock_json_put(inland);
	/* Restore coastal payload and check out-of-range and outdated status messages. */
	apply_report(payload, (now - STALE - 600) * 1000);
	assert(strstr(status_text(now), "Tide forecast outdated (updated ") != NULL);
	assert(!strcmp(status_text(t0 - 3600), "The tide forecast does not cover now."));
	apply_report(payload, now * 1000);
	assert(!strcmp(status_text(now), ""));
	place.set = false;

	/* The private cache round-trips and is refused once readable by others. */
	g_autofree char *dir = g_dir_make_tmp("dock-tides.XXXXXX", NULL);
	assert(dir);
	native_cache = g_build_filename(dir, "fred.tides", NULL);
	g_autofree char *saved = g_build_filename(native_cache, CACHE_FILE, NULL);
	query = g_strdup("43.9,-69.9");
	save_cache();
	clear_report();
	load_cache();
	assert(report && samples == 72 && stamp == now * 1000);
	clear_report();
	g_free(query);
	query = g_strdup("1,2");
	load_cache();
	assert(!report);
	g_free(query);
	query = g_strdup("43.9,-69.9");
	assert(chmod(saved, 0644) == 0);
	load_cache();
	assert(!report);

	/* Saving repairs a loose folder and file. */
	assert(chmod(native_cache, 0755) == 0);
	apply_report(payload, now * 1000);
	save_cache();
	struct stat st;
	assert(stat(native_cache, &st) == 0 && (st.st_mode & 0777) == 0700);
	assert(stat(saved, &st) == 0 && (st.st_mode & 0777) == 0600);
	clear_report();
	load_cache();
	assert(report);
	clear_report();

	dock_json_put(payload);

	/* tides.json wins over weather.json; following weather drops it. */
	tides_path = g_build_filename(dir, "tides.json", NULL);
	weather_path = g_build_filename(dir, "weather.json", NULL);
	offline = true;
	enabled = true;
	write_text(weather_path, "{\"name\":\"Portland\",\"latitude\":43.66,\"longitude\":-70.25}");
	reload_location(true);
	assert(place.set && !own_place && !strcmp(query, "43.66,-70.25") && !place.feet);
	write_text(tides_path, "{\"name\":\"Bath\",\"latitude\":43.9,\"longitude\":-69.8,"
		"\"unit\":\"feet\",\"region\":\"Maine\"}");
	reload_location(false);
	assert(own_place && place.feet && !strcmp(query, "43.9,-69.8"));
	g_autofree char *title = title_text();
	assert(!strcmp(title, "Tides for Bath, Maine"));
	assert(save_place("Harpswell", 43.8, -69.98, false, "Maine"));
	assert(own_place && !place.feet && !strcmp(query, "43.8,-69.98"));
	dock_json *written = forecast_cache_read(AT_FDCWD, tides_path, 4096, true);
	assert(!strcmp(str(key(written, "unit")), "m") && !strcmp(str(key(written, "region")), "Maine"));
	dock_json_put(written);
	write_text(tides_path, "{\"name\":\"Harpswell\",\"latitude\":43.8,\"longitude\":-69.98,\"unit\":\"imperial\"}");
	reload_location(true);
	assert(own_place && place.feet);
	assert(follow_weather() && !own_place && !strcmp(query, "43.66,-70.25"));

	/* Without weather coordinates, the detected weather area is used. */
	assert(unlink(weather_path) == 0);
	fake_area = true;
	reload_location(false);
	assert(place.set && !strcmp(place.name, "Fixture Harbor") && !strcmp(query, "43.9,-69.9"));
	g_autofree char *area_title = title_text();
	assert(!strcmp(area_title, "Tides for Fixture Harbor, Maine"));
	fake_area = false;
	reload_location(false);
	assert(!place.set && !query && !strcmp(status_text(now), "Choose Location to set a coastal place."));

	/* A location change cancels the request for the old place. */
	write_text(weather_path, "{\"name\":\"Portland\",\"latitude\":43.66,\"longitude\":-70.25}");
	reload_location(false);
	tam_loop_t *loop = atom_main_loop();
	assert(loop);
	const char *args[] = {"/usr/bin/true", NULL};
	jobs[REPORT] = forecast_start(args, 1000, 4096, false, unexpected_reply, NULL);
	assert(jobs[REPORT]);
	write_text(tides_path, "{\"name\":\"Bath\",\"latitude\":43.9,\"longitude\":-69.8}");
	reload_location(false);
	assert(!jobs[REPORT] && !strcmp(query, "43.9,-69.8") && !report);
	tam_loop_iterate(loop, 0);
	assert(strstr(tides_tooltip(), "Tides for Bath") && strstr(tides_tooltip(), "fred.tides v2.1.0"));

	/* tides_notify() invokes staged tam-notification-send with title "Tides" and briefing body. */
	g_autofree char *bin_dir = g_build_filename(dir, "bin", NULL);
	assert(tam_fs_mkdir_p(bin_dir, 0700));
	g_autofree char *fake_notice = g_build_filename(bin_dir, "tam-notification-send", NULL);
	g_autofree char *notice_out = g_build_filename(dir, "notice.txt", NULL);
	g_autofree char *script = g_strdup_printf("#!/bin/sh\nprintf '%%s\\n%%s\\n' \"$1\" \"$2\" > '%s'\n", notice_out);
	assert(tam_fs_write_atomic(fake_notice, script, strlen(script), 0, 0700) == 0);
	dock_json *notify_payload = marine(t0, -18000, 72, wave);
	apply_report(notify_payload, now * 1000);
	dock_json_put(notify_payload);
	publish();
	g_setenv("TAMLINUX_BIN", bin_dir, true);
	tides_notify();
	for (int i = 0; i < 200 && jobs[NOTICE]; i++)
		tam_loop_iterate(loop, 10);
	assert(!jobs[NOTICE]);
	g_unsetenv("TAMLINUX_BIN");
	g_autofree char *notice_text = NULL;
	assert(g_file_get_contents(notice_out, &notice_text, NULL, NULL));
	assert(g_str_has_prefix(notice_text, "Tides\nTides for Bath\nSea Level "));
	assert(strstr(notice_text, "Next High Tide ") || strstr(notice_text, "Next Low Tide "));
	assert(unlink(notice_out) == 0 && unlink(fake_notice) == 0 && rmdir(bin_dir) == 0);

	assert(unlink(tides_path) == 0 && unlink(weather_path) == 0 && unlink(saved) == 0);
	assert(rmdir(native_cache) == 0 && rmdir(dir) == 0);
	tides_stop();
	puts("tides model, cache and location checks passed");
}
