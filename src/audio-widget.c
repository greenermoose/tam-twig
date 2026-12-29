/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio-private.h"

struct audio_state audio;

/* ---------- pure helpers (unit-tested) ---------- */

double audio_clamp01(double v)
{
	if (v < 0.0)
		return 0.0;
	if (v > 1.0)
		return 1.0;
	return v;
}

const char *audio_output_volume_name(double volume, bool muted)
{
	if (muted)
		return "Muted";
	int p = (int)lround(volume * 100.0);
	if (p == 0)
		return "Silenced";
	if (p >= 100)
		return "Concert hall";
	if (p >= 85)
		return "Party mode";
	if (p >= 70)
		return "Cranked up";
	if (p >= 50)
		return "Steady groove";
	if (p >= 30)
		return "Easy listening";
	if (p >= 15)
		return "Murmur";
	return "Whisper";
}

void audio_parse_sink_availability(const char *raw, GHashTable *out)
{
	g_hash_table_remove_all(out);
	g_auto(GStrv) lines = g_strsplit(raw ? raw : "", "\n", -1);
	for (size_t i = 0; lines[i]; i++) {
		const char *line = g_strstrip(lines[i]);
		if (!*line)
			continue;
		g_auto(GStrv) parts = g_strsplit(line, "\t", 3);
		if (!parts[0] || !parts[1])
			continue;
		gboolean available = strcmp(parts[1], "0") != 0;
		g_hash_table_insert(out, g_strdup(parts[0]), GINT_TO_POINTER(available ? 1 : 0));
	}
}

char *audio_friendly_device_label(const char *text)
{
	g_autofree char *label = g_strdup(text ? text : "");
	g_strstrip(label);
	GRegex *re;
	GError *err = NULL;
	re = g_regex_new("^sof-soundwire\\s+", G_REGEX_CASELESS, 0, &err);
	if (re) {
		char *next = g_regex_replace(re, label, -1, 0, "", 0, NULL);
		g_regex_unref(re);
		g_free(label);
		label = next;
	}
	g_clear_error(&err);
	re = g_regex_new("^built-?in audio\\s+", G_REGEX_CASELESS, 0, &err);
	if (re) {
		char *next = g_regex_replace(re, label, -1, 0, "", 0, NULL);
		g_regex_unref(re);
		g_free(label);
		label = next;
	}
	g_clear_error(&err);
	re = g_regex_new("\\s+Output$", G_REGEX_CASELESS, 0, &err);
	if (re) {
		char *next = g_regex_replace(re, label, -1, 0, "", 0, NULL);
		g_regex_unref(re);
		g_free(label);
		label = next;
	}
	g_clear_error(&err);
	re = g_regex_new("\\s+Input$", G_REGEX_CASELESS, 0, &err);
	if (re) {
		char *next = g_regex_replace(re, label, -1, 0, "", 0, NULL);
		g_regex_unref(re);
		g_free(label);
		label = next;
	}
	g_clear_error(&err);
	re = g_regex_new("\\bMicrophones\\b", 0, 0, &err);
	if (re) {
		char *next = g_regex_replace(re, label, -1, 0, "Microphone", 0, NULL);
		g_regex_unref(re);
		g_free(label);
		label = next;
	}
	g_clear_error(&err);
	g_strstrip(label);
	return g_steal_pointer(&label);
}

static char *device_blob(const struct audio_device *dev)
{
	return g_strdup_printf("%s %s %s %s %s",
		dev->name, dev->description, dev->nick, dev->icon, dev->product);
}

char *audio_node_label(const struct audio_device *dev)
{
	if (!dev)
		return g_strdup("Unknown");
	g_autofree char *nick = audio_friendly_device_label(dev->nick);
	if (nick && *nick)
		return g_steal_pointer(&nick);
	g_autofree char *desc = audio_friendly_device_label(dev->description);
	if (desc && *desc)
		return g_steal_pointer(&desc);
	g_autofree char *name = audio_friendly_device_label(dev->name);
	if (name && *name)
		return g_steal_pointer(&name);
	return g_strdup("Unknown");
}

static bool blob_has(const char *blob, const char *needle)
{
	return blob && needle && *needle && strstr(blob, needle) != NULL;
}

bool audio_is_headphones(const struct audio_device *dev)
{
	if (!dev)
		return false;
	g_autofree char *blob = device_blob(dev);
	g_autofree char *lower = g_ascii_strdown(blob, -1);
	return blob_has(lower, "headphone") || blob_has(lower, "headset") ||
		blob_has(lower, "earbud") || blob_has(lower, "earphone") ||
		blob_has(lower, "airpod");
}

