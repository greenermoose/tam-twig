/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unprivileged selection overlay. Never inherit a capture connection. */
#include "xdg-output-unstable-v1-client.h"
#include <atom/wl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct box { int x, y, w, h; };
struct screen {
	struct atom_wl_window window;
	struct wl_output *output;
	struct zxdg_output_v1 *logical;
	int x, y, w, h;
	bool positioned, dirty;
};
static struct atom_wl_display display;
static struct screen screens[ATOM_WL_OUTPUTS];
static struct zxdg_output_manager_v1 *manager;
static struct box candidates[512];
static size_t count;
static int x, y, start_x, start_y;
static bool pressed, point, windows, portal;
static int result = -1;

static void position(void *data, struct zxdg_output_v1 *o, int32_t a, int32_t b)
{
	(void)o;
	struct screen *s = data;
	s->x = a;
	s->y = b;
	s->positioned = true;
}
static void size(void *d, struct zxdg_output_v1 *o, int32_t w, int32_t h)
{
	(void)d; (void)o; (void)w; (void)h;
}
static void done(void *d, struct zxdg_output_v1 *o) { (void)d; (void)o; }
static const struct zxdg_output_v1_listener listener = {
	.logical_position = position, .logical_size = size, .done = done
};

static void added(void *d, struct wl_registry *r, uint32_t id, const char *name, uint32_t v)
{
	(void)d; (void)v;
	if (!strcmp(name, zxdg_output_manager_v1_interface.name))
		manager = wl_registry_bind(r, id, &zxdg_output_manager_v1_interface, 1);
	if (!strcmp(name, wl_output_interface.name))
		for (size_t i = 0; i < display.noutputs; ++i)
			if (display.outputs[i].global == id)
				screens[i].output = wl_registry_bind(r, id, &wl_output_interface, 1);
}
static void removed(void *d, struct wl_registry *r, uint32_t id)
{
	(void)d; (void)r; (void)id;
}
static const struct wl_registry_listener globals = {added, removed};

/* Ta supplies output IDs and pointer events. xdg-output supplies the logical
 * origin of the same global, including negative monitor coordinates. */
static bool origins(void)
{
	struct wl_display *wl = wl_display_connect(NULL);
	if (!wl)
		return false;
	bool ok = false;
	struct wl_registry *r = wl_display_get_registry(wl);
	if (!r || wl_registry_add_listener(r, &globals, NULL) ||
	    wl_display_roundtrip(wl) < 0 || !manager)
		goto out;
	for (size_t i = 0; i < display.noutputs; ++i) {
		struct screen *s = &screens[i];
		if (!s->output)
			goto out;
		s->logical = zxdg_output_manager_v1_get_xdg_output(manager, s->output);
		if (!s->logical || zxdg_output_v1_add_listener(s->logical, &listener, s))
			goto out;
	}
	ok = wl_display_roundtrip(wl) >= 0;
out:
	wl_display_disconnect(wl);
	return ok;
}

static struct box selection(void)
{
	struct box b = {x, y, 1, 1};
	if (point)
		return b;
	if (pressed && !windows) {
		b.x = x < start_x ? x : start_x;
		b.y = y < start_y ? y : start_y;
		b.w = abs(x - start_x);
		b.h = abs(y - start_y);
		if ((int64_t)b.w * b.h >= 20 || !count) {
			if (!b.w) b.w = 1;
			if (!b.h) b.h = 1;
			return b;
		}
	}
	b.w = b.h = 0;
	for (size_t i = 0; i < count; i++) {
		struct box a = candidates[i];
		if (x >= a.x && y >= a.y && x < a.x + a.w && y < a.y + a.h &&
		    (!b.w || (int64_t)a.w * a.h < (int64_t)b.w * b.h))
			b = a;
	}
	return b;
}

