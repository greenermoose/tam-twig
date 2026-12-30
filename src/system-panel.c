/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Settings panel opened by the gear: a full-width Find input across the
 * top, a Go-style left rail with hover-to-preview (including the diagonal aim
 * guard), live sub-panels on the right, three logical groups (This Computer,
 * Connectivity & Hardware, Backdrop & Bar), and the indicators strip pinned at
 * the bottom of the left rail. */
#include "system-panel.h"

#include "applet.h"
#include "audio-widget.h"
#include "bluetooth-widget.h"
#include "display-widget.h"
#include "dock-util.h"
#include "keyboard-widget.h"
#include "network-widget.h"
#include "notify-server.h"
#include "power-widget.h"
#include "tray-widget.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TEXT = 192 };
#define RAIL_UNSET SIZE_MAX

enum rail_kind {
	RAIL_DIVIDER,
	RAIL_ITEM,
	RAIL_EXTRA,
};

struct rail_row {
	enum rail_kind kind;
	enum system_item item;
	char *name;
	char *glyph;
	char *detail;
	char *action_label;
	atom_cb cb;
	void *data;
};

/* The open page. All widgets go when root does. */
static struct {
	atom_widget *root, *search, *rail_scroller, *rail, *right_host, *right_content;
	atom_widget *close_btn;
	atom_widget *footer;
	GPtrArray *all_rows; /* owns struct rail_row */
	GPtrArray *rows;     /* visible subset of all_rows (non-owning) */
	char *query;         /* case-folded, stripped Find query */
	size_t selected, hover, from;
	bool on_rail, pointed, sync_search;
	int x, y, from_x, from_y;
	system_fill_cb fill;
	system_pick_cb pick;
	void *data;
} ui = {
	.selected = RAIL_UNSET,
	.hover = RAIL_UNSET,
	.from = RAIL_UNSET,
};

static const struct {
	const char *name;
	int applet; /* or -1 */
	const char *glyph; /* or NULL when it follows the state */
	const char *keywords;
} items[SYSTEM_ITEMS] = {
	[SYSTEM_ABOUT] = {
		"About this computer", -1, "\xee\xa9\xb4", /*  */
		"about computer host hostname hardware os kernel version specs"
	},
	[SYSTEM_SYSINFO] = {
		"System information", APPLET_SYSINFO, "\xf3\xb0\x8d\x9b",
		"cpu memory ram disk storage gpu temperature sensors load uptime power profile btop hardware"
	},
	[SYSTEM_NETWORK] = {
		"Network", -1, NULL,
		"wifi wi-fi ethernet ip dns gateway ping internet connection"
	},
	[SYSTEM_BLUETOOTH] = {
		"Bluetooth", -1, NULL,
		"wireless headphones audio pairing devices"
	},
	[SYSTEM_SOUND] = {
		"Sound", -1, NULL,
		"audio volume mute speaker microphone output input"
	},
	[SYSTEM_DISPLAY] = {
		"Display", -1, NULL,
		"monitor screen brightness night light arrange resolution scale backdrop wallpaper"
	},
	[SYSTEM_POWER] = {
		"Battery", -1, NULL,
		"power charge ac adapter energy"
	},
	[SYSTEM_KEYBOARD] = {
		"Keyboard", -1, "\xf3\xb0\x8c\x8c", /* 󰌌 */
		"layout shortcuts keys keybindings caps num lock"
	},
	[SYSTEM_NOTIFY] = {
		"Notifications", -1, NULL,
		"alerts do not disturb dnd silence unread"
	},
	[SYSTEM_TRAY] = {
		"Tray icons", -1, "\xf3\xb0\x80\xbb", /* 󰀻 */
		"status icons bar background apps"
	},
	[SYSTEM_WEATHER] = {
		"Weather", APPLET_WEATHER, "\xf3\xb0\x96\x95", /* 󰖕 */
		"forecast temperature rain wind bar"
	},
	[SYSTEM_TIDES] = {
		"Tides", APPLET_TIDES, "\xf3\xb0\x9e\x8d", /* 󰞍 */
		"tide high low water bar"
	},
	[SYSTEM_AGENTS] = {
		"Agents", APPLET_AGENTS, "\xf3\xb1\x9a\xa3",
		"ai sessions coding bar"
	},
};

const char *system_item_name(enum system_item item) { return items[item].name; }

int system_item_applet(enum system_item item) { return items[item].applet; }