const char *audio_sink_glyph(const struct audio_device *dev)
{
	if (!dev)
		return AUDIO_GLYPH_SPEAKER;
	if (audio_is_headphones(dev))
		return AUDIO_GLYPH_HEADPHONES;
	g_autofree char *blob = device_blob(dev);
	g_autofree char *lower = g_ascii_strdown(blob, -1);
	if (blob_has(lower, "bluetooth"))
		return AUDIO_GLYPH_BT;
	if (blob_has(lower, "hdmi") || blob_has(lower, "display"))
		return AUDIO_GLYPH_DISPLAY;
	return AUDIO_GLYPH_SPEAKER;
}

const char *audio_source_glyph(const struct audio_device *dev)
{
	if (!dev)
		return AUDIO_GLYPH_MIC;
	g_autofree char *blob = device_blob(dev);
	g_autofree char *lower = g_ascii_strdown(blob, -1);
	if (blob_has(lower, "headset"))
		return AUDIO_GLYPH_HEADPHONES;
	if (blob_has(lower, "bluetooth"))
		return AUDIO_GLYPH_BT;
	if (blob_has(lower, "webcam") || blob_has(lower, "camera"))
		return AUDIO_GLYPH_CAMERA;
	return AUDIO_GLYPH_MIC;
}

const char *audio_output_icon(const struct audio_device *sink, double volume, bool muted)
{
	if (!sink)
		return AUDIO_GLYPH_MUTE;
	if (audio_is_headphones(sink))
		return AUDIO_GLYPH_HEADPHONES;
	if (muted)
		return AUDIO_GLYPH_MUTE;
	if (volume >= 0.67)
		return AUDIO_GLYPH_HIGH;
	if (volume >= 0.34)
		return AUDIO_GLYPH_MED;
	if (volume > 0.0)
		return AUDIO_GLYPH_LOW;
	return AUDIO_GLYPH_MUTE;
}

bool audio_is_monitor_source(const char *name)
{
	return name && g_str_has_suffix(name, ".monitor");
}

bool audio_sink_is_available(const char *name)
{
	if (!audio.sink_available || !name)
		return true;
	gpointer val = g_hash_table_lookup(audio.sink_available, name);
	if (!val && !g_hash_table_contains(audio.sink_available, name))
		return true;
	return GPOINTER_TO_INT(val) != 0;
}

/* ---------- device list helpers ---------- */

void audio_free_device(gpointer p)
{
	g_free(p);
}

static void clear_devices(GPtrArray **list)
{
	if (*list)
		g_ptr_array_set_size(*list, 0);
}

struct audio_device *audio_find_by_name(GPtrArray *list, const char *name)
{
	if (!list || !name || !*name)
		return NULL;
	for (guint i = 0; i < list->len; i++) {
		struct audio_device *d = g_ptr_array_index(list, i);
		if (!strcmp(d->name, name))
			return d;
	}
	return NULL;
}

struct audio_device *audio_volume_sink(void)
{
	struct audio_device *dev = audio_find_by_name(audio.sinks, audio.volume_sink_name);
	if (dev)
		return dev;
	return audio_find_by_name(audio.sinks, audio.default_sink);
}

bool audio_muted(void)
{
	const struct audio_device *out = audio_volume_sink();
	return out && out->muted;
}

struct audio_device *audio_default_source_dev(void)
{
	return audio_find_by_name(audio.sources, audio.default_source);
}

static double channel_volume(tam_jtree *volume)
{
	if (!tam_jtree_is_type(volume, TAM_JTREE_OBJECT))
		return 0.0;
	double best = 0.0;
	tam_jtree_object_foreach(volume, key, val) {
		(void)key;
		const char *pct = tam_jtree_str(val, "value_percent", NULL);
		if (!pct || !*pct)
			continue;
		double v = g_ascii_strtod(pct, NULL) / 100.0;
		if (v > best)
			best = v;
	}
	return audio_clamp01(best);
}

