/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio-private.h"

/* ---------- actions ---------- */

static void free_name(atom_widget *widget, void *data)
{
	(void)widget;
	g_free(data);
}

static bool any_audible(void)
{
	struct audio_device *out = audio_volume_sink();
	struct audio_device *in = audio_default_source_dev();
	bool out_ok = out && !out->muted;
	bool in_ok = in && !in->muted;
	return out_ok || in_ok;
}

static void set_device_mute(struct audio_device *dev, bool muted, bool is_source)
{
	if (!dev)
		return;
	if (audio.offline) {
		dev->muted = muted;
		audio_publish();
		if (audio.open_panel)
			audio_render_panel();
		return;
	}
	g_autofree char *cmd = g_strdup_printf(
		"pactl set-%s-mute %s %s",
		is_source ? "source" : "sink",
		dev->name,
		muted ? "1" : "0");
	const char *argv[] = { "/bin/sh", "-c", cmd, NULL };
	audio_start_helper(JOB_ACTION, argv, audio_action_done, NULL, 5000);
}

void audio_set_device_volume(struct audio_device *dev, double volume, bool is_source)
{
	if (!dev)
		return;
	volume = audio_clamp01(volume);
	if (audio.offline) {
		dev->volume = volume;
		if (volume > 0.0)
			dev->muted = false;
		audio_publish();
		if (audio.open_panel)
			audio_render_panel();
		return;
	}
	int pct = (int)lround(volume * 100.0);
	g_autofree char *cmd = g_strdup_printf(
		"pactl set-%s-mute %s 0; pactl set-%s-volume %s %d%%",
		is_source ? "source" : "sink",
		dev->name,
		is_source ? "source" : "sink",
		dev->name,
		pct);
	const char *argv[] = { "/bin/sh", "-c", cmd, NULL };
	audio_start_helper(JOB_ACTION, argv, audio_action_done, NULL, 5000);
}

void audio_toggle_mute(void)
{
	bool mute = any_audible();
	struct audio_device *out = audio_volume_sink();
	struct audio_device *in = audio_default_source_dev();
	if (audio.offline) {
		if (out)
			out->muted = mute;
		if (in)
			in->muted = mute;
		audio_publish();
		if (audio.open_panel)
			audio_render_panel();
		return;
	}
	if (!out && !in)
		return;
	GString *cmd = g_string_new(NULL);
	if (out)
		g_string_append_printf(cmd, "pactl set-sink-mute %s %s;", out->name,
			mute ? "1" : "0");
	if (in)
		g_string_append_printf(cmd, "pactl set-source-mute %s %s;", in->name,
			mute ? "1" : "0");
	const char *argv[] = { "/bin/sh", "-c", cmd->str, NULL };
	audio_start_helper(JOB_ACTION, argv, audio_action_done, NULL, 5000);
	g_string_free(cmd, true);
}

static void toggle_mute_clicked(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	audio_toggle_mute();
}

static void set_default_sink(atom_widget *button, void *data)
{
	(void)button;
	char *name = data;
	struct audio_device *dev = audio_find_by_name(audio.sinks, name);
	if (!dev)
		return;
	if (audio.offline) {
		g_strlcpy(audio.default_sink, name, sizeof(audio.default_sink));
		if (!audio.volume_sink_name[0])
			g_strlcpy(audio.volume_sink_name, name, sizeof(audio.volume_sink_name));
		audio_publish();
		if (audio.open_panel)
			audio_render_panel();
		return;
	}
	g_autofree char *helper = dock_tam_helper("tam-audio-output-set-default");
	g_autofree char *id = g_strdup_printf("%u", (unsigned)dev->index);
	const char *argv[] = {
		helper ? helper : "tam-audio-output-set-default",
		id, name, NULL
	};
	audio_start_detached(argv);
	g_strlcpy(audio.default_sink, name, sizeof(audio.default_sink));
	audio_publish();
	if (audio.open_panel)
		audio_render_panel();
	audio_poll_volsink();
}

static void set_default_source(atom_widget *button, void *data)
{
	(void)button;
	char *name = data;
	struct audio_device *dev = audio_find_by_name(audio.sources, name);
	if (!dev)
		return;
	if (audio.offline) {
		g_strlcpy(audio.default_source, name, sizeof(audio.default_source));
		audio_publish();
		if (audio.open_panel)
			audio_render_panel();
		return;
	}
	g_autofree char *helper = dock_tam_helper("tam-audio-input-set-default");
	g_autofree char *id = g_strdup_printf("%u", (unsigned)dev->index);
	const char *argv[] = {
		helper ? helper : "tam-audio-input-set-default",
		id, name, NULL
	};
	audio_start_detached(argv);
	g_strlcpy(audio.default_source, name, sizeof(audio.default_source));
	audio_publish();
	if (audio.open_panel)
		audio_render_panel();
}

