/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tray-private.h"

/* ---------- bar canvas ---------- */

struct bar_data {
	struct tray_actions actions;
	bool selected; /* this copy's tray panel is open */
};

static void bar_data_free(atom_widget *widget, void *data)
{
	(void)widget;
	free(data);
}

static const struct tray_icon *pick_icon(const struct tray_item *item)
{
	if (!strcmp(item->status ? item->status : "", "NeedsAttention") &&
	    item->attention.px)
		return &item->attention;
	return &item->icon;
}

/* Blend src-over onto the surface. Destinations are opaque bar pixels,
 * so the result stays opaque in both XRGB and premultiplied surfaces. */
static void blit_icon(struct atom_surface *s, const uint32_t *px,
	int dx, int dy)
{
	if (!px)
		return;
	for (int y = 0; y < ICON_PX; y++) {
		int yy = dy + y;
		if (yy < s->clip.y || yy >= s->clip.y + s->clip.h)
			continue;
		if (yy < 0 || yy >= s->h)
			continue;
		for (int x = 0; x < ICON_PX; x++) {
			int xx = dx + x;
			if (xx < s->clip.x || xx >= s->clip.x + s->clip.w)
				continue;
			if (xx < 0 || xx >= s->w)
				continue;
			uint32_t src = px[y * ICON_PX + x];
			unsigned a = (src >> 24) & 0xff;
			if (a == 0)
				continue;
			uint32_t dst = s->px[yy * s->stride + xx];
			unsigned r = (((src >> 16) & 0xff) * a +
				((dst >> 16) & 0xff) * (255 - a)) / 255;
			unsigned g = (((src >> 8) & 0xff) * a +
				((dst >> 8) & 0xff) * (255 - a)) / 255;
			unsigned b = ((src & 0xff) * a +
				(dst & 0xff) * (255 - a)) / 255;
			s->px[yy * s->stride + xx] =
				(0xffu << 24) | (r << 16) | (g << 8) | b;
		}
	}
}