const char *system_item_glyph(enum system_item item)
{
	switch (item) {
	case SYSTEM_NETWORK: return network_label();
	case SYSTEM_BLUETOOTH: return bluetooth_label();
	case SYSTEM_SOUND: return audio_label();
	case SYSTEM_DISPLAY: return display_label();
	case SYSTEM_NOTIFY:
		return notify_silenced() ? "\xf3\xb0\x82\x9b" : "\xf3\xb0\x82\x9a"; /* 󰂛 󰂚 */
	case SYSTEM_POWER: return power_label();
	default: return items[item].glyph;
	}
}

bool system_item_exists(enum system_item item)
{
	switch (item) {
	case SYSTEM_BLUETOOTH: return bluetooth_visible();
	case SYSTEM_TRAY: return tray_visible();
	case SYSTEM_POWER: return power_visible();
	case SYSTEM_ABOUT: return true;
	default: return items[item].applet < 0 || applets_installed();
	}
}

/* The first line of a tooltip, or the line that starts with prefix. */
static bool tooltip_line(const char *tooltip, const char *prefix, char *text, size_t size)
{
	for (const char *line = tooltip; line && *line; ) {
		const size_t length = strcspn(line, "\n");
		if (!prefix || g_str_has_prefix(line, prefix)) {
			snprintf(text, size, "%.*s", (int)length, line);
			return true;
		}
		line += length;
		line += *line == '\n';
	}
	if (size)
		*text = '\0';
	return false;
}

static void bluetooth_state(char *text, size_t size)
{
	char line[TEXT], device[TEXT] = "";
	tooltip_line(bluetooth_tooltip(), NULL, line, sizeof(line));
	const char *next = strchr(bluetooth_tooltip(), '\n');
	const bool on = !strcmp(line, "Bluetooth on");
	if (on && next && next[1] != '\n')
		tooltip_line(next + 1, NULL, device, sizeof(device));
	g_strlcpy(text, *device ? device : on ? "On, nothing connected" :
		!strcmp(line, "Bluetooth off") ? "Off" : line, size);
}

static void display_state(char *text, size_t size)
{
	char night[TEXT];
	tooltip_line(display_tooltip(), "Brightness", text, size);
	if (g_str_has_suffix(text, "unsupported"))
		*text = '\0';
	tooltip_line(display_tooltip(), "Night light", night, sizeof(night));
	night[strcspn(night, "\xc2")] = '\0'; /* up to the middle dot */
	g_strchomp(night);
	if (*text && *night) {
		*night = (char)g_ascii_tolower(*night);
		g_strlcat(text, ", ", size);
	}
	g_strlcat(text, night, size);
}

void system_item_state(enum system_item item, char *text, size_t size)
{
	char line[TEXT];
	*text = '\0';
	switch (item) {
	case SYSTEM_NETWORK:
		tooltip_line(network_tooltip(), NULL, text, size);
		break;
	case SYSTEM_BLUETOOTH:
		bluetooth_state(text, size);
		break;
	case SYSTEM_SOUND:
		if (tooltip_line(audio_tooltip(), "Output: ", line, sizeof(line)))
			g_strlcpy(text, line + strlen("Output: "), size);
		break;
	case SYSTEM_KEYBOARD:
		g_strlcpy(text, "Layout and shortcuts", size);
		break;
	case SYSTEM_DISPLAY:
		display_state(text, size);
		break;
	case SYSTEM_POWER:
		tooltip_line(power_tooltip(), NULL, text, size);
		break;
	case SYSTEM_NOTIFY:
		if (notify_unseen())
			snprintf(text, size, "%zu unread", notify_unseen());
		else
			g_strlcpy(text, notify_silenced() ? "Silenced" : "Nothing unread", size);
		break;
	case SYSTEM_WEATHER: case SYSTEM_TIDES: case SYSTEM_AGENTS: case SYSTEM_SYSINFO:
		g_strlcpy(text, applet_words(items[item].applet), size);
		break;
	case SYSTEM_ABOUT:
		g_strlcpy(text, "This computer", size);
		break;
	default:
		break;
	}
}

/* --------------------------------------------------------------- rail rows */

static void rail_row_free(void *data)
{
	struct rail_row *row = data;
	g_free(row->name);
	g_free(row->glyph);
	g_free(row->detail);
	g_free(row->action_label);
	g_free(row);
}

static struct rail_row *row_at(size_t i)
{
	return ui.rows && i < ui.rows->len ? g_ptr_array_index(ui.rows, i) : NULL;
}

static bool row_pickable(const struct rail_row *row)
{
	return row && row->kind != RAIL_DIVIDER;
}