/* ---------- volume canvas ---------- */

static void draw_vol(atom_widget *canvas, struct atom_surface *s, struct atom_rect a,
	void *data)
{
	enum vol_side side = (enum vol_side)GPOINTER_TO_INT(data);
	struct audio_device *dev = side == VOL_INPUT ? audio_default_source_dev() : audio_volume_sink();
	double vol = dev ? audio_clamp01(dev->volume) : 0.0;
	bool muted = !dev || dev->muted;
	atom_color track = atom_widget_color(canvas, "bg");
	atom_color fill = atom_widget_color(canvas, "accent");
	atom_color muted_fill = atom_widget_color(canvas, "muted");
	int radius = atom_widget_px(canvas, 4);
	if (side == VOL_OUTPUT || side == VOL_INPUT)
		audio.vol_bar_width[side] = a.w;
	atom_draw_rrect(s, a, radius, track);
	int fill_w = (int)lround((a.w) * (muted ? 0.0 : vol));
	if (fill_w > 0) {
		struct atom_rect bar = { a.x, a.y, fill_w, a.h };
		atom_draw_rrect(s, bar, radius, muted ? muted_fill : fill);
	}
}

static bool vol_input(atom_widget *canvas, const struct atom_canvas_input *in, void *data)
{
	enum vol_side side = (enum vol_side)GPOINTER_TO_INT(data);
	if (in->type != ATOM_CANVAS_PRESS)
		return false;
	struct audio_device *dev = side == VOL_INPUT ? audio_default_source_dev() : audio_volume_sink();
	if (!dev)
		return true;
	if (in->button == ATOM_POINTER_RIGHT) {
		set_device_mute(dev, !dev->muted, side == VOL_INPUT);
		return true;
	}
	if (in->button != ATOM_POINTER_LEFT)
		return false;
	int w = (side == VOL_OUTPUT || side == VOL_INPUT) ? audio.vol_bar_width[side] : 0;
	if (w <= 0)
		return true;
	double frac = audio_clamp01((double)in->x / (double)w);
	audio_set_device_volume(dev, frac, side == VOL_INPUT);
	atom_canvas_redraw(canvas);
	return true;
}

static void add_volume_bar(atom_widget *parent, enum vol_side side)
{
	atom_widget *canvas = atom_canvas_add(parent, draw_vol, GINT_TO_POINTER(side));
	if (!canvas)
		return;
	atom_expand(canvas, 1, 0);
	atom_min_size(canvas, 0, 18);
	atom_canvas_input_set(canvas, vol_input, GINT_TO_POINTER(side));
	atom_canvas_cursor_set(canvas, ATOM_CANVAS_CURSOR_POINTER);
	atom_tooltip_set(canvas, "Click to set volume · right-click to mute");
}

static void add_device_row(atom_widget *col, struct audio_device *dev, bool is_source,
	bool active)
{
	atom_widget *row = atom_box_add(col, ATOM_HORIZONTAL);
	if (!row)
		return;
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	const char *glyph = is_source ? audio_source_glyph(dev) : audio_sink_glyph(dev);
	atom_widget *icon = atom_label_add(row, glyph);
	atom_style(icon, active ? "accent" : "muted");
	g_autofree char *label = audio_node_label(dev);
	char *name = g_strdup(dev->name);
	atom_widget *btn = dock_button_add(row, label,
		is_source ? set_default_source : set_default_sink, name);
	if (btn) {
		atom_style(btn, active ? "accent" : "flat");
		atom_expand(btn, 1, 0);
		atom_on(btn, ATOM_DESTROY, free_name, name);
		atom_tooltip_set(btn, active ? "Current default" : "Set as default");
	} else {
		g_free(name);
	}
}

/* ---------- panel ---------- */

