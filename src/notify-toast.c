/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
/* One small layer surface for each toast, so the space around toasts stays
 * clickable. None of them asks for the keyboard. */
#include "notify-toast.h"
#include "dock-util.h"
#include "menu-control.h"

#include <glib.h>

enum { TOAST_WIDTH = 360, TOAST_MARGIN = 10, TOAST_GAP = 8, TOAST_IMAGE = 48,
	TOAST_BODY_CHARS = 240, OUTPUT_LIMIT = 24,
	MEASURE_HEIGHT = 1000 };

struct toast {
	struct notify_item *item;
	atom_widget *window, *content, *text;
	atom_widget *buttons[1 + NOTIFY_ACTION_LIMIT];
	int height;
};

const char notify_toast_style[] = "[style]\n"
	"window.dock-toast.bg = #00000000\n"
	"window.dock-toast.padding = 0\n"
	"box.dock-toast-critical.bg = danger-bg\n"
	"box.dock-toast-critical.radius = radius\n"
	"box.dock-toast-critical.padding = padding\n"
	"box.dock-toast-row.bg = #00000000\n";

static uint32_t output;

static void draw_image(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect r, void *data)
{
	GdkPixbuf *image = data;
	double scale = MIN((double)r.w / gdk_pixbuf_get_width(image),
		(double)r.h / gdk_pixbuf_get_height(image));
	int w = MAX(1, (int)(gdk_pixbuf_get_width(image) * scale));
	int h = MAX(1, (int)(gdk_pixbuf_get_height(image) * scale));
	(void)canvas;
	g_autoptr(GdkPixbuf) scaled = gdk_pixbuf_scale_simple(image, w, h, GDK_INTERP_BILINEAR);
	if (!scaled)
		return;
	int channels = gdk_pixbuf_get_n_channels(scaled);
	int stride = gdk_pixbuf_get_rowstride(scaled);
	const guchar *pixels = gdk_pixbuf_read_pixels(scaled);
	struct atom_rect dot = { 0, 0, 1, 1 };
	for (int y = 0; y < h; y++) {
		const guchar *p = pixels + (size_t)y * (size_t)stride;
		dot.y = r.y + (r.h - h) / 2 + y;
		for (int x = 0; x < w; x++, p += channels) {
			dot.x = r.x + (r.w - w) / 2 + x;
			atom_draw_fill(s, dot, (atom_color)(channels == 4 ? p[3] : 255) << 24 |
				(atom_color)p[0] << 16 | (atom_color)p[1] << 8 | p[2]);
		}
	}
}

/* ---------- user actions ----------
 * An action deletes the toast, so each runs after the event returns. The
 * job carries the id: the notification may be gone by then. */

static struct { uint32_t id; size_t action; bool dismiss, queued; } pending;

static void pending_run(void *data)
{
	(void)data;
	pending.queued = false;
	const char *key = NULL;
	for (size_t i = 0; pending.action != SIZE_MAX && i < notify_count(); i++) {
		struct notify_item *item = notify_at(i);
		if (item->id == pending.id && pending.action < item->action_count)
			key = item->actions[pending.action].key;
	}
	if (pending.dismiss)
		notify_dismiss(pending.id);
	else if (key || pending.action == SIZE_MAX)
		notify_invoke(pending.id, key);
}

static void act(struct toast *toast, bool dismiss, size_t action)
{
	if (pending.queued)
		return;
	pending.id = toast->item->id;
	pending.dismiss = dismiss;
	pending.action = action;
	pending.queued = atom_loop_defer(atom_main_loop(), pending_run, NULL) == 0;
}

static void on_dismiss(atom_widget *button, void *data)
{
	(void)button;
	act(data, true, SIZE_MAX);
}

static void on_action(atom_widget *button, void *data)
{
	act(data, false, GPOINTER_TO_SIZE(atom_data_get(button)));
}