static void draw_bar(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	const struct bar_data *bd = data;
	int slot = atom_widget_px(canvas, SLOT_PX);
	int icon = atom_widget_px(canvas, ICON_PX);
	if (slot <= 0 || icon <= 0)
		return;
	if (bd->selected) {
		const struct atom_theme *theme = atom_theme_get();
		const int radius = atom_widget_px(canvas,
			atom_theme_metric(theme, "button", "dock-selected", NULL, "radius"));
		atom_draw_rrect(s, area, radius,
			atom_theme_color(theme, "button", "dock-selected", NULL, "bg"));
		atom_draw_rrect_border(s, area, radius, atom_widget_px(canvas, 1),
			atom_theme_color(theme, "button", "dock-selected", NULL, "border"));
	}
	DOCK_OWNED(tam_vec_t) *want_pinned = tray_bucket(true, false);
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	bool chevron = all->len > want_pinned->len;
	int n = (int)want_pinned->len;
	for (int i = 0; i < n; i++) {
		size_t idx = DOCK_VEC_AT(want_pinned, size_t, i);
		if (idx >= tray.items->len)
			continue;
		struct tray_item *item = (tray.items)->data[idx];
		const struct tray_icon *ic = pick_icon(item);
		/* Scale to the drawn slot: nearest resample of the 22px art. */
		int dx = area.x + i * slot + (slot - icon) / 2;
		int dy = area.y + (area.h - icon) / 2;
		if (ic && ic->px) {
			if (icon == ICON_PX) {
				blit_icon(s, ic->px, dx, dy);
			} else {
				uint32_t *scaled = tam_reallocarray(NULL, (size_t)icon * icon, sizeof(uint32_t));
				if (scaled) {
					for (int y = 0; y < icon; y++) {
						for (int x = 0; x < icon; x++) {
							int sx = x * ICON_PX / icon;
							int sy = y * ICON_PX / icon;
							scaled[y * icon + x] =
								ic->px[sy * ICON_PX + sx];
						}
					}
					/* blit_icon is ICON_PX-fixed; draw direct. */
					for (int y = 0; y < icon; y++) {
						int yy = dy + y;
						if (yy < 0 || yy >= s->h)
							continue;
						for (int x = 0; x < icon; x++) {
							int xx = dx + x;
							if (xx < 0 || xx >= s->w)
								continue;
							uint32_t src = scaled[y * icon + x];
							unsigned a = (src >> 24) & 0xff;
							if (a == 0)
								continue;
							uint32_t dst = s->px[yy * s->stride + xx];
							unsigned r = (((src >> 16) & 0xff) * a +
								((dst >> 16) & 0xff) * (255 - a)) / 255;
							unsigned gg = (((src >> 8) & 0xff) * a +
								((dst >> 8) & 0xff) * (255 - a)) / 255;
							unsigned b = ((src & 0xff) * a +
								(dst & 0xff) * (255 - a)) / 255;
							s->px[yy * s->stride + xx] =
								(0xffu << 24) | (r << 16) | (gg << 8) | b;
						}
					}
					free(scaled);
				}
			}
		} else {
			atom_color muted = atom_widget_color(canvas, "muted");
			atom_draw_rrect(s,
				(struct atom_rect){dx, dy, icon, icon},
				atom_widget_px(canvas, 4), muted);
		}
		if (!strcmp(item->status ? item->status : "", "NeedsAttention")) {
			atom_color accent = atom_widget_color(canvas, "accent");
			atom_draw_disc(s, (float)(dx + icon - 2),
				(float)(dy + 2), (float)MAX(2, icon / 8), accent);
		}
	}
	if (chevron) {
		atom_color fg = atom_widget_color(canvas, "fg");
		float cx = (float)(area.x + n * slot + slot / 2);
		float cy = (float)(area.y + area.h / 2);
		float k = (float)MAX(3, slot / 6);
		float xy[6] = {cx - k / 2, cy - k, cx + k / 2, cy, cx - k / 2, cy + k};
		atom_draw_polyline(s, xy, 3, (float)MAX(2, slot / 14), fg);
	}
}

static bool handle_item_click(atom_widget *canvas, struct bar_data *bd,
	int px_in_canvas, enum atom_pointer_button button, void (*dismiss_cb)(void))
{
	int slot = atom_widget_px(canvas, SLOT_PX);
	if (slot <= 0)
		return false;
	int hit = px_in_canvas / slot;
	DOCK_OWNED(tam_vec_t) *want_pinned = tray_bucket(true, false);
	struct tray_item *item = (hit >= 0 && (size_t)hit < want_pinned->len) ?
		tray_nth_item(want_pinned, (size_t)hit) : NULL;
	if (!item)
		return false;
	int per = atom_widget_px(canvas, 1000);
	struct atom_rect geom = atom_geometry(canvas);
	int lx = per > 0 ? (int)(((long)geom.x + px_in_canvas) * 1000 / per) : px_in_canvas;
	if ((button == ATOM_POINTER_LEFT && item->item_is_menu) ||
	    button == ATOM_POINTER_RIGHT) {
		int at = tray_all_index_of(item);
		if (at >= 0 && bd->actions.popup(bd->actions.dock, canvas, lx))
			bd->actions.show_menu(bd->actions.dock, (size_t)at);
		return true;
	}
	if (button == ATOM_POINTER_LEFT) {
		if (dismiss_cb)
			dismiss_cb();
		tray_activate_item(item, px_in_canvas, 0);
		return true;
	}
	if (button == ATOM_POINTER_MIDDLE) {
		if (dismiss_cb)
			dismiss_cb();
		tray_secondary_item(item, px_in_canvas, 0);
		return true;
	}
	return false;
}

