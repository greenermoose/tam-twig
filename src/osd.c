/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "osd.h"
#include "audio-widget.h"
#include "dock-util.h"

#include <glib.h>
#include <math.h>

enum { OSD_WIDTH = 320, OSD_HEIGHT = 48, OSD_MARGIN = 24, OSD_MS = 1200,
	OSD_MAX_MS = 60000, OSD_TEXT = 120, OUTPUT_LIMIT = 24 };

const char osd_style[] = "[style]\n"
	"window.dock-osd.bg = #00000000\n"
	"window.dock-osd.padding = 0\n";

static const struct { const char *name, *glyph; } icons[] = {
	{ "volume-muted", AUDIO_GLYPH_MUTE }, { "volume-mute", AUDIO_GLYPH_MUTE },
	{ "muted", AUDIO_GLYPH_MUTE }, { "mute", AUDIO_GLYPH_MUTE },
	{ "volume-low", AUDIO_GLYPH_LOW }, { "volume-medium", AUDIO_GLYPH_MED },
	{ "volume-high", AUDIO_GLYPH_HIGH }, { "volume", AUDIO_GLYPH_HIGH },
	{ "microphone-muted", AUDIO_GLYPH_MIC_MUTE }, { "microphone-off", AUDIO_GLYPH_MIC_MUTE },
	{ "mic-muted", AUDIO_GLYPH_MIC_MUTE }, { "mic-off", AUDIO_GLYPH_MIC_MUTE },
	{ "microphone", AUDIO_GLYPH_MIC }, { "mic", AUDIO_GLYPH_MIC },
	{ "keyboard", "\U000F030C" },
	{ "brightness", AUDIO_GLYPH_DISPLAY }, { "display", AUDIO_GLYPH_DISPLAY },
	{ "touchpad", "\U000F07F8" },
	{ "touch", "\U000F0741" }, { "touchscreen", "\U000F0741" },
	{ "reboot", "\U000F0709" }, { "restart", "\U000F0709" },
	{ "shutdown", "\U000F0425" }, { "power", "\U000F0425" }, { "poweroff", "\U000F0425" },
	{ "logout", "\U000F0343" }, { "suspend", "\U000F04B2" },
	{ "media", "\U000F075A" }, { "media-source", "\U000F075A" },
	{ "media-play", "\U000F040A" }, { "media-pause", "\U000F03E4" },
	{ "media-stop", "\U000F04DB" },
	{ "media-next", "\U000F04AD" }, { "media-previous", "\U000F04AE" },
};

static struct {
	atom_widget *window, *card;
	uint32_t output;
	bool at_bottom;
	int timer;
	double level;
} osd;

/* A name from the table, or a glyph passed as itself. */
static const char *icon_glyph(const char *name)
{
	for (size_t i = 0; i < G_N_ELEMENTS(icons); i++)
		if (!g_ascii_strcasecmp(name, icons[i].name))
			return icons[i].glyph;
	return g_utf8_strlen(name, -1) <= 2 ? name : "";
}

/* Callers send numbers as numbers or as text, and "" for none. */
static bool number(dock_json *request, const char *key, double *value)
{
	const char *text = dock_json_str(request, key, NULL);
	if (text) {
		char *end;
		*value = g_ascii_strtod(text, &end);
		if (end == text || *end)
			return false;
	} else {
		*value = dock_json_num(request, key, NAN);
	}
	return isfinite(*value);
}

static void draw_level(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect r, void *data)
{
	(void)data;
	int radius = r.h / 2;
	atom_draw_rrect(s, r, radius, atom_widget_color(canvas, "bg"));
	r.w = (int)lround(r.w * osd.level);
	if (r.w > 0)
		atom_draw_rrect(s, r, MIN(radius, r.w / 2), atom_widget_color(canvas, "accent"));
}

static void on_closed(atom_widget *window, void *data)
{
	(void)window;
	(void)data;
	osd_close();
}

void osd_close(void)
{
	if (osd.timer)
		atom_loop_timer_cancel(atom_main_loop(), osd.timer);
	osd.timer = 0;
	atom_widget *window = osd.window;
	osd.window = osd.card = NULL;
	atom_del(window);
}

static bool timed_out(void *data)
{
	(void)data;
	osd.timer = 0;
	osd_close();
	return false;
}

bool osd_open(void)
{
	return osd.window != NULL;
}

static uint32_t find_output(const char *name)
{
	struct atom_output_info outputs[OUTPUT_LIMIT];
	size_t count = MIN(atom_outputs(outputs, OUTPUT_LIMIT), (size_t)OUTPUT_LIMIT);
	for (size_t i = 0; i < count; i++)
		if (!strcmp(outputs[i].name, name))
			return outputs[i].id;
	return count ? outputs[0].id : 0;
}

