/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "clipboard-panel.h"
#include "clipboard-history.h"
#include "menu-control.h"

#include <atom/atom.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	CLIP_ROW_HEIGHT = 40,
	CLIP_PREVIEW_HEIGHT = 136,
	CLIP_PREVIEW_TEXT_MAX = 600,
	CLIP_PASTE_POLL_MS = 25,
	CLIP_PASTE_MAX_ATTEMPTS = 14,
	CLIP_MAX_WINDOWS = 128,
};

enum clipboard_tab {
	CLIP_TAB_ALL = 0,
	CLIP_TAB_DATA,
	CLIP_TAB_FILES,
	CLIP_TAB_WINDOWS,
	CLIP_TAB_COUNT,
};

static const char *const TAB_LABELS[CLIP_TAB_COUNT] = {
	"All",
	"Data",
	"Files",
	"Windows",
};

enum clip_row_kind {
	CLIP_ROW_ENTRY = 0,
	CLIP_ROW_HELD_WINDOW,
	CLIP_ROW_LIVE_WINDOW,
};

struct clip_row {
	enum clip_row_kind kind;
	size_t index; /* store_index, held index, or live_windows index */
	char *glyph;
	char *label;
};

struct held_window {
	char id[32];
	char app_id[128];
	char title[256];
	uint32_t origin_tags;
	bool is_cut;
};

struct clipboard_panel_ui {
	atom_widget *root;
	atom_widget *window;
	atom_widget *tab_buttons[CLIP_TAB_COUNT];
	atom_widget *entry;
	atom_widget *count_label;
	atom_widget *confirm_label;
	atom_widget *empty_label;
	atom_widget *list;
	atom_widget *preview_box;
	atom_widget *preview_text;
	atom_widget *preview_canvas;
	atom_widget *footer;
	void (*close_cb)(void);
	char *target_win_id;
	bool target_is_terminal;
	bool updating_list;
	bool confirming_clear;
	GPtrArray *matches; /* struct clip_row * */
	struct dock_window_info live_windows[CLIP_MAX_WINDOWS];
	size_t live_count;
	char *thumb_path;
	GdkPixbuf *thumb_pixbuf;
};

struct pending_paste {
	char *target_win_id;
	bool is_terminal;
	int attempts;
	int timer_id;
};

static struct clipboard_panel_ui *open_panel;
static struct pending_paste pending_paste;
static enum clipboard_tab active_tab = CLIP_TAB_ALL;
static GPtrArray *held_windows; /* struct held_window * */

static void ensure_held_windows(void)
{
	if (!held_windows)
		held_windows = g_ptr_array_new_with_free_func(g_free);
}

static bool app_id_is_terminal(const char *app_id)
{
	if (!app_id || !*app_id)
		return false;
	static const char *const TERMINALS[] = {
		"Alacritty",
		"kitty",
		"com.mitchellh.ghostty",
		"foot",
		"org.codeberg.dnkl.foot",
		"wezterm",
		"tam-last",
	};
	for (size_t i = 0; i < G_N_ELEMENTS(TERMINALS); i++) {
		if (strcmp(app_id, TERMINALS[i]) == 0)
			return true;
	}
	return g_str_has_prefix(app_id, "org.tamlinux.") || g_str_has_prefix(app_id, "TUI.");
}

static char *format_tags(uint32_t tags, const char *swallowed_by)
{
	if (tags == 0) {
		if (swallowed_by && *swallowed_by)
			return g_strdup("tag 0 · swallowed");
		return g_strdup("tag 0");
	}
	GString *s = g_string_new("tag ");
	bool first = true;
	for (unsigned int bit = 0; bit < 9; bit++) {
		if (tags & (1u << bit)) {
			if (!first)
				g_string_append_c(s, ',');
			g_string_append_printf(s, "%u", bit + 1);
			first = false;
		}
	}
	return g_string_free(s, FALSE);
}

static const char *window_display_name(const char *title, const char *app_id, const char *id)
{
	if (title && *title)
		return title;
	if (app_id && *app_id)
		return app_id;
	return id ? id : "window";
}

static void refresh_windows(struct clipboard_panel_ui *ui)
{
	if (!ui)
		return;
	ensure_held_windows();
	ui->live_count = dock_compositor_list_windows(ui->live_windows, CLIP_MAX_WINDOWS);
	/* Prune held windows that have closed. */
	for (guint i = 0; i < held_windows->len; ) {
		struct held_window *hw = g_ptr_array_index(held_windows, i);
		bool alive = false;
		for (size_t j = 0; j < ui->live_count; j++) {
			if (strcmp(ui->live_windows[j].id, hw->id) == 0) {
				g_strlcpy(hw->app_id, ui->live_windows[j].app_id, sizeof(hw->app_id));
				g_strlcpy(hw->title, ui->live_windows[j].title, sizeof(hw->title));
				hw->origin_tags = ui->live_windows[j].tags;
				alive = true;
				break;
			}
		}
		if (alive)
			i++;
		else
			g_ptr_array_remove_index(held_windows, i);
	}
}