static int row_height(const struct rail_row *row)
{
	return row && row->kind == RAIL_DIVIDER ? SYSTEM_DIVIDER_H : SYSTEM_ROW_H;
}

static int row_y(size_t index)
{
	int y = 0;
	for (size_t i = 0; ui.rows && i < index && i < ui.rows->len; i++)
		y += row_height(row_at(i));
	return y;
}

static size_t row_for_item(enum system_item item)
{
	for (size_t i = 0; ui.rows && i < ui.rows->len; i++) {
		struct rail_row *row = row_at(i);
		if (row->kind == RAIL_ITEM && row->item == item)
			return i;
	}
	return RAIL_UNSET;
}

static size_t first_pickable_row(void)
{
	for (size_t i = 0; ui.rows && i < ui.rows->len; i++)
		if (row_pickable(row_at(i)))
			return i;
	return RAIL_UNSET;
}

static void add_divider(void)
{
	struct rail_row *row = g_new0(struct rail_row, 1);
	row->kind = RAIL_DIVIDER;
	g_ptr_array_add(ui.all_rows, row);
}

static void add_item_row(enum system_item item)
{
	struct rail_row *row = g_new0(struct rail_row, 1);
	row->kind = RAIL_ITEM;
	row->item = item;
	row->name = g_strdup(items[item].name);
	g_ptr_array_add(ui.all_rows, row);
}

static void add_extra_row(const struct system_extra *extra)
{
	struct rail_row *row = g_new0(struct rail_row, 1);
	row->kind = RAIL_EXTRA;
	row->name = g_strdup(extra->name);
	row->glyph = g_strdup(extra->glyph ? extra->glyph : "");
	row->detail = g_strdup(extra->detail ? extra->detail : "");
	row->action_label = g_strdup(extra->action_label ? extra->action_label : "");
	row->cb = extra->cb;
	row->data = extra->data;
	g_ptr_array_add(ui.all_rows, row);
}

static bool row_matches(const struct rail_row *row, const char *query)
{
	if (!query || !*query)
		return true;
	if (!row_pickable(row))
		return false;
	GString *hay = g_string_new(NULL);
	if (row->name && *row->name) {
		g_autofree char *low = g_utf8_casefold(row->name, -1);
		g_string_append(hay, low);
	}
	if (row->kind == RAIL_ITEM && items[row->item].keywords) {
		g_string_append_c(hay, ' ');
		g_string_append(hay, items[row->item].keywords);
	} else if (row->kind == RAIL_EXTRA && row->detail && *row->detail) {
		g_autofree char *low = g_utf8_casefold(row->detail, -1);
		g_string_append_c(hay, ' ');
		g_string_append(hay, low);
	}
	g_auto(GStrv) tokens = g_strsplit(query, " ", -1);
	bool matched = true;
	for (size_t i = 0; tokens[i]; i++) {
		if (!*tokens[i])
			continue;
		if (!strstr(hay->str, tokens[i])) {
			matched = false;
			break;
		}
	}
	g_string_free(hay, true);
	return matched;
}

static void show_row(size_t index, bool reveal);

static void show_empty_right(void)
{
	ui.selected = RAIL_UNSET;
	atom_del(ui.right_content);
	ui.right_content = NULL;
	if (!ui.right_host)
		return;
	atom_widget *box = atom_box_add(ui.right_host, ATOM_VERTICAL);
	if (!box)
		return;
	atom_box_padding_set(box, 12);
	atom_expand(box, 1, 1);
	atom_widget *msg = atom_label_add(box, "No matching settings.");
	if (msg)
		atom_style(msg, "muted");
	ui.right_content = box;
}