bool tray_bar_handle_item(atom_widget *canvas, int logical_x,
	enum atom_pointer_button button, void (*dismiss_cb)(void))
{
	struct bar_data *bd = canvas ? atom_data_get(canvas) : NULL;
	if (!bd)
		return false;
	int per = atom_widget_px(canvas, 1000);
	struct atom_rect geom = atom_geometry(canvas);
	int win_x = per > 0 ? (int)((long)logical_x * per / 1000) : logical_x;
	return handle_item_click(canvas, bd, win_x - geom.x, button, dismiss_cb);
}

static bool bar_input(atom_widget *canvas, const struct atom_canvas_input *in,
	void *data)
{
	struct bar_data *bd = data;
	if (!bd || in->type != ATOM_CANVAS_PRESS)
		return false;
	if (handle_item_click(canvas, bd, in->x, in->button, NULL))
		return true;
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	if (all->len == 0 ||
	    (in->button != ATOM_POINTER_LEFT && in->button != ATOM_POINTER_RIGHT))
		return false;
	int per = atom_widget_px(canvas, 1000);
	struct atom_rect geom = atom_geometry(canvas);
	int lx = per > 0 ? (int)(((long)geom.x + in->x) * 1000 / per) : in->x;
	if (bd->actions.popup(bd->actions.dock, canvas, lx))
		bd->actions.show_panel(bd->actions.dock);
	return true;
}

static bool bar_scroll(atom_widget *canvas, const struct atom_canvas_input *in,
	void *data)
{
	(void)data;
	if (in->type != ATOM_CANVAS_SCROLL)
		return false;
	int slot = atom_widget_px(canvas, SLOT_PX);
	if (slot <= 0)
		return false;
	int hit = in->x / slot;
	DOCK_OWNED(tam_vec_t) *want_pinned = tray_bucket(true, false);
	struct tray_item *item = (hit >= 0 && (size_t)hit < want_pinned->len) ?
		tray_nth_item(want_pinned, (size_t)hit) : NULL;
	if (!item)
		return false;
	int delta = in->delta > 0 ? 120 : -120;
	tray_scroll_item(item, delta);
	return true;
}

static bool bar_input_all(atom_widget *canvas,
	const struct atom_canvas_input *in, void *data)
{
	if (in->type == ATOM_CANVAS_SCROLL)
		return bar_scroll(canvas, in, data);
	return bar_input(canvas, in, data);
}

/* ---------- panel ---------- */

struct icon_data {
	char *service;
};

static void icon_data_free(atom_widget *widget, void *data)
{
	(void)widget;
	struct icon_data *id = data;
	free(id->service);
	free(id);
}

static void draw_panel_icon(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	struct icon_data *id = data;
	struct tray_item *found = NULL;
	if (tray.items && id) {
		for (size_t i = 0; i < tray.items->len; i++) {
			struct tray_item *item = (tray.items)->data[i];
			if (!strcmp(item->service, id->service)) {
				found = item;
				break;
			}
		}
	}
	const uint32_t *px = found ? pick_icon(found)->px : NULL;
	if (!px)
		return;
	int icon = atom_widget_px(canvas, ICON_PX);
	if (icon <= 0)
		return;
	int dx = area.x + (area.w - icon) / 2;
	int dy = area.y + (area.h - icon) / 2;
	for (int y = 0; y < icon && y < ICON_PX; y++) {
		int yy = dy + y;
		if (yy < 0 || yy >= s->h)
			continue;
		for (int x = 0; x < icon && x < ICON_PX; x++) {
			int xx = dx + x;
			if (xx < 0 || xx >= s->w)
				continue;
			int sx = x * ICON_PX / icon, sy = y * ICON_PX / icon;
			uint32_t src = px[sy * ICON_PX + sx];
			unsigned a = (src >> 24) & 0xff;
			if (a == 0)
				continue;
			uint32_t dst = s->px[yy * s->stride + xx];
			unsigned r = (((src >> 16) & 0xff) * a +
				((dst >> 16) & 0xff) * (255 - a)) / 255;
			unsigned g = (((src >> 8) & 0xff) * a +
				((dst >> 8) & 0xff) * (255 - a)) / 255;
			unsigned b = ((src & 0xff) * a +
				(dst & 0xff) * (255 - a)) / 255;
			s->px[yy * s->stride + xx] =
				(0xffu << 24) | (r << 16) | (g << 8) | b;
		}
	}
}