static bool on_press(atom_widget *hit, int x, int y, enum atom_pointer_button button,
	void *data)
{
	(void)hit;
	(void)x;
	(void)y;
	if (button == ATOM_POINTER_LEFT)
		return false;
	act(data, true, SIZE_MAX);
	return true;
}

static void on_click(atom_widget *hit, int x, int y, void *data)
{
	struct toast *toast = data;
	(void)x;
	(void)y;
	for (size_t i = 0; i < G_N_ELEMENTS(toast->buttons); i++)
		if (hit && hit == toast->buttons[i])
			return;
	act(toast, false, SIZE_MAX);
}

/* ---------- surfaces ---------- */

static void layout(void)
{
	int top = TOAST_MARGIN;
	for (size_t i = notify_count(); i-- > 0;) {
		struct toast *toast = notify_at(i)->view;
		if (!toast || !toast->window)
			continue;
		atom_layer_margin_set(toast->window, top, TOAST_MARGIN, 0, 0);
		top += toast->height + TOAST_GAP;
	}
}

static atom_widget *row_add(atom_widget *parent, enum atom_orient orient)
{
	atom_widget *box = atom_box_add(parent, orient);
	atom_box_padding_set(box, 0);
	atom_style(box, "dock-toast-row");
	return box;
}

static bool fill(struct toast *toast)
{
	struct notify_item *item = toast->item;
	atom_del(toast->content);
	memset(toast->buttons, 0, sizeof(toast->buttons));
	atom_widget *card = toast->content = atom_box_add(toast->window, ATOM_VERTICAL);
	if (!card)
		return false;
	atom_style(card, item->urgency == NOTIFY_CRITICAL ? "dock-toast-critical" : "card");
	atom_expand(card, 1, 1);
	atom_widget *row = row_add(card, ATOM_HORIZONTAL);
	atom_expand(row, 1, 1);
	if (item->image) {
		atom_widget *image = atom_canvas_add(row, draw_image, item->image);
		atom_min_size(image, TOAST_IMAGE, TOAST_IMAGE);
		atom_align(image, ATOM_START, ATOM_START);
	} else if (item->glyph && *item->glyph) {
		atom_widget *glyph = atom_label_add(row, item->glyph);
		atom_style(glyph, "title");
		atom_align(glyph, ATOM_START, ATOM_START);
	}
	atom_widget *text = toast->text = row_add(row, ATOM_VERTICAL);
	atom_expand(text, 1, 0);
	atom_widget *summary = atom_label_add(text, *item->summary ? item->summary : item->app);
	atom_label_wrap_set(summary, true);
	atom_style(summary, "heading");
	if (*item->body) {
		g_autofree char *cut = g_utf8_strlen(item->body, -1) > TOAST_BODY_CHARS ?
			g_utf8_substring(item->body, 0, TOAST_BODY_CHARS) : NULL;
		g_autofree char *shown = cut ? g_strconcat(cut, "…", NULL) : g_strdup(item->body);
		atom_label_wrap_set(atom_label_add(text, shown), true);
	}
	atom_widget *close = toast->buttons[0] = dock_button_add(row, "\xf3\xb0\x85\x96" /* 󰅖 */,
		on_dismiss, toast);
	atom_style(close, "flat");
	atom_align(close, ATOM_END, ATOM_START);
	atom_tooltip_set(close, "Dismiss");
	if (item->action_count) {
		atom_widget *actions = row_add(card, ATOM_HORIZONTAL);
		for (size_t i = 0; i < item->action_count; i++) {
			atom_widget *button = toast->buttons[i + 1] = dock_button_add(actions,
				item->actions[i].label, on_action, toast);
			atom_data_set(button, GSIZE_TO_POINTER(i));
			atom_expand(button, 1, 0);
		}
	}
	return true;
}

static void on_closed(atom_widget *window, void *data)
{
	(void)window;
	struct toast *toast = data;
	atom_widget *gone = toast->window;
	toast->window = toast->content = NULL;
	atom_del(gone);
}