void audio_render_panel(void)
{
	if (!audio.open_panel)
		return;
	atom_del(audio.open_panel->content);
	audio.open_panel->content = atom_box_add(audio.open_panel->root, ATOM_VERTICAL);
	if (!audio.open_panel->content)
		return;
	atom_expand(audio.open_panel->content, 1, 1);
	atom_box_padding_set(audio.open_panel->content, 0);
	atom_box_spacing_set(audio.open_panel->content, 8);
	atom_widget *scroller = atom_scroller_add(audio.open_panel->content);
	if (!scroller)
		return;
	atom_expand(scroller, 1, 1);
	atom_scroller_keyboard_set(scroller, true);
	atom_widget *col = atom_box_add(scroller, ATOM_VERTICAL);
	if (!col)
		return;
	atom_box_padding_set(col, 4);
	atom_box_spacing_set(col, 8);
	atom_min_size(col, 380, 0);

	struct audio_device *out = audio_volume_sink();
	struct audio_device *in = audio_default_source_dev();
	const char *icon = audio_output_icon(out, out ? out->volume : 0.0, out ? out->muted : true);

	atom_widget *hero = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(hero, 0);
	atom_box_spacing_set(hero, 12);
	atom_widget *icon_l = atom_label_add(hero, icon);
	atom_style(icon_l, "title");
	atom_widget *hero_text = atom_box_add(hero, ATOM_VERTICAL);
	atom_expand(hero_text, 1, 0);
	atom_box_padding_set(hero_text, 0);
	atom_box_spacing_set(hero_text, 2);
	atom_widget *title = atom_label_add(hero_text, "Audio");
	atom_style(title, "title");
	g_autofree char *mood = g_ascii_strup(audio_output_volume_name(
		out ? out->volume : 0.0, out ? out->muted : true), -1);
	atom_widget *meta = atom_label_add(hero_text, mood);
	atom_style(meta, "muted");
	atom_widget *tog = dock_button_add(hero, any_audible() ? "Mute" : "Unmute",
		toggle_mute_clicked, NULL);
	if (tog)
		atom_tooltip_set(tog, any_audible() ? "Mute output and input" :
			"Unmute output and input");

	atom_separator_add(col);

	/* OUTPUT */
	atom_widget *out_head = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(out_head, 0);
	atom_box_spacing_set(out_head, 8);
	atom_widget *out_title = atom_label_add(out_head, "OUTPUT");
	atom_style(out_title, "heading");
	atom_expand(out_title, 1, 0);
	g_autofree char *out_pct = out ?
		g_strdup_printf("%d%%", (int)lround(out->volume * 100.0)) : g_strdup("—");
	atom_widget *out_pct_l = atom_label_add(out_head, out_pct);
	atom_style(out_pct_l, "muted");
	if (out)
		add_volume_bar(col, VOL_OUTPUT);
	else {
		atom_widget *empty = atom_label_add(col, "No audio output");
		atom_style(empty, "muted");
	}
	bool showed_sink = false;
	if (audio.sinks) {
		for (guint i = 0; i < audio.sinks->len; i++) {
			struct audio_device *d = g_ptr_array_index(audio.sinks, i);
			bool is_default = audio.default_sink[0] && !strcmp(d->name, audio.default_sink);
			if (!is_default && !audio_sink_is_available(d->name))
				continue;
			add_device_row(col, d, false, is_default);
			showed_sink = true;
		}
	}
	if (out && !showed_sink)
		add_device_row(col, out, false, true);

	/* INPUT */
	bool has_input = (audio.sources && audio.sources->len > 0) || in != NULL;
	if (has_input) {
		atom_separator_add(col);
		atom_widget *in_head = atom_box_add(col, ATOM_HORIZONTAL);
		atom_box_padding_set(in_head, 0);
		atom_box_spacing_set(in_head, 8);
		atom_widget *in_title = atom_label_add(in_head, "INPUT");
		atom_style(in_title, "heading");
		atom_expand(in_title, 1, 0);
		g_autofree char *in_pct = in ?
			g_strdup_printf("%d%%", (int)lround(in->volume * 100.0)) :
			g_strdup("—");
		atom_widget *in_pct_l = atom_label_add(in_head, in_pct);
		atom_style(in_pct_l, "muted");
		if (in)
			add_volume_bar(col, VOL_INPUT);
		else {
			atom_widget *empty = atom_label_add(col, "No audio input");
			atom_style(empty, "muted");
		}
		if (audio.sources) {
			for (guint i = 0; i < audio.sources->len; i++) {
				struct audio_device *d = g_ptr_array_index(audio.sources, i);
				bool is_default = audio.default_source[0] &&
					!strcmp(d->name, audio.default_source);
				add_device_row(col, d, true, is_default);
			}
		}
	}

	atom_separator_add(col);
	atom_widget *ver = atom_label_add(col, "tamlinux.audio v" AUDIO_VERSION);
	atom_style(ver, "muted");
}

static void panel_destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	struct panel_view *view = data;
	if (view->poll_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->poll_timer);
	if (view->avail_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->avail_timer);
	if (audio.open_panel == view)
		audio.open_panel = NULL;
	g_free(view);
}