static atom_widget *icon_canvas(atom_widget *parent, struct tray_item *item)
{
	struct icon_data *id = calloc(1, sizeof(struct icon_data));
	id->service = dock_duplicate(item->service);
	/* No input callback: rows carry explicit buttons. */
	atom_widget *canvas = atom_canvas_add(parent, draw_panel_icon, id);
	if (!canvas) {
		icon_data_free(NULL, id);
		return NULL;
	}
	atom_min_size(canvas, ICON_PX, ICON_PX);
	if (atom_on(canvas, ATOM_DESTROY, icon_data_free, id) != 0) {
		icon_data_free(NULL, id);
		atom_del(canvas);
		return NULL;
	}
	return canvas;
}

static bool save_or_warn(atom_widget *button)
{
	if (tray_request_save())
		return true;
	atom_tooltip_show(button, "Could not save tray settings");
	return false;
}

static void pin_clicked(atom_widget *button, void *data)
{
	struct tray_item *item = data;
	if (!tray_toggle_pin(item->id)) {
		atom_tooltip_show(button, "Unknown tray item");
		return;
	}
	save_or_warn(button);
}

static void hide_clicked(atom_widget *button, void *data)
{
	struct tray_item *item = data;
	if (!tray_toggle_hide(item->id)) {
		atom_tooltip_show(button, "Unknown tray item");
		return;
	}
	save_or_warn(button);
}

static void open_clicked(atom_widget *button, void *data)
{
	(void)button;
	tray_activate_item(data, 0, 0);
}

/* Synthetic offline menu: fixture items carry no D-Bus menu, so rows
 * only dismiss the panel. Toggle rows mutate nothing. */
static void synth_menu(void)
{
	tray_free_menu_view(tray.open_menu_view);
	struct menu_view *view = calloc(1, sizeof(struct menu_view));
	view->root = tray_menu_new(0);
	view->root->label = dock_duplicate("");
	view->stack = dock_list_new(NULL);
	view->title = dock_duplicate("Fixture");
	struct tray_menu *open = tray_menu_new(1);
	open->label = dock_duplicate("Open");
	dock_list_add(view->root->children, open);
	struct tray_menu *sep = tray_menu_new(2);
	sep->separator = true;
	dock_list_add(view->root->children, sep);
	struct tray_menu *mute = tray_menu_new(3);
	mute->label = dock_duplicate("Mute notifications");
	mute->toggle = dock_duplicate("checkmark");
	mute->toggle_state = 0;
	dock_list_add(view->root->children, mute);
	tray.open_menu_view = view;
}

static void menu_clicked(atom_widget *button, void *data)
{
	struct tray_item *item = data;
	if (!item)
		return;
	if (tray.offline) {
		synth_menu();
		tray_render_panel();
		return;
	}
	if (!tray_fetch_menu(item)) {
		atom_tooltip_show(button, "No menu for this item");
		return;
	}
	tray_render_panel();
}

static void render_item_row(atom_widget *col, struct tray_item *item,
	bool show_pin, bool show_hide, void (*menu_cb)(atom_widget *, void *))
{
	atom_widget *row = atom_box_add(col, ATOM_HORIZONTAL);
	if (!row)
		return;
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	icon_canvas(row, item);
	atom_widget *name = atom_label_add(row, tray_item_name(item));
	if (!name)
		return;
	atom_expand(name, 1, 0);
	atom_label_wrap_set(name, false);
	if (menu_cb) {
		atom_widget *menu = dock_button_add(row,
			item->item_is_menu || item->menu_path ? "Menu" : "Open",
			item->menu_path ? menu_cb : open_clicked, item);
		if (menu && !item->menu_path)
			atom_tooltip_set(menu, "Activate");
	}
	if (show_pin) {
		bool pin = tray_list_has(tray.pinned, item->id);
		atom_widget *btn = dock_button_add(row, pin ? "Unpin" : "Pin",
			pin_clicked, item);
		if (btn)
			atom_tooltip_set(btn, pin ? "Move to the drawer" :
				"Keep visible in the bar");
	}
	if (show_hide) {
		bool hide = tray_list_has(tray.hidden, item->id);
		atom_widget *btn = dock_button_add(row, hide ? "Show" : "Hide",
			hide_clicked, item);
		if (btn)
			atom_tooltip_set(btn, hide ? "Show in the drawer" :
				"Never show");
	}
}