static void hold_window(const struct dock_window_info *info, bool is_cut)
{
	if (!info || !info->id[0])
		return;
	ensure_held_windows();
	for (guint i = 0; i < held_windows->len; i++) {
		struct held_window *old = g_ptr_array_index(held_windows, i);
		if (strcmp(old->id, info->id) == 0) {
			g_ptr_array_remove_index(held_windows, i);
			break;
		}
	}
	struct held_window *hw = g_new0(struct held_window, 1);
	g_strlcpy(hw->id, info->id, sizeof(hw->id));
	g_strlcpy(hw->app_id, info->app_id, sizeof(hw->app_id));
	g_strlcpy(hw->title, info->title, sizeof(hw->title));
	hw->origin_tags = info->tags;
	hw->is_cut = is_cut;
	g_ptr_array_insert(held_windows, 0, hw);
}

static void cancel_pending_paste(void)
{
	if (pending_paste.timer_id) {
		atom_loop_timer_cancel(atom_main_loop(), pending_paste.timer_id);
		pending_paste.timer_id = 0;
	}
	g_clear_pointer(&pending_paste.target_win_id, g_free);
	pending_paste.attempts = 0;
	pending_paste.is_terminal = false;
}

static bool poll_paste_target(void *data)
{
	(void)data;
	pending_paste.attempts++;
	char cur_id[64] = "";
	char cur_app[128] = "";
	bool has_focus = dock_compositor_focused_window(cur_id, sizeof(cur_id),
		cur_app, sizeof(cur_app));

	bool ready = false;
	if (pending_paste.target_win_id && *pending_paste.target_win_id) {
		if (has_focus && strcmp(cur_id, pending_paste.target_win_id) == 0)
			ready = true;
	} else if (has_focus && pending_paste.attempts >= 2) {
		pending_paste.is_terminal = app_id_is_terminal(cur_app);
		ready = true;
	}

	if (ready) {
		dock_compositor_send_key(pending_paste.is_terminal ? "Ctrl+Shift+v" : "Ctrl+v");
		pending_paste.timer_id = 0;
		cancel_pending_paste();
		return false;
	}
	if (pending_paste.attempts >= CLIP_PASTE_MAX_ATTEMPTS) {
		pending_paste.timer_id = 0;
		cancel_pending_paste();
		return false;
	}
	return true;
}

static void schedule_paste_after_close(const char *target_win_id, bool is_terminal)
{
	cancel_pending_paste();
	pending_paste.target_win_id = (target_win_id && *target_win_id)
		? g_strdup(target_win_id) : NULL;
	pending_paste.is_terminal = is_terminal;
	pending_paste.attempts = 0;
	pending_paste.timer_id = atom_loop_timer(atom_main_loop(), CLIP_PASTE_POLL_MS,
		poll_paste_target, NULL);
}

static void clip_row_free(void *data)
{
	struct clip_row *r = data;
	if (!r)
		return;
	g_free(r->glyph);
	g_free(r->label);
	g_free(r);
}

static const struct clip_row *selected_row(struct clipboard_panel_ui *ui)
{
	if (!ui || !ui->matches || ui->matches->len == 0)
		return NULL;
	size_t idx = atom_list_selected_get(ui->list);
	if (idx >= ui->matches->len)
		idx = 0;
	return g_ptr_array_index(ui->matches, idx);
}

static void draw_image_preview(atom_widget *canvas, struct atom_surface *dst,
	struct atom_rect r, void *data)
{
	(void)canvas;
	struct clipboard_panel_ui *ui = data;
	if (!ui || !ui->thumb_pixbuf || !dst || !dst->px || r.w <= 0 || r.h <= 0)
		return;

	int pw = gdk_pixbuf_get_width(ui->thumb_pixbuf);
	int ph = gdk_pixbuf_get_height(ui->thumb_pixbuf);
	if (pw <= 0 || ph <= 0)
		return;

	GdkPixbuf *scaled = NULL;
	GdkPixbuf *src = ui->thumb_pixbuf;
	if (pw > r.w || ph > r.h) {
		double sx = (double)r.w / (double)pw;
		double sy = (double)r.h / (double)ph;
		double s = sx < sy ? sx : sy;
		int nw = MAX(1, (int)(pw * s));
		int nh = MAX(1, (int)(ph * s));
		scaled = gdk_pixbuf_scale_simple(ui->thumb_pixbuf, nw, nh, GDK_INTERP_BILINEAR);
		if (scaled) {
			src = scaled;
			pw = nw;
			ph = nh;
		}
	}

	int ox = r.x + (r.w - pw) / 2;
	int oy = r.y + (r.h - ph) / 2;
	int n_ch = gdk_pixbuf_get_n_channels(src);
	int rowstride = gdk_pixbuf_get_rowstride(src);
	bool has_alpha = gdk_pixbuf_get_has_alpha(src);
	const guchar *pixels = gdk_pixbuf_read_pixels(src);