bool audio_panel(atom_widget *parent, void (*close_cb)(void))
{
	if (!parent) {
		if (audio.open_panel)
			audio_render_panel();
		return audio.open_panel != NULL;
	}
	atom_widget *root = atom_box_add(parent, ATOM_VERTICAL);
	if (!root)
		return false;
	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 0);
	struct panel_view *view = g_new0(struct panel_view, 1);
	view->root = root;
	view->close_cb = close_cb;
	if (atom_on(root, ATOM_DESTROY, panel_destroyed, view) != 0) {
		g_free(view);
		atom_del(root);
		return false;
	}
	audio.open_panel = view;
	if (audio.offline)
		audio_load_fixture();
	else {
		audio_poll_status();
		audio_poll_volsink();
		audio_poll_availability();
	}
	audio_render_panel();
	view->poll_timer = atom_loop_timer(atom_main_loop(), PANEL_POLL_MS, audio_panel_tick, NULL);
	view->avail_timer = atom_loop_timer(atom_main_loop(), AVAIL_POLL_MS, audio_avail_tick, NULL);
	return true;
}

/* ---------- public API ---------- */

void audio_refresh(void)
{
	if (audio.offline)
		audio_load_fixture();
	else {
		audio_poll_status();
		audio_poll_volsink();
		if (audio.open_panel)
			audio_poll_availability();
	}
	if (audio.open_panel)
		audio_render_panel();
}

bool audio_visible(void)
{
	return true;
}

const char *audio_label(void)
{
	if (!audio.glyph_buf[0])
		g_strlcpy(audio.glyph_buf, AUDIO_GLYPH_MUTE, sizeof(audio.glyph_buf));
	return audio.glyph_buf;
}

const char *audio_tooltip(void)
{
	return audio.tooltip ? audio.tooltip : "No audio\n\ntamlinux.audio v" AUDIO_VERSION;
}

void audio_update(tam_jtree *settings, bool active)
{
	(void)settings;
	bool was = audio.enabled;
	audio.enabled = active;
	audio.offline = g_strcmp0(g_getenv("TAMLINUX_AUDIO_OFFLINE"), "1") == 0;
	if (!audio.enabled) {
		if (audio.status_timer) {
			atom_loop_timer_cancel(atom_main_loop(), audio.status_timer);
			audio.status_timer = 0;
		}
		if (audio.volsink_timer) {
			atom_loop_timer_cancel(atom_main_loop(), audio.volsink_timer);
			audio.volsink_timer = 0;
		}
		for (int i = 0; i <= JOB_LAST; i++)
			audio_clear_job(i);
		return;
	}
	if (!was) {
		if (audio.offline) {
			audio_load_fixture();
		} else {
			audio_poll_status();
			audio_poll_volsink();
			if (!audio.status_timer && atom_main_loop())
				audio.status_timer = atom_loop_timer(atom_main_loop(), STATUS_POLL_MS,
					audio_status_tick, NULL);
			if (!audio.volsink_timer && atom_main_loop())
				audio.volsink_timer = atom_loop_timer(atom_main_loop(), VOLSINK_POLL_MS,
					audio_volsink_tick, NULL);
		}
	}
}

void audio_start(void (*changed)(void))
{
	audio.changed_cb = changed;
	audio.offline = g_strcmp0(g_getenv("TAMLINUX_AUDIO_OFFLINE"), "1") == 0;
	audio.spawn_count_env = g_strdup(g_getenv("TAMLINUX_AUDIO_SPAWN_COUNT"));
	audio.default_sink[0] = audio.default_source[0] = audio.volume_sink_name[0] = '\0';
	g_strlcpy(audio.glyph_buf, AUDIO_GLYPH_MUTE, sizeof(audio.glyph_buf));
	if (!audio.sinks)
		audio.sinks = g_ptr_array_new_with_free_func(audio_free_device);
	if (!audio.sources)
		audio.sources = g_ptr_array_new_with_free_func(audio_free_device);
	if (!audio.sink_available)
		audio.sink_available = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	if (audio.offline)
		audio_load_fixture();
	else
		audio_publish();
}

void audio_stop(void)
{
	if (audio.status_timer) {
		atom_loop_timer_cancel(atom_main_loop(), audio.status_timer);
		audio.status_timer = 0;
	}
	if (audio.volsink_timer) {
		atom_loop_timer_cancel(atom_main_loop(), audio.volsink_timer);
		audio.volsink_timer = 0;
	}
	for (int i = 0; i <= JOB_LAST; i++)
		audio_clear_job(i);
	g_clear_pointer(&audio.sinks, g_ptr_array_unref);
	g_clear_pointer(&audio.sources, g_ptr_array_unref);
	g_clear_pointer(&audio.sink_available, g_hash_table_unref);
	g_clear_pointer(&audio.tooltip, g_free);
	g_clear_pointer(&audio.spawn_count_env, g_free);
	audio.changed_cb = NULL;
	audio.enabled = false;
	audio.open_panel = NULL;
	audio.default_sink[0] = audio.default_source[0] = audio.volume_sink_name[0] = '\0';
}
