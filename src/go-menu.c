/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "go-private.h"
#include "about-panel.h"
#include "quicklaunch-panel.h"

static const char go_keys[] = "Up, Down, Left and Right move.  Enter opens.  Esc closes.";
static void go_repeat_stop(void);

struct go_menu_host go_host;
struct go_state go = {
	.selected = GO_UNSET,
	.hover = GO_UNSET,
	.side_hover = GO_UNSET,
	.from = GO_UNSET,
};

/* -------------------------------------------------------------- drawing */

static char *go_icon_file(const char *name)
{
	if (g_path_is_absolute(name))
		return g_strdup(name);
	static const char *const sizes[] = {
		"48x48", "64x64", "32x32", "128x128", "256x256", "512x512", "scalable",
	};
	const char *const *system = g_get_system_data_dirs();
	for (int dir = -1; dir < 0 || system[dir]; dir++) {
		const char *base = dir < 0 ? g_get_user_data_dir() : system[dir];
		for (size_t s = 0; s < G_N_ELEMENTS(sizes); s++) {
			g_autofree char *path = g_strdup_printf("%s/icons/hicolor/%s/apps/%s.%s", base,
				sizes[s], name, s + 1 == G_N_ELEMENTS(sizes) ? "svg" : "png");
			if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
				return g_steal_pointer(&path);
		}
		for (int svg = 0; svg < 2; svg++) {
			g_autofree char *path = g_strdup_printf("%s/pixmaps/%s.%s", base, name,
				svg ? "svg" : "png");
			if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
				return g_steal_pointer(&path);
		}
	}
	return NULL;
}

/* Kept for as long as the dock runs, so a list draws without reading files. */
static GdkPixbuf *go_icon(const char *name, int size)
{
	static GHashTable *icons;
	if (!name || !*name)
		return NULL;
	if (!icons)
		icons = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree char *key = g_strdup_printf("%d %s", size, name);
	void *found;
	if (g_hash_table_lookup_extended(icons, key, NULL, &found))
		return found;
	g_autofree char *file = go_icon_file(name);
	GdkPixbuf *image = file ? gdk_pixbuf_new_from_file_at_size(file, size, size, NULL) : NULL;
	if (image && !gdk_pixbuf_get_has_alpha(image)) {
		GdkPixbuf *with_alpha = gdk_pixbuf_add_alpha(image, FALSE, 0, 0, 0);
		g_object_unref(image);
		image = with_alpha;
	}
	g_hash_table_insert(icons, g_steal_pointer(&key), image);
	return image;
}

static void go_draw_image(struct atom_surface *s, GdkPixbuf *image, int left, int top)
{
	const guchar *data = gdk_pixbuf_read_pixels(image);
	int stride = gdk_pixbuf_get_rowstride(image);
	struct atom_rect r = atom_rect_intersect(s->clip, (struct atom_rect){
		left, top, gdk_pixbuf_get_width(image), gdk_pixbuf_get_height(image)
	});
	for (int y = r.y; y < r.y + r.h; y++) {
		for (int x = r.x; x < r.x + r.w; x++) {
			const guchar *p = data + (y - top) * stride + (x - left) * 4;
			uint32_t *out = &s->px[y * s->stride + x], old = *out;
			unsigned a = p[3], keep = 255 - a;
			uint32_t mixed = 0;
			for (int c = 0; c < 3; c++) /* red, green, blue */
				mixed |= ((p[c] * a + (old >> (16 - 8 * c) & 255) * keep + 127) / 255)
					<< (16 - 8 * c);
			*out = mixed | (a + ((old >> 24) * keep + 127) / 255) << 24;
		}
	}
}

/* Blend a tint over a base ARGB color (alpha 0..255) so selected rows follow
 * the active theme on both dark and light palettes. */
static atom_color go_mix_color(atom_color base, atom_color tint, unsigned alpha)
{
	unsigned keep = 255 - alpha;
	uint32_t r = (((tint >> 16) & 255) * alpha + ((base >> 16) & 255) * keep + 127) / 255;
	uint32_t g = (((tint >> 8) & 255) * alpha + ((base >> 8) & 255) * keep + 127) / 255;
	uint32_t b = ((tint & 255) * alpha + (base & 255) * keep + 127) / 255;
	return (base & 0xff000000u) | (r << 16) | (g << 8) | b;
}