	for (int y = 0; y < ph; y++) {
		int dy = oy + y;
		if (dy < dst->clip.y || dy >= dst->clip.y + dst->clip.h)
			continue;
		const guchar *srow = pixels + y * rowstride;
		uint32_t *drow = dst->px + (size_t)dy * (size_t)dst->stride;
		for (int x = 0; x < pw; x++) {
			int dx = ox + x;
			if (dx < dst->clip.x || dx >= dst->clip.x + dst->clip.w)
				continue;
			const guchar *sp = srow + x * n_ch;
			uint32_t sr = sp[0], sg = sp[1], sb = sp[2];
			if (!has_alpha || sp[3] == 255) {
				drow[dx] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
			} else if (sp[3] > 0) {
				uint32_t a = sp[3];
				uint32_t inv = 255u - a;
				uint32_t bg = drow[dx];
				uint32_t br = (bg >> 16) & 0xFFu;
				uint32_t bg_g = (bg >> 8) & 0xFFu;
				uint32_t bb = bg & 0xFFu;
				uint32_t or_ = (sr * a + br * inv) / 255u;
				uint32_t og = (sg * a + bg_g * inv) / 255u;
				uint32_t ob = (sb * a + bb * inv) / 255u;
				drow[dx] = 0xFF000000u | (or_ << 16) | (og << 8) | ob;
			}
		}
	}

	if (scaled)
		g_object_unref(scaled);
}

static void update_preview(struct clipboard_panel_ui *ui)
{
	if (!ui)
		return;
	const struct clip_row *row = selected_row(ui);
	if (!row) {
		atom_visible_set(ui->preview_box, false);
		return;
	}
	atom_visible_set(ui->preview_box, true);

	if (row->kind == CLIP_ROW_HELD_WINDOW) {
		atom_visible_set(ui->preview_canvas, false);
		atom_visible_set(ui->preview_text, true);
		ensure_held_windows();
		if (row->index >= held_windows->len) {
			atom_label_text_set(ui->preview_text, "");
			return;
		}
		const struct held_window *hw = g_ptr_array_index(held_windows, row->index);
		g_autofree char *tags = format_tags(hw->origin_tags, NULL);
		g_autofree char *txt = g_strdup_printf(
			"%s window (Ctrl+V pastes to current tag, Alt+1–9 pastes to tag)\n"
			"%s\napp_id: %s  ·  id: %s  ·  from: %s",
			hw->is_cut ? "Cut (move)" : "Copy (add tag)",
			window_display_name(hw->title, hw->app_id, hw->id),
			hw->app_id[0] ? hw->app_id : "-",
			hw->id,
			tags);
		atom_label_text_set(ui->preview_text, txt);
		return;
	}

	if (row->kind == CLIP_ROW_LIVE_WINDOW) {
		atom_visible_set(ui->preview_canvas, false);
		atom_visible_set(ui->preview_text, true);
		if (row->index >= ui->live_count) {
			atom_label_text_set(ui->preview_text, "");
			return;
		}
		const struct dock_window_info *w = &ui->live_windows[row->index];
		g_autofree char *tags = format_tags(w->tags, w->swallowed_by);
		g_autofree char *swallow = w->swallowed_by[0]
			? g_strdup_printf("\nSwallowed by %s — pasting to a visible tag unswallows it.",
				w->swallowed_by)
			: g_strdup("");
		g_autofree char *txt = g_strdup_printf(
			"%s\napp_id: %s  ·  id: %s  ·  %s  ·  %s%s%s%s",
			window_display_name(w->title, w->app_id, w->id),
			w->app_id[0] ? w->app_id : "-",
			w->id,
			w->monitor[0] ? w->monitor : "-",
			tags,
			w->floating ? "  ·  floating" : "",
			w->fullscreen ? "  ·  fullscreen" : "",
			swallow);
		atom_label_text_set(ui->preview_text, txt);
		return;
	}

	const struct clipboard_entry *e = clipboard_store_get(clipboard_history_store(), row->index);
	if (!e) {
		atom_visible_set(ui->preview_box, false);
		return;
	}

	if (e->kind == CLIPBOARD_IMAGE && e->path) {
		if (g_strcmp0(ui->thumb_path, e->path) != 0) {
			g_clear_pointer(&ui->thumb_path, g_free);
			g_clear_object(&ui->thumb_pixbuf);
			ui->thumb_path = g_strdup(e->path);
			ui->thumb_pixbuf = gdk_pixbuf_new_from_file_at_scale(
				e->path, 560, CLIP_PREVIEW_HEIGHT * 2, TRUE, NULL);
		}
		if (ui->thumb_pixbuf) {
			atom_visible_set(ui->preview_canvas, true);
			atom_visible_set(ui->preview_text, false);
			atom_canvas_redraw(ui->preview_canvas);
			return;
		}
		g_autofree char *meta = clipboard_entry_preview(e);
		atom_label_text_set(ui->preview_text, meta);
		atom_visible_set(ui->preview_canvas, false);
		atom_visible_set(ui->preview_text, true);
		return;
	}

	atom_visible_set(ui->preview_canvas, false);
	atom_visible_set(ui->preview_text, true);
	g_autofree char *full = clipboard_entry_full_text(e);
	size_t len = strlen(full);
	if (len > CLIP_PREVIEW_TEXT_MAX) {
		const char *end = full + CLIP_PREVIEW_TEXT_MAX;
		while (end > full && (*end & 0xC0) == 0x80)
			end--;
		g_autofree char *trunc = g_strndup(full, (gsize)(end - full));
		g_autofree char *with_dots = g_strconcat(trunc, "…", NULL);
		atom_label_text_set(ui->preview_text, with_dots);
	} else {
		atom_label_text_set(ui->preview_text, full);
	}
}

