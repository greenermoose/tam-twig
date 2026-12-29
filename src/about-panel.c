/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Shared two-column About panel rendering for both the Go menu and the
 * Settings and controls menu. */
#include "about-panel.h"

#include "menu-model.h"
#include "menu-runtime.h"

#include <glib.h>
#include <stdio.h>
#include <string.h>

static struct {
	atom_widget *scroller, *canvas;
} panel;

static bool fact_has_key(tam_jtree *fact)
{
	return *menu_string(fact, "key") != '\0';
}

static bool fact_is_heading(tam_jtree *fact)
{
	tam_jtree *h = menu_member(fact, "heading");
	return h && tam_jtree_get_boolean(h);
}

static bool fact_is_continuation(tam_jtree *fact)
{
	tam_jtree *c = menu_member(fact, "continuation");
	return c && tam_jtree_get_boolean(c);
}

static const char *fact_value(tam_jtree *fact)
{
	const char *value = menu_string(fact, "value");
	return *value ? value : menu_string(fact, "label");
}

int about_key_column_width(atom_widget *w, tam_jtree *facts, struct atom_font *font,
	int max_width)
{
	if (!facts || !font)
		return 0;
	int widest = 0;
	char buf[64];
	size_t n = tam_jtree_array_length(facts);
	for (size_t i = 0; i < n; i++) {
		tam_jtree *fact = tam_jtree_array_get_idx(facts, i);
		if (fact_is_heading(fact) || !fact_has_key(fact))
			continue;
		int len = snprintf(buf, sizeof(buf), "%s:", menu_string(fact, "key"));
		if (len <= 0)
			continue;
		if ((size_t)len >= sizeof(buf))
			len = (int)sizeof(buf) - 1;
		int width = atom_text_width(font, buf, (size_t)len);
		if (width > widest)
			widest = width;
	}
	int cap = max_width > 0 ? max_width * 2 / 5 : atom_widget_px(w, 160);
	return MIN(widest, cap);
}

void about_draw_fact(atom_widget *w, struct atom_surface *s, struct atom_rect r,
	const char *key, const char *value, const char *glyph, bool continuation,
	int key_col_w)
{
	struct atom_font *f = atom_widget_font(w, ATOM_FONT_SANS, 14);
	if (!f)
		return;
	int pad = atom_widget_px(w, 12);
	int icon = atom_widget_px(w, 20);
	int icon_gap = atom_widget_px(w, 8);
	int col_gap = atom_widget_px(w, 8);
	int middle = r.y + r.h / 2;
	int baseline = middle - f->line_h / 2 + f->ascent;
	atom_color fg = atom_widget_color(w, "fg");
	atom_color muted = atom_widget_color(w, "muted");
	atom_color primary = atom_widget_color(w, "primary");
	const char *text = value ? value : "";
	bool has_key = key && *key;
	bool has_glyph = glyph && *glyph;

	if (!has_key && !has_glyph && !continuation) {
		atom_text_draw_fit(s, f, r.x + pad, baseline, text, strlen(text),
			MAX(0, r.w - 2 * pad), fg);
		return;
	}

	if (has_glyph) {
		int logical = icon * 1200 / MAX(1, atom_widget_px(w, 1200));
		struct atom_font *gf = atom_widget_font(w, ATOM_FONT_SANS, logical * 8 / 10);
		if (gf) {
			int gw = atom_text_width(gf, glyph, strlen(glyph));
			atom_text_draw(s, gf, r.x + pad + (icon - gw) / 2,
				middle - gf->line_h / 2 + gf->ascent, glyph, strlen(glyph), primary);
		}
	}

	int label_start = r.x + pad + icon + icon_gap;
	if (key_col_w > 0) {
		int colon_x = label_start + key_col_w;
		if (has_key) {
			char buf[64];
			int len = snprintf(buf, sizeof(buf), "%s:", key);
			if (len > 0) {
				if ((size_t)len >= sizeof(buf))
					len = (int)sizeof(buf) - 1;
				int kw = atom_text_width(f, buf, (size_t)len);
				int draw_x = MAX(label_start, colon_x - kw);
				atom_text_draw_fit(s, f, draw_x, baseline, buf, (size_t)len,
					MAX(0, colon_x - draw_x), muted);
			}
		}
		int value_x = colon_x + col_gap;
		atom_text_draw_fit(s, f, value_x, baseline, text, strlen(text),
			MAX(0, r.x + r.w - pad - value_x), fg);
	} else {
		atom_text_draw_fit(s, f, label_start, baseline, text, strlen(text),
			MAX(0, r.x + r.w - pad - label_start), fg);
	}
}