static void fill_device_from_json(struct audio_device *dev, tam_jtree *row)
{
	dev->index = (uint32_t)tam_jtree_num(row, "index", 0);
	g_strlcpy(dev->name, tam_jtree_str(row, "name", ""), sizeof(dev->name));
	g_strlcpy(dev->description, tam_jtree_str(row, "description", ""),
		sizeof(dev->description));
	tam_jtree *props = tam_jtree_object_get(row, "properties");
	if (tam_jtree_is_type(props, TAM_JTREE_OBJECT)) {
		g_strlcpy(dev->nick, tam_jtree_str(props, "node.nick",
			tam_jtree_str(props, "device.profile.description", "")),
			sizeof(dev->nick));
		g_strlcpy(dev->icon, tam_jtree_str(props, "device.icon_name",
			tam_jtree_str(props, "device.icon-name", "")),
			sizeof(dev->icon));
		g_strlcpy(dev->product, tam_jtree_str(props, "device.product.name", ""),
			sizeof(dev->product));
		if (!dev->description[0])
			g_strlcpy(dev->description,
				tam_jtree_str(props, "node.description", ""),
				sizeof(dev->description));
	}
	dev->volume = channel_volume(tam_jtree_object_get(row, "volume"));
	tam_jtree *mute = tam_jtree_object_get(row, "mute");
	dev->muted = tam_jtree_is_type(mute, TAM_JTREE_BOOL) &&
		tam_jtree_get_boolean(mute);
}

static void load_devices_array(GPtrArray *list, tam_jtree *arr, bool sources_mode)
{
	if (!tam_jtree_is_type(arr, TAM_JTREE_ARRAY))
		return;
	size_t n = tam_jtree_array_length(arr);
	for (size_t i = 0; i < n && list->len < DEVICE_LIMIT; i++) {
		tam_jtree *row = tam_jtree_array_get_idx(arr, i);
		if (!tam_jtree_is_type(row, TAM_JTREE_OBJECT))
			continue;
		const char *name = tam_jtree_str(row, "name", "");
		if (!name || !*name)
			continue;
		if (sources_mode) {
			if (audio_is_monitor_source(name))
				continue;
			if (!strcmp(name, "quickshell"))
				continue;
		}
		struct audio_device *dev = g_new0(struct audio_device, 1);
		fill_device_from_json(dev, row);
		if (!dev->name[0]) {
			g_free(dev);
			continue;
		}
		g_ptr_array_add(list, dev);
	}
}

/* ---------- publish ---------- */

static char *line_for_device(const char *prefix, const struct audio_device *dev)
{
	if (!dev)
		return g_strdup_printf("%s: none", prefix);
	g_autofree char *label = audio_node_label(dev);
	if (dev->muted)
		return g_strdup_printf("%s: %s Muted", prefix, label);
	return g_strdup_printf("%s: %s %d%%", prefix, label,
		(int)lround(dev->volume * 100.0));
}

static char *build_tooltip(void)
{
	struct audio_device *out = audio_volume_sink();
	struct audio_device *in = audio_default_source_dev();
	g_autofree char *out_line = line_for_device("Output", out);
	g_autofree char *in_line = line_for_device("Input", in);
	return g_strdup_printf("%s\n%s\n\ntamlinux.audio v%s",
		out_line, in_line, AUDIO_VERSION);
}

void audio_publish(void)
{
	struct audio_device *out = audio_volume_sink();
	g_strlcpy(audio.glyph_buf,
		audio_output_icon(out, out ? out->volume : 0.0, out ? out->muted : true),
		sizeof(audio.glyph_buf));
	g_free(audio.tooltip);
	audio.tooltip = build_tooltip();
	if (audio.changed_cb)
		audio.changed_cb();
}

/* ---------- closed-env spawn ---------- */

char **audio_closed_env_argv(void)
{
	static const char *const keys[] = {
		"HOME", "LC_ALL", "LANG", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME",
		"XDG_STATE_HOME", "XDG_CACHE_HOME", "DBUS_SYSTEM_BUS_ADDRESS",
		"DBUS_SESSION_BUS_ADDRESS", "PULSE_SERVER", "PULSE_RUNTIME_PATH",
		"PIPEWIRE_RUNTIME_DIR", NULL
	};
	return dock_closed_env(keys);
}

static void bump_spawn(void)
{
	if (!audio.spawn_count_env)
		return;
	const char *cur = g_getenv(audio.spawn_count_env);
	int n = cur ? atoi(cur) : 0;
	g_autofree char *next = g_strdup_printf("%d", n + 1);
	g_setenv(audio.spawn_count_env, next, true);
}

void audio_clear_job(enum job_kind kind)
{
	g_clear_pointer(&audio.jobs[kind], tam_exec_finish);
}