static void render_main(atom_widget *col)
{
	DOCK_OWNED(tam_vec_t) *want_pinned = tray_bucket(true, false);
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	DOCK_OWNED(char) *meta = dock_format("%zu pinned · %zu in drawer",
		want_pinned->len, all->len - want_pinned->len);
	atom_widget *hero = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(hero, 0);
	atom_box_spacing_set(hero, 12);
	atom_widget *icon = atom_label_add(hero, TRAY_GLYPH);
	atom_style(icon, "title");
	atom_widget *hero_text = atom_box_add(hero, ATOM_VERTICAL);
	atom_expand(hero_text, 1, 0);
	atom_box_padding_set(hero_text, 0);
	atom_box_spacing_set(hero_text, 2);
	atom_widget *title = atom_label_add(hero_text, "Tray");
	atom_style(title, "title");
	atom_widget *meta_l = atom_label_add(hero_text, meta);
	atom_style(meta_l, "muted");

	if (all->len == 0) {
		atom_widget *empty = atom_label_add(col, "No tray items reporting");
		atom_style(empty, "muted");
	} else {
		if (want_pinned->len > 0) {
			atom_widget *head = atom_label_add(col, "PINNED");
			atom_style(head, "heading");
			for (size_t i = 0; i < want_pinned->len; i++)
				render_item_row(col, tray_nth_item(want_pinned, i),
					true, true, menu_clicked);
		}
		if (all->len > want_pinned->len) {
			atom_separator_add(col);
			atom_widget *head = atom_label_add(col, "DRAWER");
			atom_style(head, "heading");
			for (size_t i = 0; i < all->len; i++) {
				struct tray_item *item = tray_nth_item(all, i);
				if (tray_list_has(tray.pinned, item->id))
					continue;
				render_item_row(col, item, true, true, menu_clicked);
			}
		}
		atom_separator_add(col);
		atom_widget *head = atom_label_add(col, "MANAGE");
		atom_style(head, "heading");
		for (size_t i = 0; i < all->len; i++)
			render_item_row(col, tray_nth_item(all, i), true, true, NULL);
		atom_widget *hint = atom_label_add(col,
			"Pinned icons stay visible. Hidden icons never show.");
		atom_style(hint, "muted");
	}
	atom_separator_add(col);
	atom_widget *ver = atom_label_add(col, "tamlinux.tray v" TRAY_VERSION);
	atom_style(ver, "muted");
}

/* ---------- D-BusMenu view ---------- */

static void menu_row_clicked(atom_widget *button, void *data);

