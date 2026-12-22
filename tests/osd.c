/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the on-screen display accepts, without a display. */
#include "../src/osd.c"

#include <assert.h>
#include <stdio.h>

static double value_of(const char *json, bool *ok)
{
	double value = 0;
	dock_json *doc = dock_json_parse(json);
	assert(doc);
	*ok = number(doc, "v", &value);
	dock_json_put(doc);
	return value;
}

int main(void)
{
	bool ok;
	assert(value_of("{\"v\":\"50\"}", &ok) == 50 && ok);
	assert(value_of("{\"v\":700}", &ok) == 700 && ok);
	const char *bad[] = { "{\"v\":\"\"}", "{\"v\":\"5x\"}", "{\"v\":\"nan\"}", "{\"v\":\"inf\"}",
		"{\"v\":[]}", "{\"v\":null}", "{}" };
	for (size_t i = 0; i < G_N_ELEMENTS(bad); i++) {
		value_of(bad[i], &ok);
		assert(!ok);
	}
	/* Every name the Tamlinux commands send has a glyph. */
	const char *names[] = { "volume-muted", "volume-low", "volume-medium", "volume-high",
		"microphone", "microphone-muted", "brightness", "keyboard", "touchpad",
		"touchscreen", "reboot", "shutdown", "logout", "suspend" };
	for (size_t i = 0; i < G_N_ELEMENTS(names); i++)
		assert(*icon_glyph(names[i]));
	assert(!*icon_glyph("no-such-icon"));
	assert(!strcmp(icon_glyph("\U000F0709"), "\U000F0709"));
	g_autofree char *text = plain(" a\nb\x1b ");
	assert(!strcmp(text, "a b"));
	puts("osd: ok");
	return 0;
}