static bool open_at(struct toast *toast, int height)
{
	toast->window = atom_layer_add("tamlinux-notifications", output, ATOM_LAYER_OVERLAY,
		ATOM_ANCHOR_TOP | ATOM_ANCHOR_RIGHT, TOAST_WIDTH, height);
	toast->content = NULL;
	if (!toast->window)
		return false;
	atom_style(toast->window, "dock-toast");
	if (atom_layer_alpha_enable(toast->window) != 0 ||
	    atom_on(toast->window, ATOM_CLOSE, on_closed, toast) != 0 || !fill(toast)) {
		on_closed(toast->window, toast);
		return false;
	}
	atom_win_button_press_set(toast->window, on_press, toast);
	atom_win_click_set(toast->window, on_click, toast);
	toast->height = height;
	return true;
}

/* The height the content needs, measured in memory at the output's scale. A
 * row measures its children at the row's width, so lay it out first and then
 * hold the text column to the height its real width needs. */
static int natural_height(struct toast *toast, unsigned scale120)
{
	struct toast probe = { .item = toast->item };
	int height = 0;
	probe.window = atom_win_offscreen(TOAST_WIDTH, MEASURE_HEIGHT, scale120);
	if (probe.window) {
		atom_style(probe.window, "dock-toast");
		if (fill(&probe) && atom_win_render(probe.window)) {
			int text = atom_widget_content_height(probe.text, atom_geometry(probe.text).w);
			atom_min_size(probe.text, 0, (int)(((int64_t)text * 120 + scale120 - 1) / scale120));
			height = atom_widget_content_height(probe.window,
				atom_widget_px(probe.window, TOAST_WIDTH));
		}
		atom_del(probe.window);
	}
	return (int)(((int64_t)height * 120 + scale120 - 1) / scale120);
}

static unsigned pick_output(bool choose)
{
	struct atom_output_info outputs[OUTPUT_LIMIT];
	size_t count = MIN(atom_outputs(outputs, OUTPUT_LIMIT), (size_t)OUTPUT_LIMIT);
	size_t at = 0;
	if (choose) {
		char name[64] = "";
		dock_compositor_focused_output(name);
		while (at < count && strcmp(outputs[at].name, name))
			at++;
	} else {
		while (at < count && outputs[at].id != output)
			at++;
	}
	if (at == count)
		at = 0;
	output = count ? outputs[at].id : 0;
	return count ? (unsigned)MAX(1, outputs[at].scale) * 120 : 0;
}

static void open_toast(struct toast *toast)
{
	bool first = true;
	for (size_t i = 0; i < notify_count(); i++) {
		struct toast *other = notify_at(i)->view;
		first &= !other || !other->window;
	}
	unsigned scale120 = pick_output(first);
	if (!scale120)
		return;
	/* A fractional output rounds text differently: keep the larger size. */
	int height = MAX(natural_height(toast, scale120), natural_height(toast, 120));
	if (height > 0)
		open_at(toast, height);
}

static void show(struct notify_item *item)
{
	struct toast *toast = item->view;
	if (!toast)
		toast = item->view = g_new0(struct toast, 1);
	toast->item = item;
	if (toast->window)
		on_closed(toast->window, toast);
	open_toast(toast);
	layout();
}

static void hide(struct notify_item *item)
{
	struct toast *toast = item->view;
	if (toast && toast->window)
		on_closed(toast->window, toast);
	g_free(toast);
	item->view = NULL;
	layout();
}

void notify_toasts_sync(void)
{
	bool opened = false;
	for (size_t i = 0; i < notify_count(); i++) {
		struct toast *toast = notify_at(i)->view;
		if (toast && !toast->window) {
			open_toast(toast);
			opened = true;
		}
	}
	if (opened)
		layout();
}

const struct notify_view notify_toasts = { show, hide };