static void row_build(atom_widget *row, void *data)
{
	(void)data;
	atom_widget *glyph = atom_label_add(row, "");
	atom_style(glyph, "muted");
	atom_widget *label = atom_label_add(row, "");
	atom_expand(label, 1, 0);
	atom_data_set(row, glyph);
	atom_data_set(glyph, label);
}

static void row_fill(atom_widget *row, size_t index, void *data)
{
	struct clipboard_panel_ui *ui = data;
	if (!ui || index >= ui->matches->len)
		return;
	struct clip_row *item = g_ptr_array_index(ui->matches, index);
	atom_widget *glyph = atom_data_get(row);
	atom_widget *label = atom_data_get(glyph);
	atom_label_text_set(glyph, item->glyph);
	atom_visible_set(glyph, item->glyph && *item->glyph);
	atom_label_text_set(label, item->label);
}

static void select_index(struct clipboard_panel_ui *ui, size_t index)
{
	if (!ui || !ui->list)
		return;
	ui->updating_list = true;
	atom_list_selected_set(ui->list, index);
	ui->updating_list = false;
	update_preview(ui);
}

static void update_tab_chrome(struct clipboard_panel_ui *ui)
{
	if (!ui)
		return;
	for (int i = 0; i < CLIP_TAB_COUNT; i++) {
		if (ui->tab_buttons[i])
			atom_style(ui->tab_buttons[i], i == (int)active_tab ? "accent" : "flat");
	}
	if (ui->entry) {
		const char *ph = (active_tab == CLIP_TAB_WINDOWS)
			? "Filter windows (title, app, tag 0, swallowed)…"
			: (active_tab == CLIP_TAB_FILES)
				? "Search copied/cut files and symlinks…"
				: (active_tab == CLIP_TAB_DATA)
					? "Search text and images…"
					: "Search clipboard history…";
		atom_entry_placeholder_set(ui->entry, ph);
	}
	if (ui->footer) {
		const char *hint = (active_tab == CLIP_TAB_WINDOWS)
			? "Ctrl+X Cut  ·  Ctrl+C Copy  ·  Ctrl+V Paste  ·  Alt+1–9 Tag  ·  Del Drop  ·  Tab View"
			: "Enter Paste  ·  Shift+Enter Copy  ·  Alt+Enter Open  ·  Del Remove  ·  Shift+Del Clear  ·  Tab View";
		atom_label_text_set(ui->footer, hint);
	}
}

static void set_confirm_clear(struct clipboard_panel_ui *ui, bool show)
{
	if (!ui)
		return;
	ui->confirming_clear = show;
	if (show) {
		size_t total = clipboard_store_count(clipboard_history_store());
		g_autofree char *msg = g_strdup_printf(
			"Clear all %zu clipboard items? Press Enter to confirm or Esc to cancel.",
			total);
		atom_label_text_set(ui->confirm_label, msg);
	}
	atom_visible_set(ui->confirm_label, show);
}

static bool window_matches_query(const char *title, const char *app_id, const char *monitor,
	uint32_t tags, const char *swallowed_by, const char *extra, const char *folded_query)
{
	if (!folded_query || !*folded_query)
		return true;
	g_autofree char *tag_s = format_tags(tags, swallowed_by);
	g_autofree char *hay = g_strdup_printf("%s %s %s %s %s",
		title ? title : "",
		app_id ? app_id : "",
		monitor ? monitor : "",
		tag_s,
		extra ? extra : "");
	g_autofree char *folded = g_utf8_casefold(hay, -1);
	return strstr(folded, folded_query) != NULL;
}

static void append_held_windows(struct clipboard_panel_ui *ui, const char *folded)
{
	ensure_held_windows();
	for (guint i = 0; i < held_windows->len; i++) {
		const struct held_window *hw = g_ptr_array_index(held_windows, i);
		if (!window_matches_query(hw->title, hw->app_id, "", hw->origin_tags, NULL,
				hw->is_cut ? "window cut move held" : "window copy held", folded))
			continue;
		struct clip_row *r = g_new0(struct clip_row, 1);
		r->kind = CLIP_ROW_HELD_WINDOW;
		r->index = i;
		r->glyph = g_strdup(hw->is_cut ? "󰆐 " : "󰆏 ");
		g_autofree char *tags = format_tags(hw->origin_tags, NULL);
		r->label = g_strdup_printf("[%s] %s (%s)",
			hw->is_cut ? "CUT" : "COPY",
			window_display_name(hw->title, hw->app_id, hw->id),
			tags);
		g_ptr_array_add(ui->matches, r);
	}
}