/* The row's picture: a program's icon, a glyph, or its first letter. */
static void go_draw_icon(atom_widget *w, struct atom_surface *s, const struct go_row *row,
	struct atom_rect box, atom_color ink)
{
	GdkPixbuf *image = go_icon(row->icon, box.w);
	if (image) {
		go_draw_image(s, image, box.x + (box.w - gdk_pixbuf_get_width(image)) / 2,
			box.y + (box.h - gdk_pixbuf_get_height(image)) / 2);
		return;
	}
	char letter[8] = "";
	const char *text = row->glyph;
	bool tile = !text || !*text;
	if (tile) {
		letter[g_unichar_to_utf8(g_unichar_toupper(g_utf8_get_char(row->label)), letter)] = 0;
		text = letter;
		atom_draw_rrect(s, box, atom_widget_px(w, 4), atom_widget_color(w, "raised"));
	}
	int logical = box.w * 1200 / MAX(1, atom_widget_px(w, 1200));
	struct atom_font *f = atom_widget_font(w, tile ? ATOM_FONT_SANS_BOLD : ATOM_FONT_SANS,
		tile ? logical * 6 / 10 : logical * 8 / 10);
	if (!f)
		return;
	int width = atom_text_width(f, text, strlen(text));
	atom_text_draw(s, f, box.x + (box.w - width) / 2,
		box.y + (box.h - f->line_h) / 2 + f->ascent, text, strlen(text), ink);
}