static void render_menu_level(atom_widget *col, void (*close_cb)(void))
{
	struct tray_menu *level = tray_menu_level();
	atom_widget *head = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(head, 0);
	atom_box_spacing_set(head, 8);
	atom_widget *back = dock_button_add(head, "‹ Back",
		menu_row_clicked, (void *)(intptr_t)(-2));
	(void)back;
	if (tray.open_menu_view && tray.open_menu_view->stack->len > 0) {
		struct tray_menu *top = tray.open_menu_view->stack->data[tray.open_menu_view->stack->len - 1];
		atom_widget *name = atom_label_add(head, top->label);
		atom_style(name, "title");
		(void)close_cb;
	} else {
		atom_widget *name = atom_label_add(head, "Menu");
		atom_style(name, "title");
	}
	if (!level)
		return;
	for (size_t i = 0; i < level->children->len; i++) {
		struct tray_menu *row = (level->children)->data[i];
		/* Mirror Tray.qml: the root menu hides its title row. */
		if (tray.open_menu_view->stack->len == 0 && i == 0 &&
		    row->children->len > 0 && tray.open_menu_view->title &&
		    !dock_ascii_compare(row->label, tray.open_menu_view->title))
			continue;
		if (!row->visible)
			continue;
		if (row->separator) {
			atom_separator_add(col);
			continue;
		}
		dock_text *text = dock_text_new(NULL);
		if (!strcmp(row->toggle, "checkmark"))
			dock_text_append(text, row->toggle_state ? "✓ " : "○ ");
		else if (!strcmp(row->toggle, "radio"))
			dock_text_append(text, row->toggle_state ? "● " : "○ ");
		dock_text_append(text, row->label);
		if (row->children->len > 0)
			dock_text_append(text, " ›");
		atom_widget *btn = dock_button_add(col, text->text,
			menu_row_clicked, (void *)(intptr_t)i);
		dock_text_free(text);
		if (btn && !row->enabled)
			atom_style(btn, "muted");
	}
}

static void menu_row_clicked(atom_widget *button, void *data)
{
	(void)button;
	intptr_t pick = (int)(intptr_t)(data);
	struct tray_panel_view *view = tray.open_panel;
	if (!view)
		return;
	if (pick == -2) {
		if (tray.open_menu_view && tray.open_menu_view->stack->len > 0) {
			dock_list_remove_at(tray.open_menu_view->stack,
				tray.open_menu_view->stack->len - 1);
		} else {
			/* Back at the menu root returns to the tray view. */
			tray_clear_menu();
		}
		tray_render_panel();
		return;
	}
	struct tray_menu *level = tray_menu_level();
	if (!level || pick < 0 || (size_t)pick >= level->children->len)
		return;
	struct tray_menu *row = level->children->data[(size_t)pick];
	if (!row->enabled)
		return;
	if (row->children->len > 0) {
		dock_list_add(tray.open_menu_view->stack, row);
		tray_render_panel();
		return;
	}
	tray_send_menu_event(row);
	if (view->close_cb)
		view->close_cb();
}

void tray_render_panel(void)
{
	if (!tray.open_panel)
		return;
	atom_del(tray.open_panel->content);
	tray.open_panel->content = atom_box_add(tray.open_panel->root, ATOM_VERTICAL);
	if (!tray.open_panel->content)
		return;
	atom_expand(tray.open_panel->content, 1, 1);
	atom_box_padding_set(tray.open_panel->content, 0);
	atom_box_spacing_set(tray.open_panel->content, 8);
	atom_widget *scroller = atom_scroller_add(tray.open_panel->content);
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
	if (tray.open_menu_view)
		render_menu_level(col, tray.open_panel->close_cb);
	else
		render_main(col);
}

/* ---------- pin, hide, save ---------- */

static struct tray_item *find_by_id(const char *id)
{
	if (!id || !tray.items)
		return NULL;
	for (size_t i = 0; i < tray.items->len; i++) {
		struct tray_item *item = (tray.items)->data[i];
		if (item->id && !strcmp(item->id, id))
			return item;
	}
	return NULL;
}

bool tray_toggle_pin(const char *id)
{
	if (!find_by_id(id) || !tray.pinned || !tray.hidden)
		return false;
	for (size_t i = 0; i < tray.pinned->len; i++) {
		if (!strcmp((tray.pinned)->data[i], id)) {
			dock_list_remove_at(tray.pinned, i);
			tray_publish();
			if (tray.open_panel)
				tray_render_panel();
			return true;
		}
	}
	dock_list_add(tray.pinned, dock_duplicate(id));
	for (size_t i = 0; i < tray.hidden->len; i++) {
		if (!strcmp((tray.hidden)->data[i], id)) {
			dock_list_remove_at(tray.hidden, i);
			break;
		}
	}
	tray_publish();
	if (tray.open_panel)
		tray_render_panel();
	return true;
}