static void rebuild_visible_rows(struct rail_row *keep_row)
{
	if (!ui.rows || !ui.all_rows)
		return;
	g_ptr_array_set_size(ui.rows, 0);
	const char *q = ui.query ? ui.query : "";
	struct rail_row *pending_div = NULL;
	bool seen_item = false;
	for (size_t i = 0; i < ui.all_rows->len; i++) {
		struct rail_row *row = g_ptr_array_index(ui.all_rows, i);
		if (row->kind == RAIL_DIVIDER) {
			if (seen_item)
				pending_div = row;
			continue;
		}
		if (!row_matches(row, q))
			continue;
		if (pending_div) {
			g_ptr_array_add(ui.rows, pending_div);
			pending_div = NULL;
		}
		g_ptr_array_add(ui.rows, row);
		seen_item = true;
	}

	int rail_h = 0;
	for (size_t i = 0; i < ui.rows->len; i++)
		rail_h += row_height(row_at(i));
	if (rail_h == 0)
		rail_h = SYSTEM_ROW_H;
	if (ui.rail)
		atom_min_size(ui.rail, SYSTEM_RAIL_W, rail_h);

	ui.hover = RAIL_UNSET;
	ui.from = RAIL_UNSET;

	size_t next = RAIL_UNSET;
	if (keep_row) {
		for (size_t i = 0; i < ui.rows->len; i++) {
			if (row_at(i) == keep_row) {
				next = i;
				break;
			}
		}
	}
	if (next == RAIL_UNSET)
		next = first_pickable_row();

	ui.selected = RAIL_UNSET;
	if (next != RAIL_UNSET)
		show_row(next, true);
	else
		show_empty_right();
	if (ui.rail)
		atom_canvas_redraw(ui.rail);
}

/* ----------------------------------------------------------------- drawing */

static atom_color mix_color(atom_color base, atom_color tint, unsigned alpha)
{
	unsigned keep = 255 - alpha;
	uint32_t r = (((tint >> 16) & 255) * alpha + ((base >> 16) & 255) * keep + 127) / 255;
	uint32_t g = (((tint >> 8) & 255) * alpha + ((base >> 8) & 255) * keep + 127) / 255;
	uint32_t b = ((tint & 255) * alpha + (base & 255) * keep + 127) / 255;
	return (base & 0xff000000u) | (r << 16) | (g << 8) | b;
}

static void draw_row_name(struct atom_surface *s, struct atom_font *f, int x, int y,
	int width, const char *text, atom_color ink, atom_color match)
{
	size_t len = strlen(text);
	const char *query = ui.query ? ui.query : "";
	g_autofree char *low = g_ascii_strdown(text, -1);
	const char *at = *query ? strstr(low, query) : NULL;
	if (!at || atom_text_width(f, text, len) > width) {
		atom_text_draw_fit(s, f, x, y, text, len, width, ink);
		return;
	}
	size_t from = (size_t)(at - low), n = strlen(query);
	x = atom_text_draw(s, f, x, y, text, from, ink);
	x = atom_text_draw(s, f, x, y, text + from, n, match);
	atom_text_draw(s, f, x, y, text + from + n, len - from - n, ink);
}

static void draw_rail_row(atom_widget *w, struct atom_surface *s,
	struct atom_rect r, const struct rail_row *row, bool current, bool hover)
{
	int pad = atom_widget_px(w, 12);
	int icon = atom_widget_px(w, 20);
	int middle = r.y + r.h / 2;
	if (row->kind == RAIL_DIVIDER) {
		atom_draw_fill(s, (struct atom_rect){ r.x + pad, middle, r.w - 2 * pad,
			MAX(1, atom_widget_px(w, 1)) }, atom_widget_color(w, "border"));
		return;
	}
	bool selected = current && ui.on_rail;
	if (current && !ui.on_rail)
		atom_draw_rrect(s, r, atom_widget_px(w, 4), atom_widget_color(w, "raised"));
	else if (selected || hover) {
		atom_color fill = selected ?
			mix_color(atom_widget_color(w, "raised"), atom_widget_color(w, "focus"), 56) :
			atom_widget_color(w, "card");
		atom_draw_rrect(s, r, atom_widget_px(w, 4), fill);
		if (selected)
			atom_draw_rrect(s, (struct atom_rect){ r.x, r.y, atom_widget_px(w, 4), r.h },
				atom_widget_px(w, 2), atom_widget_color(w, "focus"));
	}
	struct atom_font *f = atom_widget_font(w, ATOM_FONT_SANS, 14);
	if (!f)
		return;
	const char *glyph = row->kind == RAIL_ITEM ? system_item_glyph(row->item) : row->glyph;
	int x = r.x + pad;
	if (glyph && *glyph) {
		int logical = icon * 1200 / MAX(1, atom_widget_px(w, 1200));
		struct atom_font *gf = atom_widget_font(w, ATOM_FONT_SANS, logical * 8 / 10);
		if (gf) {
			int gw = atom_text_width(gf, glyph, strlen(glyph));
			atom_text_draw(s, gf, x + (icon - gw) / 2,
				middle - gf->line_h / 2 + gf->ascent, glyph, strlen(glyph),
				atom_widget_color(w, "primary"));
		}
		x += icon + atom_widget_px(w, 10);
	}
	int end = r.x + r.w - pad;
	draw_row_name(s, f, x, middle - f->line_h / 2 + f->ascent,
		MAX(0, end - x), row->name, atom_widget_color(w, "fg"),
		atom_widget_color(w, "accent"));
}