/* A name with the letters that matched in the accent colour. */
static void go_draw_name(struct atom_surface *s, struct atom_font *f, int x, int y, int width,
	const char *text, atom_color ink, atom_color match)
{
	size_t len = strlen(text);
	const char *query = go.query ? go.query : "";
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

static void go_draw_back(atom_widget *w, struct atom_surface *s, struct atom_rect r,
	bool selected, bool hover)
{
	if (!selected && !hover)
		return;
	atom_color fill = selected ?
		go_mix_color(atom_widget_color(w, "raised"), atom_widget_color(w, "focus"), 56) :
		atom_widget_color(w, "card");
	atom_draw_rrect(s, r, atom_widget_px(w, 4), fill);
	if (selected) /* a shape too, so that colour is not the only sign */
		atom_draw_rrect(s, (struct atom_rect){ r.x, r.y, atom_widget_px(w, 4), r.h },
			atom_widget_px(w, 2), atom_widget_color(w, "focus"));
}

static void go_draw_row(atom_widget *w, struct atom_surface *s, struct atom_rect r,
	const struct go_row *row, bool selected, bool hover)
{
	int pad = atom_widget_px(w, 12), icon = atom_widget_px(w, 20);
	atom_color fg = atom_widget_color(w, "fg"), muted = atom_widget_color(w, "muted");
	struct atom_font *f = atom_widget_font(w, ATOM_FONT_SANS, 14);
	struct atom_font *small = atom_widget_font(w, ATOM_FONT_SANS, 12);
	struct atom_font *bold = atom_widget_font(w, ATOM_FONT_SANS_BOLD, 13);
	if (!f || !small || !bold)
		return;
	int middle = r.y + r.h / 2;
	if (row->kind == GO_LINE) {
		atom_draw_fill(s, (struct atom_rect){ r.x + pad, middle, r.w - 2 * pad,
			MAX(1, atom_widget_px(w, 1)) }, atom_widget_color(w, "border"));
		return;
	}
	if (row->kind == GO_HEADING || row->kind == GO_NOTE) {
		struct atom_font *use = row->kind == GO_HEADING ? bold : f;
		atom_text_draw_fit(s, use, r.x + pad, r.y + r.h - use->line_h + use->ascent -
			atom_widget_px(w, 3), row->label, strlen(row->label), r.w - 2 * pad,
			row->kind == GO_HEADING ? atom_widget_color(w, "accent") : muted);
		return;
	}
	if (row->kind == GO_FACT) {
		about_draw_fact(w, s, r, row->key, row->value ? row->value : row->label,
			row->glyph, row->continuation, go.about_key_w);
		return;
	}
	go_draw_back(w, s, r, selected, hover);
	bool question = row->kind == GO_CONFIRM;
	atom_color ink = question ? atom_widget_color(w, "danger") :
		row->kind == GO_BACK ? muted : fg;
	int x = r.x + pad;
	if (row->kind != GO_COMMAND && row->kind != GO_CANCEL && row->kind != GO_CONFIRM &&
	    (row->kind != GO_FACT || row->glyph)) {
		go_draw_icon(w, s, row, (struct atom_rect){ x, middle - icon / 2, icon, icon },
			row->kind == GO_BACK ? muted : atom_widget_color(w, "primary"));
		x += icon + atom_widget_px(w, 10);
	}
	int end = r.x + r.w - pad;
	const char *mark = row->checked ? "✓" : row->kind == GO_ROUTE ? "›" : NULL;
	if (mark) {
		int width = atom_text_width(f, mark, strlen(mark));
		atom_text_draw(s, f, end - width, middle - f->line_h / 2 + f->ascent, mark,
			strlen(mark), row->checked ? atom_widget_color(w, "accent") : muted);
		end -= width + atom_widget_px(w, 8);
	}
	int name = atom_text_width(f, row->label, strlen(row->label));
	if (row->where && *row->where) {
		int width = MIN(atom_text_width(small, row->where, strlen(row->where)),
			MAX(end - x - name - atom_widget_px(w, 14), (end - x) * 2 / 5));
		atom_text_draw_fit(s, small, end - width, middle - small->line_h / 2 + small->ascent,
			row->where, strlen(row->where), width, muted);
		end -= width + atom_widget_px(w, 10);
	}
	go_draw_name(s, f, x, middle - f->line_h / 2 + f->ascent, end - x, row->label, ink,
		atom_widget_color(w, "accent"));
}

static void go_draw_list(atom_widget *w, struct atom_surface *s, struct atom_rect area, void *data)
{
	(void)data;
	go.about_key_w = 0;
	if (go.target.route && *go.target.route && strcmp(*go.target.route, "about") == 0) {
		struct atom_font *f = atom_widget_font(w, ATOM_FONT_SANS, 14);
		go.about_key_w = about_key_column_width(w, menu_runtime_provider_rows("about"),
			f, area.w);
	}
	int y = 0;
	for (size_t i = 0; go.rows && i < go.rows->len; i++) {
		struct go_row *row = go_at(go.rows, i);
		int next = y + go_row_height(row);
		struct atom_rect r = { area.x, area.y + atom_widget_px(w, y), area.w,
			atom_widget_px(w, next) - atom_widget_px(w, y) };
		if (!atom_rect_empty(atom_rect_intersect(r, s->clip)))
			go_draw_row(w, s, r, row, i == go.selected && !go.on_side, i == go.hover);
		y = next;
	}
}

static void go_draw_side(atom_widget *w, struct atom_surface *s, struct atom_rect area, void *data)
{
	(void)data;
	for (size_t i = 0; go.side_rows && i < go.side_rows->len; i++) {
		struct go_row *row = go_at(go.side_rows, i);
		struct atom_rect r = { area.x, area.y + atom_widget_px(w, (int)i * GO_ROW_H),
			area.w, atom_widget_px(w, GO_ROW_H) };
		bool current = go.section && strcmp(go.section, row->id) == 0;
		if (current && !go.on_side)
			atom_draw_rrect(s, r, atom_widget_px(w, 4), atom_widget_color(w, "raised"));
		go_draw_row(w, s, r, row, current && go.on_side, i == go.side_hover);
	}
}

/* ----------------------------------------------------- building the lists */

static void go_redraw(void)
{
	atom_canvas_redraw(go.list);
	atom_canvas_redraw(go.side);
}

static void go_show_selected(void)
{
	int y = 0;
	if (!go.open || !go.target.scroller || !*go.target.scroller)
		return;
	if (!go.rows || go.selected >= go.rows->len) {
		atom_scroller_region_show(*go.target.scroller, 0, go.read, 1,
			atom_geometry(*go.target.scroller).h);
		return;
	}
	for (size_t i = 0; i < go.selected; i++)
		y += go_row_height(go_at(go.rows, i));
	/* The first one brings its heading with it. */
	bool first = true;
	for (size_t i = 0; i < go.selected; i++)
		first = first && !go_can_pick(go_at(go.rows, i));
	atom_scroller_region_show(*go.target.scroller, 0, first ? 0 : y, 1,
		first ? y + GO_ROW_H : GO_ROW_H);
}

/* What tam-launch-about shows in its window. */
static void go_add_about(GPtrArray *rows)
{
	tam_jtree *facts = menu_runtime_provider_rows("about");
	if (!facts)
		go_add(rows, GO_NOTE, "", "Reading about this computer", "");
	for (size_t i = 0; facts && i < tam_jtree_array_length(facts); i++) {
		tam_jtree *fact = tam_jtree_array_get_idx(facts, i);
		bool heading = tam_jtree_get_boolean(go_member(fact, "heading"));
		const char *glyph = go_jstr(fact, "glyph");
		const char *key = go_jstr(fact, "key");
		const char *value = go_jstr(fact, "value");
		const char *label = go_jstr(fact, "label");
		struct go_row *row = go_add(rows, heading ? GO_HEADING : GO_FACT, "",
			label, "");
		if (*glyph)
			row->glyph = g_strdup(glyph);
		if (*key)
			row->key = g_strdup(key);
		if (*value)
			row->value = g_strdup(value);
		else if (!heading)
			row->value = g_strdup(label);
		row->continuation = tam_jtree_get_boolean(go_member(fact, "continuation"));
	}
}

static void go_fill_section(const char *route)
{
	if (strcmp(route, "about") == 0)
		go_add_about(go.rows);
	else if (strcmp(route, "quicklaunch") == 0) {
		go_add_children(go.rows, route);
		if (!go.rows->len)
			go_add(go.rows, GO_NOTE, "", "Click Quick Launch to add a shortcut.", "");
	} else if (*go_jstr(go_member(go_catalog_rows(), route), "provider") || strcmp(route, "apps") == 0)
		go_add_provider(go.rows, route);
	else
		go_add_flat(go.rows, route, "", 0);
}

static void go_fill_side(void)
{
	tam_jtree *menu_data = go_catalog_rows();
	g_ptr_array_set_size(go.side_rows, 0);
	if (!menu_data)
		return;
	tam_jtree_object_foreach(menu_data, id, item) {
		if (strcmp(go_jstr(item, "parent"), "root") || !go_shown(id) ||
		    !strcmp(id, "start") || !strcmp(id, "about") || !strcmp(id, "system"))
			continue;
		go_add_menu(go.side_rows, id, "")->kind = GO_ACTION; /* no arrow on rail items */
	}
	/* Last, also after sections a user adds. */
	static const char *const last[] = { "system", "about" };
	for (size_t i = 0; i < G_N_ELEMENTS(last); i++)
		if (go_shown(last[i]))
			go_add_menu(go.side_rows, last[i], "")->kind = GO_ACTION;
}

/* Fill both panes again and keep the selection where it was. */
static void go_rebuild_internal(void)
{
	if (!go.open)
		return;
	const char *route = (go.target.route && *go.target.route) ? *go.target.route : "quicklaunch";
	const char *query = go.query ? go.query : "";
	bool searching = *query != 0;
	struct go_row *was = go_at(go.rows, go.selected);
	g_autofree char *keep = was ? g_strdup(was->id) : NULL;
	GPtrArray *old = go.rows; /* a click may still be reading its row */
	go.rows = g_ptr_array_new_with_free_func(go_row_free);
	go_fill_side();
	if (go.confirm) {
		tam_jtree *item = go_member(go_catalog_rows(), go.confirm);
		g_autofree char *title = g_strdup_printf("%s now?", go_jstr(item, "label"));
		go_add(go.rows, GO_HEADING, "", title, "");
		go_add(go.rows, GO_NOTE, "", "This closes every window. Save your work first.", "");
		go_add(go.rows, GO_CANCEL, "cancel", "Cancel", "");
		go_add(go.rows, GO_CONFIRM, "confirm", go_jstr(item, "label"), "");
	} else if (searching) {
		go_add_found(go.rows, query);
	} else {
		if (go.section && strcmp(route, go.section)) {
			g_autofree char *path = go_path(route);
			go_add(go.rows, GO_BACK, go.section, *path ? path : "Back", "")->glyph = g_strdup("‹");
		}
		go_fill_section(route);
	}
	go.selected = GO_UNSET;
	for (size_t i = 0; i < go.rows->len && go.selected == GO_UNSET; i++) {
		struct go_row *row = go_at(go.rows, i);
		if (go_can_pick(row) && (keep ? !strcmp(row->id, keep) : searching || go.confirm))
			go.selected = i;
	}
	if (go.selected == GO_UNSET && keep && (searching || go.confirm))
		for (size_t i = 0; i < go.rows->len && go.selected == GO_UNSET; i++)
			if (go_can_pick(go_at(go.rows, i)))
				go.selected = i;
	go.hover = go.side_hover = GO_UNSET;
	if (searching || go.confirm)
		go.on_side = false;
	if (old)
		g_ptr_array_unref(old);

	int height = 0;
	for (size_t i = 0; i < go.rows->len; i++)
		height += go_row_height(go_at(go.rows, i));
	atom_min_size(go.list, 0, height);
	atom_min_size(go.side, GO_RAIL_W, (int)go.side_rows->len * GO_ROW_H);
	go_redraw();
}

/* Forget the selection as well: this is another list. */
static void go_restart(void)
{
	go.selected = GO_UNSET;
	go.read = 0;
	if (go.rows)
		g_ptr_array_set_size(go.rows, 0);
	go_rebuild_internal();
	go_show_selected();
}

static void go_clear_query(void)
{
	go.busy = true;
	if (go.target.search && *go.target.search)
		atom_entry_text_set(*go.target.search, "");
	go.busy = false;
	g_clear_pointer(&go.query, g_free);
}

static const char *go_section_of(const char *route)
{
	tam_jtree *menu_data = go_catalog_rows();
	while (strchr(route, '.'))
		route = go_jstr(go_member(menu_data, route), "parent");
	return route;
}

static void go_end_management(void)
{
	quicklaunch_close();
	atom_visible_set(*go.target.scroller, true);
	atom_disabled_set(*go.target.search, false);
	atom_label_text_set(go.help, go_keys);
	atom_focus(*go.target.search);
	go.pointed = false;
	go.from = GO_UNSET;
}

static void go_navigate(const char *route)
{
	if (!go.open)
		return;
	/* The caller's string may be the section or route replaced below. */
	g_autofree char *asked = g_strdup(route ? route : "");
	if (quicklaunch_active())
		go_end_management();
	route = asked;
	tam_jtree *menu_data = go_catalog_rows();
	const char *target = go_jstr(go_member(menu_data, route), "target");
	if (*target)
		route = target;
	const char *section = go_section_of(route);
	if (!*section || !strcmp(section, "root") || !strcmp(section, "start"))
		section = route = menu_data ? "quicklaunch" : "apps";
	char *copy = g_strdup(section);
	g_free(go.section);
	go.section = copy;
	char *next = g_strdup(route);
	g_free(*go.target.route);
	*go.target.route = next;
	g_clear_pointer(&go.confirm, g_free);
	go_clear_query();
	menu_runtime_provider(strcmp(next, "about") == 0 ? "about" :
		go_jstr(go_member(menu_data, next), "provider"), true);
	go_restart();
	if (go.target.search && *go.target.search)
		atom_focus(*go.target.search);
}

static void go_manage_quicklaunch(void)
{
	if (quicklaunch_active())
		return;
	go.on_side = false;
	go_repeat_stop();
	go_navigate("quicklaunch");
	if (quicklaunch_open(go.right, go_end_management)) {
		atom_visible_set(*go.target.scroller, false);
		atom_disabled_set(*go.target.search, true);
		atom_label_text_set(go.help, "Tab moves. Enter activates. Alt+Up/Down reorders. Esc goes back.");
	}
}

/* ------------------------------------------------------ picking and keys */

static bool go_is_capture(const char *id)
{
	return tam_jtree_get_boolean(go_member(go_member(go_catalog_rows(), id), "capture"));
}

static void go_launch_desktop(const char *id)
{
	if (!app_launch(id, g_getenv("TAM_PANE_SOCKET") != NULL))
		g_printerr("tam-dock: launch: cannot start %s\n", id);
	go_host.close_menu();
}

static void go_pick(const struct go_row *row)
{
	if (!go_can_pick(row))
		return;
	g_autofree char *id = g_strdup(row->id);
	tam_jtree *item = go_member(go_catalog_rows(), id);
	switch (row->kind) {
	case GO_PROGRAM:
		go_launch_desktop(id);
		break;
	case GO_COMMAND:
		go_host.run_action(id, false);
		break;
	case GO_ACTION:
		if (strcmp(id, "about") == 0) { /* found by a search: a section here */
			go_navigate(id);
		} else if (*go_jstr(item, "program")) {
			go_host.run_program(item);
		} else if (*go_jstr(item, "desktop")) {
			go_launch_desktop(go_jstr(item, "desktop"));
		} else if (go_needs_answer(id)) {
			go_clear_query();
			g_free(go.confirm);
			go.confirm = g_steal_pointer(&id);
			go_restart();
			if (go.target.search && *go.target.search)
				atom_focus(*go.target.search);
		} else {
			go_host.run_action(go_jstr(item, "action"),
				go_is_capture(id));
		}
		break;
	case GO_CONFIRM:
		go_host.run_action(go_jstr(go_member(go_catalog_rows(), go.confirm), "action"),
			go_is_capture(go.confirm));
		break;
	case GO_CANCEL:
		g_clear_pointer(&go.confirm, g_free);
		go_restart();
		break;
	default:
		go_navigate(id);
	}
}

/* Up one step. False when there is nowhere to go but out. */
static bool go_up(void)
{
	if (go.confirm) {
		g_clear_pointer(&go.confirm, g_free);
		go_restart();
		return true;
	}
	if (go.query && *go.query) {
		go_clear_query();
		go_restart();
		return true;
	}
	const char *home = go.section ? go.section : "quicklaunch";
	const char *route = (go.target.route && *go.target.route) ? *go.target.route : home;
	if (strcmp(route, home) == 0)
		return false;
	go_navigate(home);
	return true;
}

static void go_move_list(int by)
{
	size_t at = go.selected, last = GO_UNSET;
	if (!go.rows || !go.rows->len)
		return;
	if (at == GO_UNSET)
		at = by > 0 ? GO_UNSET : 0; /* one step down is the first row */
	for (int left = abs(by); left > 0;) {
		at = by > 0 ? at + 1 : at - 1;
		if (at >= go.rows->len)
			break;
		if (!go_can_pick(go_at(go.rows, at)))
			continue;
		last = at;
		left--;
	}
	if (last != GO_UNSET) {
		go.selected = last;
	} else if (go.selected == GO_UNSET && go.target.scroller && *go.target.scroller) {
		/* About has nothing to pick, so the keys scroll it. */
		int rest = -atom_geometry(*go.target.scroller).h;
		for (size_t i = 0; i < go.rows->len; i++)
			rest += go_row_height(go_at(go.rows, i));
		go.read = CLAMP(go.read + by * GO_FACT_H, 0, MAX(rest, 0));
	}
	go_redraw();
	go_show_selected();
}

/* The rail row of the section that is shown; past the end when none is. */
static size_t go_rail_at(void)
{
	size_t at = 0;
	while (go.section && go.side_rows && at < go.side_rows->len &&
	       strcmp(go_at(go.side_rows, at)->id, go.section))
		at++;
	return at;
}

/* Not after pointing: the rail must not scroll under the pointer. */
static void go_show_section(void)
{
	atom_scroller_region_show(go.side_scroller, 0, (int)go_rail_at() * GO_ROW_H, 1,
		GO_ROW_H);
}

static void go_move_rail(int by)
{
	if (!go.side_rows || !go.side_rows->len || !go.section)
		return;
	size_t at = go_rail_at() + (size_t)by;
	if (at >= go.side_rows->len)
		return;
	go_navigate(go_at(go.side_rows, at)->id);
	go_show_section();
}

/* Up, down and the page keys, also while they are held. */
static bool go_step(uint32_t code)
{
	int by = code == ATOM_KEY_UP ? -1 : code == ATOM_KEY_DOWN ? 1 :
		code == ATOM_KEY_PAGEUP ? -8 : code == ATOM_KEY_PAGEDOWN ? 8 : 0;
	if (!by)
		return false;
	if (go.on_side)
		go_move_rail(by < 0 ? -1 : 1);
	else
		go_move_list(by);
	return true;
}

static void go_repeat_stop(void)
{
	if (go.repeat_timer)
		atom_loop_timer_cancel(atom_main_loop(), go.repeat_timer);
	go.repeat_timer = 0;
	go.repeat_key = 0;
}

/* The toolkit does not repeat a key that a filter used. */
static bool go_repeat(void *data)
{
	(void)data;
	go.repeat_timer = 0;
	if (!go.open || !go.repeat_key)
		return false;
	go_step(go.repeat_key);
	go.repeat_timer = atom_loop_timer(atom_main_loop(), GO_REPEAT_MS, go_repeat, NULL);
	return false;
}

static bool go_key_filter(atom_widget *window, uint32_t code, unsigned mods,
	const char *keysym, bool pressed, void *data)
{
	go_host.popup_key_filter(window, code, mods, keysym, pressed, data);
	if (!go.open)
		return false;
	if (!pressed || code != go.repeat_key)
		go_repeat_stop();
	if (!pressed)
		return false;
	if (quicklaunch_active())
		return quicklaunch_key(code, mods);
	bool typed = go.query && *go.query;
	if (code == ATOM_KEY_TAB && (mods & ~(unsigned)ATOM_MOD_SHIFT) == 0) {
		bool back = mods & ATOM_MOD_SHIFT;
		if (!typed && !go.confirm) {
			go.on_side = !go.on_side;
			go_redraw();
		} else {
			go_move_list(back ? -1 : 1);
		}
		return true;
	}
	if (mods)
		return false;
	if (go_step(code)) {
		go.repeat_key = code;
		go.repeat_timer = atom_loop_timer(atom_main_loop(), GO_REPEAT_DELAY, go_repeat, NULL);
		return true;
	}
	struct go_row *row = go_at(go.rows, go.selected);
	switch (code) {
	case ATOM_KEY_ESC:
		return go_up();
	case ATOM_KEY_BACKSPACE:
		return !typed && go_up();
	case ATOM_KEY_ENTER:
	case ATOM_KEY_KPENTER:
		if (go.on_side) {
			if (g_strcmp0(go.section, "quicklaunch") == 0)
				go_manage_quicklaunch();
			else {
				go.on_side = false;
				go_move_list(1);
			}
		} else {
			go_pick(row);
		}
		return true;
	case ATOM_KEY_LEFT:
	case ATOM_KEY_RIGHT:
		if (typed || go.confirm)
			return false; /* the caret */
		if (go.on_side && code == ATOM_KEY_RIGHT) {
			go.on_side = false;
			if (go.selected == GO_UNSET)
				go_move_list(1);
		} else if (!go.on_side && code == ATOM_KEY_LEFT) {
			go.on_side = true;
		} else if (row && row->kind == GO_ROUTE) {
			go_pick(row);
			return true;
		}
		go_redraw();
		return true;
	default:
		return false;
	}
}

/* -------------------------------------------------------------- pointer */

static size_t go_hit(atom_widget *w, const struct atom_canvas_input *in)
{
	struct atom_rect area = atom_geometry(w);
	if (in->x < 0 || in->y < 0 || in->x >= area.w || in->y >= area.h)
		return GO_UNSET;
	if (w == go.side) {
		size_t i = (size_t)(in->y / atom_widget_px(w, GO_ROW_H));
		return go.side_rows && i < go.side_rows->len ? i : GO_UNSET;
	}
	int y = 0;
	for (size_t i = 0; go.rows && i < go.rows->len; i++) {
		y += go_row_height(go_at(go.rows, i));
		if (in->y < atom_widget_px(w, y))
			return go_can_pick(go_at(go.rows, i)) ? i : GO_UNSET;
	}
	return GO_UNSET;
}

/* The pointer is on its way from the shown section to the right side: at
 * least 2 across for every 5 up or down since it left that section's row,
 * and not turning back. Rows it crosses on the way are not chosen. */
static bool go_heading_right(const struct atom_canvas_input *in, bool back)
{
	struct go_row *from = go_at(go.side_rows, go.from);
	if (!from || !go.section || strcmp(from->id, go.section))
		return false;
	return dock_heading_right(go.from_x, go.from_y, in->x, in->y, back);
}

/* Pointing at a rail item shows its section, with no click. Only a pointer
 * that moved counts: a menu opened under a resting pointer keeps its route.
 * A typed search and a logout or reboot question stay as they are. */
static void go_point_rail(const struct atom_canvas_input *in, size_t at)
{
	if (in->type != ATOM_CANVAS_MOTION) {
		go.pointed = false;
		go.from = GO_UNSET;
		return;
	}
	bool moved = go.pointed && (in->x != go.x || in->y != go.y);
	bool back = go.pointed && in->x < go.x;
	go.pointed = true;
	go.x = in->x;
	go.y = in->y;
	if (at == GO_UNSET || quicklaunch_active() || go.confirm || (go.query && *go.query))
		return;
	const char *id = go_at(go.side_rows, at)->id;
	if (!go.section || strcmp(go.section, id)) {
		if (!moved || go_heading_right(in, back))
			return;
		go.on_side = false;
		go_navigate(id);
	}
	go.from = at;
	go.from_x = in->x;
	go.from_y = in->y;
}

static bool go_input(atom_widget *w, const struct atom_canvas_input *in, void *data)
{
	size_t *hover = data;
	static atom_widget *pressed;
	static size_t pressed_at;
	switch (in->type) {
	case ATOM_CANVAS_MOTION:
	case ATOM_CANVAS_LEAVE: {
		size_t at = in->type == ATOM_CANVAS_MOTION ? go_hit(w, in) : GO_UNSET;
		if (w == go.side)
			go_point_rail(in, at);
		if (at != *hover) {
			*hover = at;
			atom_canvas_cursor_set(w, at == GO_UNSET ? ATOM_CANVAS_CURSOR_DEFAULT :
				ATOM_CANVAS_CURSOR_POINTER);
			atom_canvas_redraw(w);
		}
		return true;
	}
	case ATOM_CANVAS_PRESS:
		pressed = in->button == ATOM_POINTER_LEFT ? w : NULL;
		pressed_at = go_hit(w, in);
		return true;
	case ATOM_CANVAS_RELEASE: {
		size_t at = go_hit(w, in);
		bool click = pressed == w && at == pressed_at && at != GO_UNSET && in->inside;
		pressed = NULL;
		/* Typing goes on after a click. */
		if (!quicklaunch_active() && go.target.search && *go.target.search)
			atom_focus(*go.target.search);
		if (!click)
			return true;
		if (w == go.side) {
			g_autofree char *section = g_strdup(go_at(go.side_rows, at)->id);
			if (!strcmp(section, "quicklaunch"))
				go_manage_quicklaunch();
			else
				go_navigate(section);
		} else {
			go_pick(go_at(go.rows, at));
		}
		return true;
	}
	default:
		return false;
	}
}

static atom_widget *go_canvas(atom_widget *parent, atom_canvas_draw_cb draw, size_t *hover)
{
	atom_widget *w = atom_canvas_add(parent, draw, NULL);
	atom_canvas_input_set(w, go_input, hover);
	atom_canvas_cursor_set(w, ATOM_CANVAS_CURSOR_DEFAULT);
	return w;
}

/* ----------------------------------------------------------- public API */

void go_menu_init(const struct go_menu_host *h)
{
	go_host = *h;
}

bool go_menu_active(void *owner)
{
	return go.open && (!owner || go.target.owner == owner);
}

bool go_menu_editing(void)
{
	return quicklaunch_active();
}

void go_menu_closed(void *owner)
{
	if (!go.open || (owner && go.target.owner != owner))
		return;
	go_repeat_stop();
	go.open = false;
	go.target = (struct go_menu_target){0};
	go.col = go.close_btn = go.list = go.side = go.side_scroller = NULL;
	go.right = go.help = NULL;
	g_clear_pointer(&go.section, g_free);
	g_clear_pointer(&go.confirm, g_free);
	g_clear_pointer(&go.query, g_free);
	go.on_side = go.pointed = false;
	go.selected = go.hover = go.side_hover = go.from = GO_UNSET;
}

void go_menu_rebuild(void *owner, const char *text)
{
	if (!go.open || go.target.owner != owner || go.busy)
		return;
	g_autofree char *folded = g_utf8_casefold(text ? text : "", -1);
	g_strstrip(folded);
	if (g_strcmp0(go.query ? go.query : "", folded)) {
		g_free(go.query);
		go.query = g_steal_pointer(&folded);
		g_clear_pointer(&go.confirm, g_free);
		go_restart();
	} else {
		go_rebuild_internal();
	}
}

static void go_close_clicked(atom_widget *button, void *data)
{
	(void)button;
	(void)data;
	go_host.close_menu();
}

void go_menu_open(const struct go_menu_target *target, const char *route)
{
	if (go.open && go.target.owner == target->owner &&
	    go.target.window == target->window &&
	    *target->body == go.col && go.col) {
		go_navigate(route);
		return;
	}
	if (go.open)
		go_menu_closed(go.target.owner);
	go.target = *target;
	go.open = true;
	atom_del(*target->body);
	go_load_apps();
	if (!go.side_rows)
		go.side_rows = g_ptr_array_new_with_free_func(go_row_free);

	atom_widget *col = atom_box_add(target->parent, ATOM_VERTICAL);
	*target->body = go.col = col;
	atom_expand(col, 1, 1);
	atom_box_padding_set(col, 8);
	atom_box_spacing_set(col, 6);

	atom_widget *hdr = atom_panel_header_add(col, go_close_clicked, NULL);
	if (hdr) {
		atom_widget *title = atom_label_add(hdr, "Program Launcher");
		if (title) {
			atom_style(title, "title");
			atom_expand(title, 1, 0);
		}
		go.close_btn = atom_panel_header_close_get(hdr);
	}

	*target->search = atom_entry_add(col);
	atom_style(*target->search, "search");
	atom_entry_placeholder_set(*target->search, "Type to find programs, actions and settings");
	atom_on(*target->search, ATOM_CHANGED, go_host.search_changed, target->owner);

	atom_widget *beside = atom_box_add(col, ATOM_HORIZONTAL);
	atom_box_padding_set(beside, 0);
	atom_box_spacing_set(beside, 8);
	atom_expand(beside, 1, 1);

	/* A short display scrolls the rail too, so that System stays in reach. */
	go.side_scroller = atom_scroller_add(beside);
	atom_expand(go.side_scroller, 0, 1);
	atom_min_size(go.side_scroller, GO_RAIL_W, 0);
	go.side = go_canvas(go.side_scroller, go_draw_side, &go.side_hover);
	atom_expand(go.side, 1, 0);
	atom_align(go.side, ATOM_FILL, ATOM_START);
	atom_separator_add(beside);

	go.right = atom_box_add(beside, ATOM_VERTICAL);
	atom_box_padding_set(go.right, 0);
	atom_box_spacing_set(go.right, 0);
	atom_expand(go.right, 1, 1);
	*target->scroller = atom_scroller_add(go.right);
	atom_expand(*target->scroller, 1, 1);
	go.list = go_canvas(*target->scroller, go_draw_list, &go.hover);
	atom_expand(go.list, 1, 0);
	atom_align(go.list, ATOM_FILL, ATOM_START);

	go.help = atom_label_add(col, go_keys);
	atom_style(go.help, "small");
	atom_win_key_filter_set(target->window, go_key_filter, target->owner);
	go_navigate(route);
	go_show_section();
}