bool tray_toggle_hide(const char *id)
{
	if (!find_by_id(id) || !tray.pinned || !tray.hidden)
		return false;
	for (size_t i = 0; i < tray.hidden->len; i++) {
		if (!strcmp((tray.hidden)->data[i], id)) {
			dock_list_remove_at(tray.hidden, i);
			tray_publish();
			if (tray.open_panel)
				tray_render_panel();
			return true;
		}
	}
	dock_list_add(tray.hidden, dock_duplicate(id));
	for (size_t i = 0; i < tray.pinned->len; i++) {
		if (!strcmp((tray.pinned)->data[i], id)) {
			dock_list_remove_at(tray.pinned, i);
			break;
		}
	}
	tray_publish();
	if (tray.open_panel)
		tray_render_panel();
	return true;
}

tam_jtree *tray_settings_values(void)
{
	tam_jtree *values = tam_jtree_new_object();
	tam_jtree *pin = tam_jtree_new_array();
	tam_jtree *hide = tam_jtree_new_array();
	if (tray.pinned) {
		for (size_t i = 0; i < tray.pinned->len; i++)
			tam_jtree_array_add(pin,
				tam_jtree_new_string((tray.pinned)->data[i]));
	}
	if (tray.hidden) {
		for (size_t i = 0; i < tray.hidden->len; i++)
			tam_jtree_array_add(hide,
				tam_jtree_new_string((tray.hidden)->data[i]));
	}
	tam_jtree_object_add(values, "pinned", pin);
	tam_jtree_object_add(values, "hidden", hide);
	return values;
}

/* ---------- public API ---------- */

atom_widget *tray_bar_add(atom_widget *row, const struct tray_actions *actions)
{
	if (!row || !actions)
		return NULL;
	struct bar_data *bd = calloc(1, sizeof(struct bar_data));
	bd->actions = *actions;
	atom_widget *canvas = atom_canvas_add(row, draw_bar, bd);
	if (!canvas) {
		free(bd);
		return NULL;
	}
	atom_data_set(canvas, bd);
	atom_canvas_input_set(canvas, bar_input_all, bd);
	if (atom_on(canvas, ATOM_DESTROY, bar_data_free, bd) != 0) {
		bar_data_free(NULL, bd);
		atom_del(canvas);
		return NULL;
	}
	tray_bar_sync(canvas);
	return canvas;
}

void tray_bar_select(atom_widget *canvas, bool selected)
{
	struct bar_data *bd = canvas ? atom_data_get(canvas) : NULL;
	if (!bd || bd->selected == selected)
		return;
	bd->selected = selected;
	atom_canvas_redraw(canvas);
}

void tray_bar_sync(atom_widget *canvas)
{
	if (!canvas)
		return;
	DOCK_OWNED(tam_vec_t) *want_pinned = tray_bucket(true, false);
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	bool chevron = all->len > want_pinned->len;
	int slots = (int)want_pinned->len + (chevron ? 1 : 0);
	if (slots < 1)
		slots = 1;
	atom_min_size(canvas, slots * SLOT_PX, SLOT_PX);
	atom_canvas_redraw(canvas);
}

static void panel_destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	struct tray_panel_view *view = data;
	if (tray.panel_timer)
		atom_loop_timer_cancel(atom_main_loop(), tray.panel_timer);
	tray.panel_timer = 0;
	if (tray.open_panel == view)
		tray.open_panel = NULL;
	tray_clear_menu();
	free(view);
}

static bool panel_tick(void *unused)
{
	(void)unused;
	if (!tray.open_panel)
		return false;
	tray_render_panel();
	return true;
}