bool audio_start_helper(enum job_kind kind, const char *const argv_tail[],
	tam_exec_done_fn done, void *data, int timeout_ms)
{
	if (audio.jobs[kind] || audio.offline)
		return false;
	bump_spawn();
	g_auto(GStrv) env = audio_closed_env_argv();
	GPtrArray *argv = g_ptr_array_new();
	for (size_t i = 0; env[i]; i++)
		g_ptr_array_add(argv, env[i]);
	for (size_t i = 0; argv_tail[i]; i++)
		g_ptr_array_add(argv, (char *)argv_tail[i]);
	g_ptr_array_add(argv, NULL);
	tam_exec_opts_t opts = {
		.timeout_ms = timeout_ms,
		.max_output = OUTPUT_LIMIT
	};
	audio.jobs[kind] = tam_exec_start(atom_main_loop(), (const char *const *)argv->pdata,
		&opts, done, data);
	g_ptr_array_free(argv, true);
	return audio.jobs[kind] != NULL;
}

void audio_start_detached(const char *const argv[])
{
	if (audio.offline)
		return;
	bump_spawn();
	tam_spawn_detached(argv);
}

/* ---------- parsers ---------- */

void audio_parse_status_payload(const char *raw)
{
	audio.default_sink[0] = '\0';
	audio.default_source[0] = '\0';
	clear_devices(&audio.sinks);
	clear_devices(&audio.sources);
	if (!audio.sinks)
		audio.sinks = g_ptr_array_new_with_free_func(audio_free_device);
	if (!audio.sources)
		audio.sources = g_ptr_array_new_with_free_func(audio_free_device);
	if (!raw || !*raw)
		return;

	const char *sinks_mark = strstr(raw, "---SINKS---\n");
	const char *sources_mark = strstr(raw, "---SOURCES---\n");
	g_autofree char *header = NULL;
	if (sinks_mark)
		header = g_strndup(raw, (size_t)(sinks_mark - raw));
	else
		header = g_strdup(raw);

	g_auto(GStrv) lines = g_strsplit(header, "\n", -1);
	for (size_t i = 0; lines[i]; i++) {
		g_auto(GStrv) parts = g_strsplit(lines[i], "\t", 3);
		if (!parts[0])
			continue;
		if (!strcmp(parts[0], "DEFAULT_SINK") && parts[1])
			g_strlcpy(audio.default_sink, parts[1], sizeof(audio.default_sink));
		else if (!strcmp(parts[0], "DEFAULT_SOURCE") && parts[1])
			g_strlcpy(audio.default_source, parts[1], sizeof(audio.default_source));
	}

	if (sinks_mark) {
		const char *json = sinks_mark + strlen("---SINKS---\n");
		size_t len = sources_mark ? (size_t)(sources_mark - json) : strlen(json);
		while (len > 0 && (json[len - 1] == '\n' || json[len - 1] == '\r'))
			len--;
		g_autofree char *copy = g_strndup(json, len);
		tam_jtree *arr = tam_jtree_parse_strict(copy, strlen(copy), TAM_JTREE_ARRAY);
		if (arr) {
			load_devices_array(audio.sinks, arr, false);
			tam_jtree_put(arr);
		}
	}
	if (sources_mark) {
		const char *json = sources_mark + strlen("---SOURCES---\n");
		size_t len = strlen(json);
		while (len > 0 && (json[len - 1] == '\n' || json[len - 1] == '\r'))
			len--;
		g_autofree char *copy = g_strndup(json, len);
		tam_jtree *arr = tam_jtree_parse_strict(copy, strlen(copy), TAM_JTREE_ARRAY);
		if (arr) {
			load_devices_array(audio.sources, arr, true);
			tam_jtree_put(arr);
		}
	}
}

bool audio_load_fixture(void)
{
	const char *path = g_getenv("TAMLINUX_AUDIO_FIXTURE");
	if (!path || !*path)
		return false;
	tam_jtree *doc = tam_jtree_read_file(path, OUTPUT_LIMIT, TAM_JTREE_OBJECT, NULL);
	if (!doc)
		return false;
	g_strlcpy(audio.default_sink, tam_jtree_str(doc, "default_sink", ""), sizeof(audio.default_sink));
	g_strlcpy(audio.default_source, tam_jtree_str(doc, "default_source", ""),
		sizeof(audio.default_source));
	g_strlcpy(audio.volume_sink_name, tam_jtree_str(doc, "volume_sink", audio.default_sink),
		sizeof(audio.volume_sink_name));
	clear_devices(&audio.sinks);
	clear_devices(&audio.sources);
	if (!audio.sinks)
		audio.sinks = g_ptr_array_new_with_free_func(audio_free_device);
	if (!audio.sources)
		audio.sources = g_ptr_array_new_with_free_func(audio_free_device);
	if (!audio.sink_available)
		audio.sink_available = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_hash_table_remove_all(audio.sink_available);
	load_devices_array(audio.sinks, tam_jtree_object_get(doc, "sinks"), false);
	load_devices_array(audio.sources, tam_jtree_object_get(doc, "sources"), true);
	tam_jtree *avail = tam_jtree_object_get(doc, "availability");
	if (tam_jtree_is_type(avail, TAM_JTREE_OBJECT)) {
		tam_jtree_object_foreach(avail, key, val) {
			gboolean ok = true;
			if (tam_jtree_is_type(val, TAM_JTREE_BOOL))
				ok = tam_jtree_get_boolean(val);
			else if (tam_jtree_is_type(val, TAM_JTREE_INT))
				ok = tam_jtree_get_int(val) != 0;
			else if (tam_jtree_is_type(val, TAM_JTREE_STRING))
				ok = strcmp(tam_jtree_get_string(val), "0") != 0;
			g_hash_table_insert(audio.sink_available, g_strdup(key),
				GINT_TO_POINTER(ok ? 1 : 0));
		}
	}
	tam_jtree_put(doc);
	audio_publish();
	return true;
}