static void rebuild_matches(struct clipboard_panel_ui *ui, size_t keep_index)
{
	if (!ui)
		return;
	struct clipboard_store *store = clipboard_history_store();
	size_t total_entries = clipboard_store_count(store);
	const char *raw_query = ui->entry ? atom_entry_text_get(ui->entry) : "";
	g_autofree char *folded = g_utf8_casefold(raw_query ? raw_query : "", -1);
	g_strstrip(folded);

	g_ptr_array_set_size(ui->matches, 0);
	size_t tab_total = 0;

	if (active_tab == CLIP_TAB_ALL || active_tab == CLIP_TAB_WINDOWS) {
		ensure_held_windows();
		tab_total += held_windows->len;
		append_held_windows(ui, folded);
	}

	if (active_tab == CLIP_TAB_WINDOWS) {
		tab_total += ui->live_count;
		/* Show tag-0 / swallowed windows first so they are easy to spot. */
		for (int pass = 0; pass < 2; pass++) {
			for (size_t i = 0; i < ui->live_count; i++) {
				const struct dock_window_info *w = &ui->live_windows[i];
				bool is_tag0 = (w->tags == 0);
				if ((pass == 0) != is_tag0)
					continue;
				if (!window_matches_query(w->title, w->app_id, w->monitor,
						w->tags, w->swallowed_by, "window", folded))
					continue;
				struct clip_row *r = g_new0(struct clip_row, 1);
				r->kind = CLIP_ROW_LIVE_WINDOW;
				r->index = i;
				r->glyph = g_strdup(is_tag0 ? "󰘔 " : "󰖯 ");
				g_autofree char *tags = format_tags(w->tags, w->swallowed_by);
				r->label = g_strdup_printf("%s  ·  %s",
					window_display_name(w->title, w->app_id, w->id), tags);
				g_ptr_array_add(ui->matches, r);
			}
		}
	} else {
		for (size_t i = 0; i < total_entries; i++) {
			const struct clipboard_entry *e = clipboard_store_get(store, i);
			bool is_file = clipboard_entry_is_file_list(e);
			if (active_tab == CLIP_TAB_DATA && is_file)
				continue;
			if (active_tab == CLIP_TAB_FILES && !is_file)
				continue;
			tab_total++;
			if (!clipboard_entry_matches(e, folded))
				continue;
			struct clip_row *r = g_new0(struct clip_row, 1);
			r->kind = CLIP_ROW_ENTRY;
			r->index = i;
			if (e->kind == CLIPBOARD_IMAGE)
				r->glyph = g_strdup("󰋩 ");
			else if (clipboard_entry_is_single_symlink(e))
				r->glyph = g_strdup("󰌷 ");
			else if (is_file)
				r->glyph = g_strdup("󰈔 ");
			else
				r->glyph = g_strdup("");
			r->label = clipboard_entry_preview(e);
			g_ptr_array_add(ui->matches, r);
		}
	}

	g_autofree char *count_txt = (*folded)
		? g_strdup_printf("%u / %zu", ui->matches->len, tab_total)
		: g_strdup_printf("%zu %s", tab_total, tab_total == 1 ? "item" : "items");
	atom_label_text_set(ui->count_label, count_txt);

	bool empty = ui->matches->len == 0;
	atom_visible_set(ui->empty_label, empty);
	if (empty) {
		const char *msg = "No items match your filter.";
		if (tab_total == 0) {
			if (active_tab == CLIP_TAB_WINDOWS)
				msg = "No open windows reported by tam-pane.";
			else if (active_tab == CLIP_TAB_FILES)
				msg = "No copied or cut files yet. Copy or cut in tam-file.";
			else if (active_tab == CLIP_TAB_DATA)
				msg = "No text or images yet. Copy text or a screenshot with Meta+C.";
			else
				msg = "Clipboard history is empty. Copy text, images, or files.";
		}
		atom_label_text_set(ui->empty_label, msg);
	}
	atom_visible_set(ui->list, !empty);

	ui->updating_list = true;
	atom_list_count_set(ui->list, ui->matches->len);
	ui->updating_list = false;

	if (!empty) {
		size_t target = keep_index < ui->matches->len ? keep_index : ui->matches->len - 1;
		select_index(ui, target);
	} else {
		update_preview(ui);
	}
}

static void switch_tab(struct clipboard_panel_ui *ui, enum clipboard_tab tab)
{
	if (!ui)
		return;
	active_tab = tab;
	set_confirm_clear(ui, false);
	if (tab == CLIP_TAB_ALL || tab == CLIP_TAB_WINDOWS)
		refresh_windows(ui);
	update_tab_chrome(ui);
	rebuild_matches(ui, 0);
	if (ui->entry)
		atom_focus(ui->entry);
}