static bool open_panel_view(atom_widget *parent, void (*close_cb)(void))
{
	atom_widget *root = atom_box_add(parent, ATOM_VERTICAL);
	if (!root)
		return false;
	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 0);
	struct tray_panel_view *view = calloc(1, sizeof(struct tray_panel_view));
	view->root = root;
	view->close_cb = close_cb;
	if (atom_on(root, ATOM_DESTROY, panel_destroyed, view) != 0) {
		free(view);
		atom_del(root);
		return false;
	}
	tray.open_panel = view;
	tray_render_panel();
	if (atom_main_loop() && !tray.panel_timer)
		tray.panel_timer = atom_loop_timer(atom_main_loop(), PANEL_POLL_MS,
			panel_tick, NULL);
	return true;
}

bool tray_panel(atom_widget *parent, void (*close_cb)(void))
{
	if (!parent) {
		if (tray.open_panel)
			tray_render_panel();
		return tray.open_panel != NULL;
	}
	tray_clear_menu();
	return open_panel_view(parent, close_cb);
}

bool tray_menu_panel(atom_widget *parent, void (*close_cb)(void), size_t index)
{
	if (!parent)
		return tray.open_menu_view != NULL;
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	struct tray_item *item = index < all->len ?
		tray_nth_item(all, (size_t)index) : NULL;
	if (!item)
		return false;
	if (!open_panel_view(parent, close_cb))
		return false;
	if (tray.offline) {
		synth_menu();
		tray_render_panel();
		return true;
	}
	if (!tray_fetch_menu(item)) {
		tray_free_menu_view(tray.open_menu_view);
		tray.open_menu_view = NULL;
		tray_render_panel();
		return true;
	}
	tray_render_panel();
	return true;
}

void tray_refresh(void)
{
	if (tray.offline)
		tray_load_fixture();
	if (tray.open_panel)
		tray_render_panel();
}

bool tray_visible(void)
{
	DOCK_OWNED(tam_vec_t) *all = tray_bucket(false, true);
	return all->len > 0;
}

const char *tray_label(void)
{
	return TRAY_GLYPH;
}

const char *tray_tooltip(void)
{
	return tray.tooltip ? tray.tooltip : "No tray items\n\ntamlinux.tray v" TRAY_VERSION;
}

void tray_update(tam_jtree *settings, tam_jtree *layout, bool active)
{
	bool was = tray.enabled;
	tray.enabled = active;
	tray.offline = dock_strcmp(getenv("TAMLINUX_TRAY_OFFLINE"), "1") == 0;
	tray_parse_settings(settings);
	tray.dropbox_in_layout = tray_layout_has_widget(layout, "tamlinux.dropbox");
	if (!tray.enabled) {
		tray_stop_bus();
		return;
	}
	if (!was && !tray.offline)
		tray_start_bus();
	if (was != tray.enabled || tray.offline)
		tray_publish();
}

void tray_start(void (*changed)(void))
{
	tray.changed_cb = changed;
	tray.offline = dock_strcmp(getenv("TAMLINUX_TRAY_OFFLINE"), "1") == 0;
	if (!tray.pinned)
		tray.pinned = dock_list_new(free);
	if (!tray.hidden)
		tray.hidden = dock_list_new(free);
	if (!tray.items)
		tray.items = dock_list_new(tray_free_item_data);
	if (tray.offline)
		tray_load_fixture();
	else
		tray_publish();
}

void tray_stop(void)
{
	if (tray.panel_timer) {
		atom_loop_timer_cancel(atom_main_loop(), tray.panel_timer);
		tray.panel_timer = 0;
	}
	tray_stop_bus();
	tray_clear_menu();
	DOCK_CLEAR(&tray.items, dock_list_free);
	DOCK_CLEAR(&tray.pinned, dock_list_free);
	DOCK_CLEAR(&tray.hidden, dock_list_free);
	DOCK_CLEAR(&tray.tooltip, free);
	tray.changed_cb = NULL;
	tray.enabled = false;
	tray.open_panel = NULL;
	tray.dropbox_in_layout = false;
}
