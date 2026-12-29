/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Weather, tides and agents in a few words. The applets send the dock only
 * an icon, so a design reads the files that they keep. In the real dock the
 * applet would send the words: its message to the dock has room for them. */

static tam_jtree *applet_file(const char *variable, const char *path)
{
	const char *base = g_getenv(variable);
	g_autofree char *full = base ? g_build_filename(base, path, NULL) : NULL;
	return full ? load_object(full, NULL) : NULL;
}

static double tree_number(tam_jtree *value)
{
	return tam_jtree_is_type(value, TAM_JTREE_STRING) ?
		g_ascii_strtod(tam_jtree_get_string(value), NULL) :
		tam_jtree_get_double(value);
}

static bool weather_words(char *text, size_t size)
{
	tam_jtree *file = applet_file("XDG_CACHE_HOME", "fred.weather/weather-cache.json");
	tam_jtree *data = member(member(file, "report"), "data");
	tam_jtree *now = tam_jtree_array_get_idx(member(data, "current_condition"), 0);
	const bool known = member(now, "temp_C") && member(now, "weatherCode");
	if (known) {
		const char *sky;
		switch ((int)tree_number(member(now, "weatherCode"))) {
		case 113: sky = "Clear"; break;
		case 116: sky = "Some clouds"; break;
		case 119: case 122: sky = "Cloudy"; break;
		case 143: case 248: case 260: sky = "Fog"; break;
		case 200: case 386: case 389: case 392: case 395: sky = "Storms"; break;
		case 179: case 227: case 230: case 323: case 326: case 329: case 332:
		case 335: case 338: case 368: case 371: sky = "Snow"; break;
		case 182: case 185: case 281: case 284: case 311: case 314: case 317:
		case 320: case 350: case 362: case 365: case 374: case 377: sky = "Sleet"; break;
		default: sky = "Rain"; break;
		}
		snprintf(text, size, "%.0f\xc2\xb0 %s",
			tree_number(member(now, "temp_C")) * 1.8 + 32.0, sky);
	}
	tam_jtree_put(file);
	return known;
}

/* The next high tide: the first hour from now that is higher than the hours
 * beside it, moved to the top of the curve through the three. */
static bool tides_words(char *text, size_t size)
{
	tam_jtree *file = applet_file("XDG_CACHE_HOME", "fred.tides/tides-cache.json");
	tam_jtree *data = member(file, "data"), *hourly = member(data, "hourly");
	tam_jtree *times = member(hourly, "time"), *levels = member(hourly, "sea_level_height_msl");
	const size_t count = tam_jtree_is_type(times, TAM_JTREE_ARRAY) &&
		tam_jtree_is_type(levels, TAM_JTREE_ARRAY) ?
		MIN(tam_jtree_array_length(times), tam_jtree_array_length(levels)) : 0;
	const time_t now = time(NULL);
	bool found = false;
	for (size_t i = 1; i + 1 < count && !found; i++) {
		const double before = tree_number(tam_jtree_array_get_idx(levels, i - 1));
		const double level = tree_number(tam_jtree_array_get_idx(levels, i));
		const double after = tree_number(tam_jtree_array_get_idx(levels, i + 1));
		if (level < before || level <= after)
			continue;
		tam_jtree *when = tam_jtree_array_get_idx(times, i);
		g_autofree char *stamp = tam_jtree_is_type(when, TAM_JTREE_STRING) ?
			g_strconcat(tam_jtree_get_string(when), ":00Z", NULL) : NULL;
		g_autoptr(GDateTime) hour = stamp ?
			g_date_time_new_from_iso8601(stamp, NULL) : NULL;
		if (!hour)
			break;
		const double bend = before - 2 * level + after;
		const int64_t top = g_date_time_to_unix(hour) + (int64_t)(bend < 0 ?
			(before - after) / (2 * bend) * 3600 : 0) -
			(int64_t)tree_number(member(data, "utc_offset_seconds"));
		if (top < now)
			continue;
		g_autoptr(GDateTime) local = g_date_time_new_from_unix_local(top);
		g_autofree char *clock = local ? g_date_time_format(local, "%H:%M") : NULL;
		if (!clock)
			break;
		snprintf(text, size, "High tide %s", clock);
		found = true;
	}
	tam_jtree_put(file);
	return found;
}

/* How much of its nearest limit Claude has used. */
static bool agents_words(char *text, size_t size)
{
	tam_jtree *file = applet_file("XDG_STATE_HOME", "tamlinux/agents/usage/claude.json");
	tam_jtree *limits = member(file, "limits");
	double most = -1;
	for (size_t i = 0; tam_jtree_is_type(limits, TAM_JTREE_ARRAY) &&
	     i < tam_jtree_array_length(limits); i++)
		most = MAX(most, tree_number(member(tam_jtree_array_get_idx(limits, i), "percent")));
	if (most >= 0)
		snprintf(text, size, "%s %.0f%%", string(file, "name"), most * 100);
	tam_jtree_put(file);
	return most >= 0;
}

static bool applet_words(enum applet applet, char *text, size_t size)
{
	switch (applet) {
	case APPLET_WEATHER: return weather_words(text, size);
	case APPLET_TIDES: return tides_words(text, size);
	case APPLET_AGENTS: return agents_words(text, size);
	default: return false;
	}
}