static void paint(struct screen *s)
{
	if (!s->dirty || !s->w || !s->h || atom_wl_window_frame_pending(&s->window))
		return;
	struct atom_buffer *buf = atom_wl_window_buffer(&s->window, s->w, s->h);
	if (!buf)
		return;
	struct box b = selection();
	int left = b.x - s->x, top = b.y - s->y;
	int right = left + b.w, bottom = top + b.h;
	for (int row = 0; row < s->h; ++row) {
		uint32_t *p = buf->pixels + (size_t)row * s->w;
		for (int col = 0; col < s->w; ++col) {
			bool inside = col >= left && col < right && row >= top && row < bottom;
			bool edge = inside && (col == left || col == right-1 || row == top || row == bottom-1);
			bool cross = point && (col == left || row == top) && !inside;
			p[col] = cross || (edge && !point) ? 0xff65d9ff : inside ? 0 : 0x66000000;
		}
	}
	s->dirty = false;
	atom_wl_window_present(&s->window, buf, s->w, s->h);
}

static void configure(void *data, int w, int h)
{
	struct screen *s = data;
	if (w <= 0 || h <= 0 || w > 16384 || h > 16384) { result = 2; return; }
	s->w = w;
	s->h = h;
	s->dirty = true;
}
static void cancel(void *data) { (void)data; result = 1; }
static void key(void *data, uint32_t code, bool down)
{
	if (down && code == KEY_ESC) cancel(data);
}
static void move(void *data, double a, double b)
{
	struct screen *s = data;
	x = s->x + (int)a;
	y = s->y + (int)b;
	for (size_t i = 0; i < display.noutputs; ++i)
		screens[i].dirty = true;
}
static void button(void *data, uint32_t code, bool down, uint32_t time)
{
	(void)time;
	if (code == BTN_RIGHT) { cancel(data); return; }
	if (code != BTN_LEFT) return;
	if (down) {
		start_x = x;
		start_y = y;
		pressed = true;
	} else if (pressed) {
		struct box b = selection();
		if (!b.w || !b.h) { cancel(data); return; }
		int n = printf(portal ? "%d %d %d %d\n" : "%d,%d %dx%d\n", b.x,b.y,b.w,b.h);
		result = n < 0 || fflush(stdout) ? 2 : 0;
	}
}
static const struct atom_wl_window_events events = {
	.configure = configure, .close = cancel, .key = key, .pointer_enter = move,
	.pointer_motion = move, .pointer_button = button
};

int main(int argc, char **argv)
{
	if (getenv("WAYLAND_SOCKET")) return 2;
	bool smart = false;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-p")) point = true;
		else if (!strcmp(argv[i], "-r")) windows = true;
		else if (!strcmp(argv[i], "--smart")) smart = true;
		else if (!strcmp(argv[i], "--portal")) portal = true;
		else return 2;
	}
	if (windows || smart) {
		char line[256];
		while (fgets(line, sizeof(line), stdin)) {
			struct box b;
			if (sscanf(line, "%9d,%9d %6dx%6d", &b.x,&b.y,&b.w,&b.h) == 4 &&
			    b.w > 0 && b.h > 0 && count < 512)
				candidates[count++] = b;
		}
	}
	if (atom_wl_display_open(&display) || !display.noutputs || !origins()) return 2;
	size_t outputs = display.noutputs;
	for (size_t i = 0; i < outputs; i++) {
		struct screen *s = &screens[i];
		if (!s->positioned || atom_wl_layer_open_on(&s->window, &display, "tam-pick",
		    display.outputs[i].id, 3, 15, 0, 0, &events, s)) return 2;
		s->window.argb = true;
		atom_wl_layer_set_exclusive_zone(&s->window, -1);
		atom_wl_layer_set_keyboard(&s->window, true);
		atom_wl_layer_commit(&s->window);
	}
	while (result < 0 && display.noutputs == outputs) {
		for (size_t i = 0; i < outputs; ++i) paint(&screens[i]);
		int status = atom_wl_display_flush(&display);
		struct pollfd fd = {atom_wl_display_fd(&display), POLLIN | (status > 0 ? POLLOUT : 0), 0};
		if (status < 0 || poll(&fd, 1, 90000) <= 0 ||
		    (fd.revents & (POLLERR | POLLHUP | POLLNVAL)) ||
		    ((fd.revents & POLLIN) && atom_wl_display_dispatch(&display))) break;
	}
	for (size_t i = 0; i < outputs; i++) atom_wl_window_close(&screens[i].window);
	atom_wl_display_close(&display);
	return result < 0 ? 2 : result;
}