/* ---------- live helpers ---------- */

static const char *status_script =
	"printf 'DEFAULT_SINK\\t%s\\n' \"$(pactl get-default-sink 2>/dev/null)\"; "
	"printf 'DEFAULT_SOURCE\\t%s\\n' \"$(pactl get-default-source 2>/dev/null)\"; "
	"printf '%s\\n' '---SINKS---'; "
	"pactl -f json list sinks 2>/dev/null || printf '[]\\n'; "
	"printf '%s\\n' '---SOURCES---'; "
	"pactl -f json list sources 2>/dev/null || printf '[]\\n'";

static void status_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	audio_clear_job(JOB_STATUS);
	if (!res || !res->stdout_buf)
		return;
	g_autofree char *raw = g_strndup(res->stdout_buf, res->stdout_len);
	audio_parse_status_payload(raw);
	audio_publish();
	if (audio.open_panel)
		audio_render_panel();
}

void audio_poll_status(void)
{
	if (audio.offline || !audio.enabled)
		return;
	const char *argv[] = { "/bin/sh", "-c", status_script, NULL };
	audio_start_helper(JOB_STATUS, argv, status_done, NULL, 12000);
}

static void volsink_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	audio_clear_job(JOB_VOLSINK);
	if (!res || !res->stdout_buf)
		return;
	g_autofree char *raw = g_strndup(res->stdout_buf, res->stdout_len);
	g_strstrip(raw);
	if (*raw)
		g_strlcpy(audio.volume_sink_name, raw, sizeof(audio.volume_sink_name));
	audio_publish();
	if (audio.open_panel)
		audio_render_panel();
}

void audio_poll_volsink(void)
{
	if (audio.offline || !audio.enabled)
		return;
	g_autofree char *helper = dock_tam_helper("tam-audio-output-sink");
	const char *argv[] = {
		helper ? helper : "tam-audio-output-sink", NULL
	};
	audio_start_helper(JOB_VOLSINK, argv, volsink_done, NULL, 5000);
}

static void avail_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	audio_clear_job(JOB_AVAIL);
	if (!res || !res->stdout_buf)
		return;
	if (!audio.sink_available)
		audio.sink_available = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree char *raw = g_strndup(res->stdout_buf, res->stdout_len);
	audio_parse_sink_availability(raw, audio.sink_available);
	if (audio.open_panel)
		audio_render_panel();
}

void audio_poll_availability(void)
{
	if (audio.offline || !audio.enabled || !audio.open_panel)
		return;
	g_autofree char *helper = dock_tam_helper("tam-audio-sink-availability");
	const char *argv[] = {
		helper ? helper : "tam-audio-sink-availability", NULL
	};
	audio_start_helper(JOB_AVAIL, argv, avail_done, NULL, 5000);
}

void audio_action_done(tam_exec_result_t *res, void *data)
{
	(void)res;
	(void)data;
	audio_clear_job(JOB_ACTION);
	audio_refresh();
}

bool audio_status_tick(void *unused)
{
	(void)unused;
	if (!audio.enabled || audio.offline)
		return false;
	audio_poll_status();
	return true;
}

bool audio_volsink_tick(void *unused)
{
	(void)unused;
	if (!audio.enabled || audio.offline)
		return false;
	audio_poll_volsink();
	return true;
}

bool audio_panel_tick(void *unused)
{
	(void)unused;
	if (!audio.open_panel)
		return false;
	if (audio.offline)
		return true;
	audio_poll_status();
	return true;
}

bool audio_avail_tick(void *unused)
{
	(void)unused;
	if (!audio.open_panel)
		return false;
	if (!audio.offline)
		audio_poll_availability();
	return true;
}