static void rail_draw(atom_widget *w, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	(void)data;
	if (!ui.rows || ui.rows->len == 0) {
		struct atom_font *f = atom_widget_font(w, ATOM_FONT_SANS, 13);
		if (f) {
			int pad = atom_widget_px(w, 12);
			int row_h = atom_widget_px(w, SYSTEM_ROW_H);
			const char *msg = "No matches";
			atom_text_draw_fit(s, f, area.x + pad,
				area.y + row_h / 2 - f->line_h / 2 + f->ascent,
				msg, strlen(msg), MAX(0, area.w - 2 * pad),
				atom_widget_color(w, "muted"));
		}
		return;
	}
	int y = 0;
	for (size_t i = 0; i < ui.rows->len; i++) {
		struct rail_row *row = row_at(i);
		int next = y + row_height(row);
		struct atom_rect r = { area.x, area.y + atom_widget_px(w, y), area.w,
			atom_widget_px(w, next) - atom_widget_px(w, y) };
		if (!atom_rect_empty(atom_rect_intersect(r, s->clip)))
			draw_rail_row(w, s, r, row, i == ui.selected, i == ui.hover);
		y = next;
	}
}

/* ----------------------------------------------------------- right panel */

static void show_extra_summary(atom_widget *col, const struct rail_row *row)
{
	char title[TEXT];
	if (row->glyph && *row->glyph)
		snprintf(title, sizeof(title), "%s  %s", row->glyph, row->name);
	else
		g_strlcpy(title, row->name, sizeof(title));
	atom_style(atom_label_add(col, title), "title");
	if (row->detail && *row->detail) {
		atom_widget *detail = atom_label_add(col, row->detail);
		atom_label_wrap_set(detail, true);
		atom_style(detail, "small");
	}
	char btn[TEXT];
	if (row->action_label && *row->action_label)
		g_strlcpy(btn, row->action_label, sizeof(btn));
	else
		snprintf(btn, sizeof(btn), "Open %s", row->name);
	if (row->cb)
		dock_button_add(col, btn, row->cb, row->data);
}

static void show_row(size_t index, bool reveal)
{
	struct rail_row *row = row_at(index);
	if (!ui.right_host || !row_pickable(row))
		return;
	if (ui.selected == index && ui.right_content)
		return;
	ui.selected = index;
	atom_del(ui.right_content);
	ui.right_content = NULL;

	if (row->kind == RAIL_ITEM && row->item == SYSTEM_ABOUT) {
		atom_widget *host = atom_box_add(ui.right_host, ATOM_VERTICAL);
		if (!host)
			return;
		atom_box_padding_set(host, 0);
		atom_box_spacing_set(host, 0);
		atom_expand(host, 1, 1);
		ui.right_content = host;
		if (ui.fill)
			ui.fill(host, row->item, ui.data);
	} else {
		atom_widget *scroller = atom_scroller_add(ui.right_host);
		atom_widget *col = scroller ? atom_box_add(scroller, ATOM_VERTICAL) : NULL;
		if (!col) {
			atom_del(scroller);
			return;
		}
		atom_expand(scroller, 1, 1);
		atom_scroller_keyboard_set(scroller, true);
		atom_box_padding_set(col, 4);
		atom_box_spacing_set(col, 6);
		ui.right_content = scroller;
		if (row->kind == RAIL_ITEM) {
			if (ui.fill)
				ui.fill(col, row->item, ui.data);
		} else {
			show_extra_summary(col, row);
		}
	}
	if (reveal && ui.rail_scroller)
		atom_scroller_region_show(ui.rail_scroller, 0, row_y(index), 1, SYSTEM_ROW_H);
	atom_canvas_redraw(ui.rail);
}

/* ----------------------------------------------------- pointer & keyboard */

static size_t rail_hit(atom_widget *w, const struct atom_canvas_input *in)
{
	struct atom_rect area = atom_geometry(w);
	if (in->x < 0 || in->y < 0 || in->x >= area.w || in->y >= area.h)
		return RAIL_UNSET;
	int y = 0;
	for (size_t i = 0; ui.rows && i < ui.rows->len; i++) {
		struct rail_row *row = row_at(i);
		y += row_height(row);
		if (in->y < atom_widget_px(w, y))
			return row_pickable(row) ? i : RAIL_UNSET;
	}
	return RAIL_UNSET;
}