static void on_tab_clicked(atom_widget *button, void *data)
{
	struct clipboard_panel_ui *ui = data;
	if (!ui)
		return;
	for (int i = 0; i < CLIP_TAB_COUNT; i++) {
		if (ui->tab_buttons[i] == button) {
			switch_tab(ui, (enum clipboard_tab)i);
			return;
		}
	}
}

static void on_close_clicked(atom_widget *button, void *data)
{
	(void)button;
	struct clipboard_panel_ui *ui = data;
	if (ui && ui->close_cb)
		ui->close_cb();
}

static void on_filter_changed(atom_widget *entry, void *data)
{
	(void)entry;
	struct clipboard_panel_ui *ui = data;
	if (!ui)
		return;
	set_confirm_clear(ui, false);
	rebuild_matches(ui, 0);
}

static void paste_windows_to_tag(struct clipboard_panel_ui *ui, unsigned int target_tag)
{
	if (!ui)
		return;
	ensure_held_windows();
	if (target_tag == 0 && !dock_compositor_focused_tag(NULL, 0, &target_tag))
		target_tag = 1;
	if (target_tag < 1 || target_tag > 9)
		return;
	if (held_windows->len == 0)
		return;
	for (guint i = 0; i < held_windows->len; ) {
		struct held_window *hw = g_ptr_array_index(held_windows, i);
		bool ok = dock_compositor_window_tag(hw->id, target_tag, hw->is_cut);
		if (ok && hw->is_cut) {
			g_ptr_array_remove_index(held_windows, i);
			continue;
		}
		i++;
	}
	refresh_windows(ui);
	rebuild_matches(ui, 0);
}

static void activate_selected(struct clipboard_panel_ui *ui, bool paste_after)
{
	const struct clip_row *row = selected_row(ui);
	if (!row)
		return;
	if (row->kind == CLIP_ROW_HELD_WINDOW) {
		paste_windows_to_tag(ui, 0);
		return;
	}
	if (row->kind == CLIP_ROW_LIVE_WINDOW) {
		if (row->index < ui->live_count) {
			hold_window(&ui->live_windows[row->index], true);
			rebuild_matches(ui, atom_list_selected_get(ui->list));
		}
		return;
	}
	size_t store_idx = row->index;
	g_autofree char *target_id = g_strdup(ui->target_win_id);
	bool is_term = ui->target_is_terminal;
	void (*close_cb)(void) = ui->close_cb;

	if (!clipboard_history_copy_entry(store_idx))
		return;
	if (close_cb)
		close_cb();
	if (paste_after)
		schedule_paste_after_close(target_id, is_term);
}

static void on_list_selected(atom_widget *list, void *data)
{
	(void)list;
	struct clipboard_panel_ui *ui = data;
	if (!ui || ui->updating_list)
		return;
	activate_selected(ui, true);
}

static bool hold_selected_window(struct clipboard_panel_ui *ui, bool is_cut)
{
	const struct clip_row *row = selected_row(ui);
	if (!row)
		return false;
	if (row->kind == CLIP_ROW_LIVE_WINDOW && row->index < ui->live_count) {
		hold_window(&ui->live_windows[row->index], is_cut);
		rebuild_matches(ui, 0);
		return true;
	}
	if (row->kind == CLIP_ROW_HELD_WINDOW) {
		ensure_held_windows();
		if (row->index < held_windows->len) {
			struct held_window *hw = g_ptr_array_index(held_windows, row->index);
			hw->is_cut = is_cut;
			rebuild_matches(ui, row->index);
			return true;
		}
	}
	return false;
}

static unsigned int alt_digit_tag(uint32_t code)
{
	if (code >= ATOM_KEY_1 && code <= ATOM_KEY_9)
		return (unsigned int)(code - ATOM_KEY_1 + 1);
	return 0;
}