static bool open_window(const char *output, bool at_bottom)
{
	uint32_t id = find_output(output);
	if (osd.window && osd.output == id && osd.at_bottom == at_bottom)
		return true;
	osd_close();
	osd.output = id;
	osd.at_bottom = at_bottom;
	osd.window = atom_layer_add("tamlinux-osd", id, ATOM_LAYER_OVERLAY,
		at_bottom ? ATOM_ANCHOR_BOTTOM : ATOM_ANCHOR_TOP, OSD_WIDTH, OSD_HEIGHT);
	if (!osd.window)
		return false;
	atom_style(osd.window, "dock-osd");
	atom_layer_margin_set(osd.window, OSD_MARGIN, 0, OSD_MARGIN, 0);
	if (atom_layer_alpha_enable(osd.window) != 0 ||
	    atom_on(osd.window, ATOM_CLOSE, on_closed, NULL) != 0) {
		osd_close();
		return false;
	}
	return true;
}

static bool fill(const char *glyph, const char *text, bool level)
{
	atom_del(osd.card);
	osd.card = atom_box_add(osd.window, ATOM_HORIZONTAL);
	if (!osd.card)
		return false;
	atom_style(osd.card, "card");
	atom_expand(osd.card, 1, 1);
	atom_box_spacing_set(osd.card, 10);
	if (*glyph) {
		atom_widget *icon = atom_label_add(osd.card, glyph);
		atom_style(icon, "title");
		/* Volume glyphs differ in width; keep the bar in place. */
		atom_min_size(icon, 24, 0);
		atom_align(icon, ATOM_FILL, ATOM_CENTER);
	}
	if (level) {
		atom_widget *bar = atom_canvas_add(osd.card, draw_level, NULL);
		atom_min_size(bar, 40, 8);
		atom_expand(bar, 1, 0);
		atom_align(bar, ATOM_FILL, ATOM_CENTER);
	}
	if (*text) {
		atom_widget *label = atom_label_add(osd.card, text);
		atom_align(label, ATOM_FILL, ATOM_CENTER);
		if (level)
			atom_min_size(label, 44, 0);
		else
			atom_expand(label, 1, 0);
	}
	return true;
}

/* One line of plain text. */
static char *plain(const char *text)
{
	GString *out = g_string_new(NULL);
	size_t count = 0;
	for (const char *p = text; *p && count < OSD_TEXT; p = g_utf8_next_char(p), count++) {
		gunichar c = g_utf8_get_char(p);
		g_string_append_unichar(out, g_unichar_iscntrl(c) ? ' ' : c);
	}
	return g_strstrip(g_string_free(out, FALSE));
}

bool osd_show(dock_json *request, const char *output, bool at_bottom)
{
	const char *icon = dock_json_str(request, "icon", "");
	const char *raw = dock_json_str(request, "message", "");
	const char *progress = dock_json_str(request, "progressText", "");
	if (!g_utf8_validate(icon, -1, NULL) || !g_utf8_validate(raw, -1, NULL) ||
	    !g_utf8_validate(progress, -1, NULL))
		return false;
	g_autofree char *message = plain(raw);
	double value, max, duration;
	bool level = !*message && number(request, "value", &value);
	g_autofree char *text = NULL;
	if (level) {
		if (!number(request, "max", &max) || max <= 0)
			max = 100;
		osd.level = CLAMP(value / max, 0.0, 1.0);
		text = *progress ? plain(progress) : g_strdup_printf("%.0f%%", osd.level * 100);
	} else {
		text = g_strdup(message);
	}
	const char *glyph = *icon ? icon_glyph(icon) : level ?
		osd.level <= 0 ? AUDIO_GLYPH_MUTE : osd.level <= 0.33 ? AUDIO_GLYPH_LOW :
		osd.level <= 0.66 ? AUDIO_GLYPH_MED : AUDIO_GLYPH_HIGH : "";
	if (!*text && !*glyph)
		return false;
	if (!number(request, "duration", &duration) || duration <= 0)
		duration = OSD_MS;
	if (!open_window(output, at_bottom) || !fill(glyph, text, level)) {
		osd_close();
		return false;
	}
	if (osd.timer)
		atom_loop_timer_cancel(atom_main_loop(), osd.timer);
	osd.timer = atom_loop_timer(atom_main_loop(), (uint64_t)MIN(duration, OSD_MAX_MS),
		timed_out, NULL);
	return true;
}