static void activate_row(size_t index)
{
	struct rail_row *row = row_at(index);
	if (!row_pickable(row))
		return;
	if (row->kind == RAIL_ITEM && system_item_applet(row->item) >= 0) {
		if (ui.pick)
			ui.pick(row->item, ui.data);
	} else if (row->kind == RAIL_EXTRA && row->cb) {
		row->cb(ui.root, row->data);
	} else {
		show_row(index, true);
		ui.on_rail = false;
		atom_canvas_redraw(ui.rail);
		if (ui.right_content)
			atom_focus(ui.right_content);
	}
}

static void point_rail(const struct atom_canvas_input *in, size_t at)
{
	if (in->type != ATOM_CANVAS_MOTION) {
		ui.pointed = false;
		ui.from = RAIL_UNSET;
		return;
	}
	bool moved = ui.pointed && (in->x != ui.x || in->y != ui.y);
	bool back = ui.pointed && in->x < ui.x;
	ui.pointed = true;
	ui.x = in->x;
	ui.y = in->y;
	if (at == RAIL_UNSET)
		return;
	if (at != ui.selected) {
		if (!moved || (ui.from == ui.selected &&
		    dock_heading_right(ui.from_x, ui.from_y, in->x, in->y, back)))
			return;
		ui.on_rail = false;
		show_row(at, false);
	}
	ui.from = at;
	ui.from_x = in->x;
	ui.from_y = in->y;
}

static bool rail_input(atom_widget *w, const struct atom_canvas_input *in, void *data)
{
	(void)data;
	static size_t pressed_at = RAIL_UNSET;
	switch (in->type) {
	case ATOM_CANVAS_MOTION:
	case ATOM_CANVAS_LEAVE: {
		size_t at = in->type == ATOM_CANVAS_MOTION ? rail_hit(w, in) : RAIL_UNSET;
		point_rail(in, at);
		if (at != ui.hover) {
			ui.hover = at;
			atom_canvas_cursor_set(w, at == RAIL_UNSET ? ATOM_CANVAS_CURSOR_DEFAULT :
				ATOM_CANVAS_CURSOR_POINTER);
			atom_canvas_redraw(w);
		}
		return true;
	}
	case ATOM_CANVAS_PRESS:
		pressed_at = in->button == ATOM_POINTER_LEFT ? rail_hit(w, in) : RAIL_UNSET;
		return true;
	case ATOM_CANVAS_RELEASE: {
		size_t at = rail_hit(w, in);
		bool click = at == pressed_at && at != RAIL_UNSET && in->inside;
		pressed_at = RAIL_UNSET;
		if (!click)
			return true;
		struct rail_row *row = row_at(at);
		if ((row->kind == RAIL_ITEM && system_item_applet(row->item) >= 0) ||
		    (row->kind == RAIL_EXTRA && row->cb)) {
			activate_row(at);
		} else {
			ui.on_rail = true;
			show_row(at, true);
			atom_canvas_redraw(ui.rail);
		}
		return true;
	}
	default:
		return false;
	}
}

static void step_rail(int by)
{
	if (!ui.rows || !ui.rows->len)
		return;
	size_t at = ui.selected == RAIL_UNSET ? 0 : ui.selected;
	for (;;) {
		if ((by < 0 && at == 0) || (by > 0 && at + 1 >= ui.rows->len))
			return;
		at += (size_t)by;
		if (row_pickable(row_at(at))) {
			show_row(at, true);
			return;
		}
	}
}

static void apply_filter_text(const char *text)
{
	g_autofree char *folded = g_utf8_casefold(text ? text : "", -1);
	g_strstrip(folded);
	if (g_strcmp0(ui.query ? ui.query : "", folded) == 0)
		return;
	g_free(ui.query);
	ui.query = g_steal_pointer(&folded);
	struct rail_row *current = row_at(ui.selected);
	rebuild_visible_rows(current);
}

static void search_changed_cb(atom_widget *entry, void *data)
{
	(void)data;
	if (!ui.root || ui.sync_search)
		return;
	ui.on_rail = true;
	apply_filter_text(atom_entry_text_get(entry));
}