static bool on_panel_key(atom_widget *win, uint32_t code, unsigned mods,
	const char *keysym, bool pressed, void *data)
{
	(void)win;
	(void)keysym;
	struct clipboard_panel_ui *ui = data;
	if (!pressed || !ui)
		return false;

	if (code == ATOM_KEY_ESC && mods == 0) {
		if (ui->confirming_clear) {
			set_confirm_clear(ui, false);
			return true;
		}
		const char *txt = atom_entry_text_get(ui->entry);
		if (txt && *txt) {
			atom_entry_text_set(ui->entry, "");
			rebuild_matches(ui, 0);
			return true;
		}
		if (ui->close_cb)
			ui->close_cb();
		return true;
	}

	if (code == ATOM_KEY_TAB && (mods == 0 || mods == ATOM_MOD_SHIFT)) {
		int dir = (mods == ATOM_MOD_SHIFT) ? -1 : 1;
		int next = ((int)active_tab + dir + CLIP_TAB_COUNT) % CLIP_TAB_COUNT;
		switch_tab(ui, (enum clipboard_tab)next);
		return true;
	}

	if (ui->confirming_clear) {
		if ((code == ATOM_KEY_ENTER || code == ATOM_KEY_KPENTER) && mods == 0) {
			struct clipboard_store *store = clipboard_history_store();
			clipboard_store_clear(store);
			clipboard_store_save(store);
			set_confirm_clear(ui, false);
			rebuild_matches(ui, 0);
			return true;
		}
		return false;
	}

	if (mods == ATOM_MOD_CTRL) {
		if (active_tab == CLIP_TAB_WINDOWS) {
			if (code == ATOM_KEY_X)
				return hold_selected_window(ui, true);
			if (code == ATOM_KEY_C)
				return hold_selected_window(ui, false);
			if (code == ATOM_KEY_V) {
				ensure_held_windows();
				if (held_windows->len > 0) {
					paste_windows_to_tag(ui, 0);
					return true;
				}
			}
		} else if (active_tab == CLIP_TAB_ALL && code == ATOM_KEY_V) {
			ensure_held_windows();
			if (held_windows->len > 0) {
				paste_windows_to_tag(ui, 0);
				return true;
			}
		}
	}

	if (mods == ATOM_MOD_ALT) {
		unsigned int tag = alt_digit_tag(code);
		if (tag > 0) {
			if (active_tab == CLIP_TAB_WINDOWS) {
				ensure_held_windows();
				if (held_windows->len == 0) {
					const struct clip_row *row = selected_row(ui);
					if (row && row->kind == CLIP_ROW_LIVE_WINDOW && row->index < ui->live_count)
						hold_window(&ui->live_windows[row->index], true);
				}
				paste_windows_to_tag(ui, tag);
				return true;
			}
			if (tag <= CLIP_TAB_COUNT) {
				switch_tab(ui, (enum clipboard_tab)(tag - 1));
				return true;
			}
		}
	}

	if (code == ATOM_KEY_ENTER || code == ATOM_KEY_KPENTER) {
		if (mods == 0) {
			activate_selected(ui, true);
			return true;
		}
		if (mods == ATOM_MOD_SHIFT) {
			activate_selected(ui, false);
			return true;
		}
		if (mods == ATOM_MOD_ALT) {
			const struct clip_row *row = selected_row(ui);
			if (row && row->kind == CLIP_ROW_ENTRY) {
				size_t idx = row->index;
				void (*close_cb)(void) = ui->close_cb;
				clipboard_history_open_entry(idx);
				if (close_cb)
					close_cb();
			}
			return true;
		}
		return false;
	}

	if (code == ATOM_KEY_DELETE) {
		if (mods == ATOM_MOD_SHIFT && active_tab != CLIP_TAB_WINDOWS) {
			if (clipboard_store_count(clipboard_history_store()) > 0)
				set_confirm_clear(ui, true);
			return true;
		}
		if (mods == 0) {
			const struct clip_row *row = selected_row(ui);
			if (!row)
				return true;
			size_t list_idx = atom_list_selected_get(ui->list);
			if (row->kind == CLIP_ROW_HELD_WINDOW) {
				ensure_held_windows();
				if (row->index < held_windows->len) {
					g_ptr_array_remove_index(held_windows, (guint)row->index);
					rebuild_matches(ui, list_idx);
				}
				return true;
			}
			if (row->kind == CLIP_ROW_ENTRY) {
				struct clipboard_store *store = clipboard_history_store();
				if (clipboard_store_remove(store, row->index)) {
					clipboard_store_save(store);
					rebuild_matches(ui, list_idx);
				}
				return true;
			}
			return true;
		}
		return false;
	}

	if (mods != 0 || ui->matches->len == 0)
		return false;

	int count = (int)ui->matches->len;
	size_t cur = atom_list_selected_get(ui->list);
	int selected = cur < ui->matches->len ? (int)cur : 0;
	switch (code) {
	case ATOM_KEY_UP:
		select_index(ui, (size_t)((selected - 1 + count) % count));
		return true;
	case ATOM_KEY_DOWN:
		select_index(ui, (size_t)((selected + 1) % count));
		return true;
	case ATOM_KEY_PAGEUP:
		select_index(ui, (size_t)MAX(0, selected - 6));
		return true;
	case ATOM_KEY_PAGEDOWN:
		select_index(ui, (size_t)MIN(count - 1, selected + 6));
		return true;
	case ATOM_KEY_HOME:
		if (!atom_focused(ui->entry) || *(atom_entry_text_get(ui->entry)) == '\0') {
			select_index(ui, 0);
			return true;
		}
		return false;
	case ATOM_KEY_END:
		if (!atom_focused(ui->entry) || *(atom_entry_text_get(ui->entry)) == '\0') {
			select_index(ui, (size_t)(count - 1));
			return true;
		}
		return false;
	default:
		return false;
	}
}