static void about_draw_canvas(atom_widget *w, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	(void)data;
	struct atom_font *f = atom_widget_font(w, ATOM_FONT_SANS, 14);
	struct atom_font *bold = atom_widget_font(w, ATOM_FONT_SANS_BOLD, 13);
	if (!f || !bold)
		return;
	int pad = atom_widget_px(w, 12);
	tam_jtree *facts = menu_runtime_provider_rows("about");
	if (!facts) {
		const char *note = "Reading about this computer";
		struct atom_rect r = { area.x, area.y, area.w, atom_widget_px(w, ABOUT_NOTE_H) };
		atom_text_draw_fit(s, f, r.x + pad,
			r.y + r.h - f->line_h + f->ascent - atom_widget_px(w, 3),
			note, strlen(note), MAX(0, r.w - 2 * pad), atom_widget_color(w, "muted"));
		return;
	}
	int key_w = about_key_column_width(w, facts, f, area.w);
	int y = 0;
	size_t n = tam_jtree_array_length(facts);
	for (size_t i = 0; i < n; i++) {
		tam_jtree *fact = tam_jtree_array_get_idx(facts, i);
		bool heading = fact_is_heading(fact);
		int h = heading ? ABOUT_HEADING_H : ABOUT_ROW_H;
		struct atom_rect r = { area.x, area.y + atom_widget_px(w, y), area.w,
			atom_widget_px(w, y + h) - atom_widget_px(w, y) };
		if (!atom_rect_empty(atom_rect_intersect(r, s->clip))) {
			if (heading) {
				const char *title = menu_string(fact, "label");
				atom_text_draw_fit(s, bold, r.x + pad,
					r.y + r.h - bold->line_h + bold->ascent - atom_widget_px(w, 3),
					title, strlen(title), MAX(0, r.w - 2 * pad),
					atom_widget_color(w, "accent"));
			} else {
				about_draw_fact(w, s, r, menu_string(fact, "key"), fact_value(fact),
					menu_string(fact, "glyph"), fact_is_continuation(fact), key_w);
			}
		}
		y += h;
	}
}

static void about_update_height(void)
{
	if (!panel.canvas)
		return;
	tam_jtree *facts = menu_runtime_provider_rows("about");
	int height = ABOUT_NOTE_H;
	if (facts) {
		height = 0;
		size_t n = tam_jtree_array_length(facts);
		for (size_t i = 0; i < n; i++) {
			tam_jtree *fact = tam_jtree_array_get_idx(facts, i);
			height += fact_is_heading(fact) ? ABOUT_HEADING_H : ABOUT_ROW_H;
		}
	}
	atom_min_size(panel.canvas, 0, height);
	atom_canvas_redraw(panel.canvas);
}

static void about_gone(atom_widget *scroller, void *data)
{
	(void)data;
	if (panel.scroller == scroller)
		memset(&panel, 0, sizeof(panel));
}

atom_widget *about_panel_add(atom_widget *parent)
{
	atom_widget *scroller = atom_scroller_add(parent);
	if (!scroller || atom_on(scroller, ATOM_DESTROY, about_gone, NULL) != 0) {
		atom_del(scroller);
		return NULL;
	}
	atom_expand(scroller, 1, 1);
	atom_scroller_keyboard_set(scroller, true);
	atom_widget *canvas = atom_canvas_add(scroller, about_draw_canvas, NULL);
	if (!canvas) {
		atom_del(scroller);
		return NULL;
	}
	atom_expand(canvas, 1, 0);
	atom_align(canvas, ATOM_FILL, ATOM_START);
	panel.scroller = scroller;
	panel.canvas = canvas;
	menu_runtime_provider("about", true);
	about_update_height();
	return scroller;
}

void about_panel_refresh(void)
{
	about_update_height();
}