bool system_panel_key(uint32_t code, unsigned mods, bool pressed)
{
	if (!ui.root || !pressed)
		return false;
	bool in_search = ui.search && atom_focused(ui.search);

	/* Ctrl+F anywhere focuses the Find input. */
	if (code == ATOM_KEY_F && mods == ATOM_MOD_CTRL && ui.search) {
		ui.on_rail = true;
		atom_focus(ui.search);
		atom_canvas_redraw(ui.rail);
		return true;
	}
	/* '/' on the rail focuses Find. */
	if (code == ATOM_KEY_SLASH && mods == 0 && ui.on_rail && !in_search && ui.search) {
		atom_focus(ui.search);
		return true;
	}
	/* Esc clears an active Find query before closing the panel. */
	if (code == ATOM_KEY_ESC && mods == 0 && ui.query && *ui.query) {
		system_panel_filter("");
		return true;
	}

	if (code == ATOM_KEY_TAB && (mods & ~(unsigned)ATOM_MOD_SHIFT) == 0) {
		bool back = (mods & ATOM_MOD_SHIFT) != 0;
		if (back && !ui.on_rail) {
			if (!ui.close_btn || atom_focused(ui.close_btn)) {
				ui.on_rail = true;
				if (ui.search)
					atom_focus(ui.search);
				atom_canvas_redraw(ui.rail);
				return true;
			}
			return false;
		}
		if (!back && (ui.on_rail || in_search)) {
			ui.on_rail = false;
			atom_canvas_redraw(ui.rail);
			if (ui.right_content)
				atom_focus(ui.right_content);
			if (ui.close_btn && (!ui.right_content || !atom_focused(ui.right_content)))
				atom_focus(ui.close_btn);
			return true;
		}
		return false;
	}

	if ((!ui.on_rail && !in_search) || mods)
		return false;
	switch (code) {
	case ATOM_KEY_UP:
		ui.on_rail = true;
		step_rail(-1);
		return true;
	case ATOM_KEY_DOWN:
		ui.on_rail = true;
		step_rail(1);
		return true;
	case ATOM_KEY_RIGHT:
		if (in_search && ui.query && *ui.query)
			return false;
		ui.on_rail = false;
		atom_canvas_redraw(ui.rail);
		if (ui.right_content)
			atom_focus(ui.right_content);
		return true;
	case ATOM_KEY_ENTER:
	case ATOM_KEY_KPENTER:
		activate_row(ui.selected);
		return true;
	default:
		return false;
	}
}

/* ----------------------------------------------------------- public API */

atom_widget *system_panel_footer(void)
{
	return ui.root && ui.on_rail ? ui.footer : NULL;
}

void system_panel_leave_rail(void)
{
	if (!ui.root)
		return;
	ui.on_rail = false;
	atom_canvas_redraw(ui.rail);
}

static void page_gone(atom_widget *root, void *data)
{
	(void)data;
	if (ui.root != root)
		return;
	g_ptr_array_free(ui.rows, true);
	g_ptr_array_free(ui.all_rows, true);
	g_free(ui.query);
	memset(&ui, 0, sizeof(ui));
	ui.selected = ui.hover = ui.from = RAIL_UNSET;
}