void clipboard_panel_close(void)
{
	if (!open_panel)
		return;
	struct clipboard_panel_ui *ui = open_panel;
	open_panel = NULL;
	g_clear_pointer(&ui->target_win_id, g_free);
	g_clear_pointer(&ui->thumb_path, g_free);
	g_clear_object(&ui->thumb_pixbuf);
	if (ui->matches)
		g_ptr_array_unref(ui->matches);
	g_free(ui);
}

void clipboard_panel_refresh(void)
{
	if (!open_panel)
		return;
	size_t cur = atom_list_selected_get(open_panel->list);
	rebuild_matches(open_panel, cur);
}

void clipboard_panel_shutdown(void)
{
	clipboard_panel_close();
	cancel_pending_paste();
	g_clear_pointer(&held_windows, g_ptr_array_unref);
}

bool clipboard_panel_show(atom_widget *parent, atom_widget *window,
	void (*close_cb)(void), const char *target_win_id, const char *target_app_id)
{
	clipboard_panel_close();
	ensure_held_windows();
	struct clipboard_panel_ui *ui = g_new0(struct clipboard_panel_ui, 1);
	ui->window = window;
	ui->close_cb = close_cb;
	ui->target_win_id = (target_win_id && *target_win_id) ? g_strdup(target_win_id) : NULL;
	ui->target_is_terminal = app_id_is_terminal(target_app_id);
	ui->matches = g_ptr_array_new_with_free_func(clip_row_free);

	atom_widget *root = atom_box_add(parent, ATOM_VERTICAL);
	if (!root) {
		g_ptr_array_unref(ui->matches);
		g_free(ui->target_win_id);
		g_free(ui);
		return false;
	}
	ui->root = root;
	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 12);
	atom_box_spacing_set(root, 8);

	/* Header: title + item count + standard right-aligned X close button */
	atom_widget *hdr = atom_panel_header_add(root, on_close_clicked, ui);
	if (!hdr) {
		open_panel = ui;
		clipboard_panel_close();
		return false;
	}
	atom_widget *title = atom_label_add(hdr, "Clipboard");
	atom_style(title, "title");
	atom_expand(title, 1, 0);
	ui->count_label = atom_label_add(hdr, "");
	atom_style(ui->count_label, "muted");

	/* Filter tabs: All · Data · Files · Windows */
	atom_widget *tabs = atom_box_add(root, ATOM_HORIZONTAL);
	atom_box_padding_set(tabs, 0);
	atom_box_spacing_set(tabs, 4);
	for (int i = 0; i < CLIP_TAB_COUNT; i++) {
		atom_widget *btn = atom_button_add(tabs, TAB_LABELS[i]);
		if (!btn || atom_on(btn, ATOM_CLICKED, on_tab_clicked, ui) != 0) {
			open_panel = ui;
			clipboard_panel_close();
			return false;
		}
		ui->tab_buttons[i] = btn;
	}

	/* Search input */
	ui->entry = atom_entry_add(root);
	if (!ui->entry || atom_on(ui->entry, ATOM_CHANGED, on_filter_changed, ui) != 0) {
		open_panel = ui;
		clipboard_panel_close();
		return false;
	}

	/* Inline clear-confirmation banner (hidden until Shift+Delete) */
	ui->confirm_label = atom_label_add(root, "");
	atom_label_wrap_set(ui->confirm_label, true);
	atom_visible_set(ui->confirm_label, false);

	/* Empty state message */
	ui->empty_label = atom_label_add(root, "");
	atom_style(ui->empty_label, "muted");
	atom_label_wrap_set(ui->empty_label, true);
	atom_visible_set(ui->empty_label, false);

	/* Scrollable history / windows list */
	ui->list = atom_list_add(root, CLIP_ROW_HEIGHT, row_build, row_fill, ui);
	if (!ui->list || atom_on(ui->list, ATOM_SELECTED, on_list_selected, ui) != 0) {
		open_panel = ui;
		clipboard_panel_close();
		return false;
	}
	atom_expand(ui->list, 1, 1);

	/* Preview box */
	ui->preview_box = atom_box_add(root, ATOM_VERTICAL);
	atom_style(ui->preview_box, "panel");
	atom_box_padding_set(ui->preview_box, 8);
	atom_min_size(ui->preview_box, 0, CLIP_PREVIEW_HEIGHT);

	ui->preview_text = atom_label_add(ui->preview_box, "");
	atom_label_wrap_set(ui->preview_text, true);
	atom_style(ui->preview_text, "muted");

	ui->preview_canvas = atom_canvas_add(ui->preview_box, draw_image_preview, ui);
	atom_min_size(ui->preview_canvas, 0, CLIP_PREVIEW_HEIGHT - 16);
	atom_expand(ui->preview_canvas, 1, 1);
	atom_visible_set(ui->preview_canvas, false);

	/* Footer shortcut hints */
	ui->footer = atom_label_add(root, "");
	atom_style(ui->footer, "muted");

	open_panel = ui;
	refresh_windows(ui);
	update_tab_chrome(ui);
	atom_win_key_filter_set(window, on_panel_key, ui);
	rebuild_matches(ui, 0);
	atom_focus(ui->entry);
	return true;
}