bool system_panel(atom_widget *page, int width, int height,
	const bool extra[SYSTEM_ITEMS], const struct system_extra *displaced,
	size_t displaced_count, enum system_item from, system_fill_cb fill,
	system_pick_cb pick, atom_widget *close_btn,
	atom_widget **footer_out, void *data)
{
	atom_widget *root = atom_box_add(page, ATOM_VERTICAL);
	if (!root || atom_on(root, ATOM_DESTROY, page_gone, NULL) != 0)
		return false;
	atom_box_padding_set(root, 0);
	atom_box_spacing_set(root, 6);
	atom_expand(root, 1, 1);
	atom_min_size(root, MAX(0, width - 16), MAX(0, height - 48));

	memset(&ui, 0, sizeof(ui));
	ui.selected = ui.hover = ui.from = RAIL_UNSET;
	ui.on_rail = true;
	ui.root = root;
	ui.close_btn = close_btn;
	ui.all_rows = g_ptr_array_new_with_free_func(rail_row_free);
	ui.rows = g_ptr_array_new();
	ui.fill = fill;
	ui.pick = pick;
	ui.data = data;

	/* Full-width Find input across the top below the title (like the Go menu). */
	ui.search = atom_entry_add(root);
	if (!ui.search)
		return false;
	atom_style(ui.search, "search");
	atom_entry_placeholder_set(ui.search, "Find a setting...");
	atom_on(ui.search, ATOM_CHANGED, search_changed_cb, NULL);

	/* Group 1: This Computer */
	for (size_t i = 0; i < SYSTEM_COMPUTER_END; i++)
		if (system_item_exists(i))
			add_item_row(i);
	add_divider();
	/* Group 2: Connectivity & Hardware */
	for (size_t i = SYSTEM_COMPUTER_END; i < SYSTEM_HARDWARE_END; i++)
		if (system_item_exists(i))
			add_item_row(i);
	add_divider();
	/* Group 3: Backdrop & Bar */
	for (size_t i = SYSTEM_HARDWARE_END; i < SYSTEM_ITEMS; i++) {
		if (!system_item_exists(i) || (i >= SYSTEM_WEATHER && !extra[i]))
			continue;
		add_item_row(i);
	}
	for (size_t i = 0; i < displaced_count; i++)
		add_extra_row(&displaced[i]);

	atom_widget *beside = atom_box_add(root, ATOM_HORIZONTAL);
	if (!beside)
		return false;
	atom_box_padding_set(beside, 0);
	atom_box_spacing_set(beside, 8);
	atom_expand(beside, 1, 1);

	atom_widget *rail_col = atom_box_add(beside, ATOM_VERTICAL);
	if (!rail_col)
		return false;
	atom_box_padding_set(rail_col, 0);
	atom_box_spacing_set(rail_col, 4);
	atom_min_size(rail_col, SYSTEM_RAIL_W, 0);

	ui.rail_scroller = atom_scroller_add(rail_col);
	if (!ui.rail_scroller)
		return false;
	atom_expand(ui.rail_scroller, 0, 1);
	atom_min_size(ui.rail_scroller, SYSTEM_RAIL_W, 0);

	ui.rail = atom_canvas_add(ui.rail_scroller, rail_draw, NULL);
	if (!ui.rail)
		return false;
	atom_expand(ui.rail, 1, 0);
	atom_align(ui.rail, ATOM_FILL, ATOM_START);
	atom_canvas_input_set(ui.rail, rail_input, NULL);
	atom_canvas_cursor_set(ui.rail, ATOM_CANVAS_CURSOR_DEFAULT);

	if (footer_out) {
		atom_separator_add(rail_col);
		atom_widget *footer = atom_box_add(rail_col, ATOM_HORIZONTAL);
		if (footer) {
			atom_style(footer, "card");
			atom_box_padding_set(footer, 2);
			atom_box_spacing_set(footer, 2);
			atom_align(footer, ATOM_CENTER, ATOM_END);
		}
		*footer_out = ui.footer = footer;
	}

	atom_separator_add(beside);
	ui.right_host = atom_box_add(beside, ATOM_VERTICAL);
	if (!ui.right_host)
		return false;
	atom_box_padding_set(ui.right_host, 0);
	atom_box_spacing_set(ui.right_host, 0);
	atom_expand(ui.right_host, 1, 1);

	/* Populate visible rows and show the initial item (About this computer by default). */
	struct rail_row *target = NULL;
	for (size_t i = 0; i < ui.all_rows->len; i++) {
		struct rail_row *row = g_ptr_array_index(ui.all_rows, i);
		if (row->kind == RAIL_ITEM && row->item == from) {
			target = row;
			break;
		}
	}
	rebuild_visible_rows(target);
	atom_focus(ui.search);
	return true;
}

bool system_panel_open(void) { return ui.root != NULL; }

bool system_panel_select(enum system_item item)
{
	if (!ui.root)
		return false;
	size_t index = row_for_item(item);
	if (index == RAIL_UNSET)
		return false;
	show_row(index, true);
	return true;
}

void system_panel_filter(const char *query)
{
	if (!ui.root)
		return;
	const char *text = query ? query : "";
	if (ui.search) {
		ui.sync_search = true;
		atom_entry_text_set(ui.search, text);
		ui.sync_search = false;
	}
	apply_filter_text(text);
}

void system_panel_changed(void)
{
	if (ui.rail)
		atom_canvas_redraw(ui.rail);
}

bool system_panel_lists(const char *name)
{
	if (!ui.root || !ui.rows || !name)
		return false;
	for (size_t i = 0; i < ui.rows->len; i++) {
		struct rail_row *row = row_at(i);
		if (row_pickable(row) && row->name && strcmp(row->name, name) == 0)
			return true;
	}
	return false;
}

void system_panel_report(GString *out)
{
	bool first = true;
	for (size_t i = 0; ui.root && ui.rows && i < ui.rows->len; i++) {
		struct rail_row *row = row_at(i);
		if (!row_pickable(row) || !row->name)
			continue;
		g_string_append_printf(out, "%s%s", first ? "" : ", ", row->name);
		first = false;
	}
}
