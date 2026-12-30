/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kb-private.h"
#include "keyboard-widget.h"

struct kb_state kb;

static void update_results(void);
static void update_orphans(void);
static void update_summary_shortcuts(void);

static void binds_done(tam_exec_result_t *res, void *data)
{
	(void)data;
	g_clear_pointer(&kb.binds_job, tam_exec_finish);
	if (!res || !res->stdout_buf)
		return;
	g_autofree char *raw = g_strndup(res->stdout_buf, res->stdout_len);
	kb_parse_binds_text(raw);
	if (kb.open_panel) {
		update_results();
		update_orphans();
		if (kb.open_panel->canvas)
			atom_canvas_redraw(kb.open_panel->canvas);
	}
	update_summary_shortcuts();
}

static void fetch_binds(void)
{
	if (kb.binds_job)
		return;
	const char *fixture = g_getenv("TAMLINUX_KEYBOARD_BINDS_FIXTURE");
	if (fixture && *fixture) {
		g_autofree char *raw = NULL;
		if (g_file_get_contents(fixture, &raw, NULL, NULL) && raw)
			kb_parse_binds_text(raw);
		return;
	}
	static const char *const keys[] = {
		"HOME", "XDG_RUNTIME_DIR", "WAYLAND_DISPLAY", "TAM_PANE_SOCKET", NULL
	};
	g_auto(GStrv) env = dock_closed_env(keys);
	g_autofree char *pane = dock_tam_pane();
	GPtrArray *argv = g_ptr_array_new();
	for (size_t i = 0; env[i]; i++)
		g_ptr_array_add(argv, env[i]);
	g_ptr_array_add(argv, pane ? pane : "tam-pane");
	g_ptr_array_add(argv, "msg");
	g_ptr_array_add(argv, "binds");
	g_ptr_array_add(argv, NULL);
	tam_exec_opts_t opts = { .timeout_ms = 3000, .max_output = KB_IPC_LIMIT };
	kb.binds_job = tam_exec_start(atom_main_loop(), (const char *const *)argv->pdata,
		&opts, binds_done, NULL);
	g_ptr_array_free(argv, true);
}

/* ---------- cell / bind queries ---------- */

bool kb_cell_is_bound(const struct kb_cell *c)
{
	if (!c || c->is_led || c->is_dead)
		return false;
	for (size_t i = 0; i < kb.bind_count; i++)
		if (kb_cell_has_code(c, kb.binds[i].evdev))
			return true;
	return false;
}

static char *compact_lower(const char *s)
{
	GString *out = g_string_new(NULL);
	for (const char *p = s; p && *p; p++)
		if (!g_ascii_isspace(*p))
			g_string_append_c(out, g_ascii_tolower(*p));
	return g_string_free(out, false);
}

static unsigned parse_mod_mask(const char *mods)
{
	if (!mods || !*mods || !g_ascii_strcasecmp(mods, "none"))
		return 0;
	unsigned mask = 0;
	g_autofree char *copy = g_strdup(mods);
	g_strdelimit(copy, "+, \t", ' ');
	g_auto(GStrv) parts = g_strsplit(copy, " ", -1);
	for (size_t i = 0; parts[i]; i++) {
		const char *p = parts[i];
		if (!*p)
			continue;
		if (!g_ascii_strcasecmp(p, "meta") || !g_ascii_strcasecmp(p, "super") ||
		    !g_ascii_strcasecmp(p, "mod4") || !g_ascii_strcasecmp(p, "logo"))
			mask |= ATOM_MOD_META;
		else if (!g_ascii_strcasecmp(p, "ctrl") || !g_ascii_strcasecmp(p, "control"))
			mask |= ATOM_MOD_CTRL;
		else if (!g_ascii_strcasecmp(p, "alt") || !g_ascii_strcasecmp(p, "mod1"))
			mask |= ATOM_MOD_ALT;
		else if (!g_ascii_strcasecmp(p, "shift"))
			mask |= ATOM_MOD_SHIFT;
		else if (!g_ascii_strcasecmp(p, "altgr") || !g_ascii_strcasecmp(p, "mod5"))
			mask |= ATOM_MOD_ALTGR;
	}
	return mask;
}

static bool is_modifier_evdev(int code)
{
	return code == 29 || code == 97 || code == 42 || code == 54 ||
		code == 56 || code == 100 || code == 125 || code == 126;
}

void kb_format_pressed_chord(unsigned mods, int code, const char *keysym,
	char *out, size_t out_size)
{
	if (!out || out_size == 0)
		return;
	GString *s = g_string_new(NULL);
	static const struct { unsigned bit; const char *name; } order[] = {
		{ ATOM_MOD_META, "Meta" },
		{ ATOM_MOD_CTRL, "Ctrl" },
		{ ATOM_MOD_ALT, "Alt" },
		{ ATOM_MOD_SHIFT, "Shift" },
		{ ATOM_MOD_ALTGR, "AltGr" },
	};
	for (size_t i = 0; i < G_N_ELEMENTS(order); i++) {
		if (mods & order[i].bit) {
			if (s->len)
				g_string_append(s, " + ");
			g_string_append(s, order[i].name);
		}
	}
	if (!is_modifier_evdev(code) || s->len == 0) {
		const char *key_name = NULL;
		for (size_t i = 0; i < kb.cur_board.cell_count; i++) {
			if (kb_cell_has_code(&kb.cur_board.cells[i], code) &&
			    kb.cur_board.cells[i].label[0]) {
				key_name = kb.cur_board.cells[i].label;
				break;
			}
		}
		if (!key_name && keysym && *keysym)
			key_name = keysym;
		if (s->len)
			g_string_append(s, " + ");
		if (key_name)
			g_string_append(s, key_name);
		else
			g_string_append_printf(s, "Key %d", code);
	}
	g_strlcpy(out, s->str, out_size);
	g_string_free(s, true);
}

const struct kb_bind *kb_find_exact_bind(unsigned mods, int code)
{
	if (code < 0)
		return NULL;
	for (size_t i = 0; i < kb.bind_count; i++)
		if (kb.binds[i].evdev == code && parse_mod_mask(kb.binds[i].mods) == mods)
			return &kb.binds[i];
	return NULL;
}

bool kb_bind_matches_query(const struct kb_bind *b, const char *q)
{
	if (!q || !*q)
		return false;
	g_autofree char *ql = g_ascii_strdown(q, -1);
	g_autofree char *dl = g_ascii_strdown(b->desc, -1);
	g_autofree char *al = g_ascii_strdown(b->action, -1);
	g_autofree char *cl = g_ascii_strdown(b->chord, -1);
	if (strstr(dl, ql) || strstr(al, ql) || strstr(cl, ql))
		return true;
	g_autofree char *qc = compact_lower(q);
	g_autofree char *cc = compact_lower(b->chord);
	return *qc && strstr(cc, qc) != NULL;
}

bool kb_cell_is_marked(const struct kb_cell *c, const char *q)
{
	if (!c || !q || !*q || c->is_led || c->is_dead)
		return false;
	for (size_t i = 0; i < kb.bind_count; i++)
		if (kb_cell_has_code(c, kb.binds[i].evdev) && kb_bind_matches_query(&kb.binds[i], q))
			return true;
	return false;
}

char *kb_cell_tooltip_text(const struct kb_cell *c)
{
	if (!c || c->is_led)
		return NULL;
	GString *s = g_string_new(c->label);
	if (c->is_dead) {
		g_string_append(s, "\nFirmware-local key (never reaches the OS)");
		return g_string_free(s, false);
	}
	bool any = false;
	for (size_t i = 0; i < kb.bind_count; i++) {
		if (!kb_cell_has_code(c, kb.binds[i].evdev))
			continue;
		if (!any)
			g_string_append_c(s, '\n');
		any = true;
		g_string_append_printf(s, "\n%s  —  %s", kb.binds[i].chord, kb.binds[i].desc);
	}
	if (!any)
		g_string_append(s, "\nNo compositor keybinding");
	return g_string_free(s, false);
}

/* ---------- canvas drawing & interaction ---------- */

static atom_color with_alpha(atom_color c, uint8_t a)
{
	return ((atom_color)a << 24) | (c & 0x00ffffffu);
}

static void draw_board(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	(void)data;
	if (!kb.open_panel)
		return;
	atom_color bg = atom_widget_color(canvas, "bg");
	atom_color fg = atom_widget_color(canvas, "fg");
	atom_color accent = atom_widget_color(canvas, "accent");
	atom_draw_fill(s, area, bg);

	double unit = atom_widget_px(canvas, KB_UNIT);
	if (kb.cur_board.width_units > 0 && area.w > 0) {
		double ux = (double)area.w / kb.cur_board.width_units;
		if (ux < unit)
			unit = ux;
	}
	if (kb.cur_board.height_units > 0 && area.h > 0) {
		double uy = (double)area.h / kb.cur_board.height_units;
		if (uy < unit)
			unit = uy;
	}
	kb.open_panel->last_unit = unit;
	int gutter = atom_widget_px(canvas, KB_GUTTER);
	if (gutter < 2)
		gutter = 2;
	int rad = atom_widget_px(canvas, 4);
	int b1 = atom_widget_px(canvas, 1);
	int b2 = atom_widget_px(canvas, 2);
	if (b1 < 1) b1 = 1;
	if (b2 < 2) b2 = 2;

	struct atom_font *f_main = atom_widget_font(canvas, ATOM_FONT_SANS, 11);
	struct atom_font *f_small = atom_widget_font(canvas, ATOM_FONT_SANS, 9);

	for (size_t i = 0; i < kb.cur_board.cell_count; i++) {
		const struct kb_cell *c = &kb.cur_board.cells[i];
		int cx = area.x + (int)lround(c->x * unit) + gutter / 2;
		int cy = area.y + (int)lround(c->y * unit) + gutter / 2;
		int cw = (int)lround(c->w * unit) - gutter;
		int ch = (int)lround(c->h * unit) - gutter;
		if (cw < 4 || ch < 4)
			continue;
		struct atom_rect r = { cx, cy, cw, ch };
		int cr = c->is_led ? ch / 2 : rad;

		bool led_lit = c->is_led &&
			((!strcmp(c->led, "capslock") && kb.open_panel->caps_on) ||
			 (!strcmp(c->led, "numlock") && kb.open_panel->num_on));
		bool is_held = false;
		if (!c->is_led && !c->is_dead) {
			if (c->code >= 0 && c->code < 512 && kb.open_panel->held[c->code])
				is_held = true;
			for (int k = 0; k < c->extra_count && !is_held; k++)
				if (c->extra_codes[k] >= 0 && c->extra_codes[k] < 512 &&
				    kb.open_panel->held[c->extra_codes[k]])
					is_held = true;
		}
		bool down = !c->is_led && !c->is_dead &&
			(is_held || (int)i == kb.open_panel->selected_idx);
		bool hovered = (int)i == kb.open_panel->hover_idx && !c->is_led;
		bool marked = kb_cell_is_marked(c, kb.open_panel->query);
		bool bound = kb_cell_is_bound(c);

		atom_color fill;
		if (down || led_lit)
			fill = accent;
		else if (marked)
			fill = with_alpha(accent, 96);
		else if (hovered)
			fill = with_alpha(fg, 44);
		else if (bound)
			fill = with_alpha(accent, 42);
		else
			fill = with_alpha(fg, c->is_led ? 20 : 16);

		atom_color border = (down || led_lit || marked || hovered)
			? accent
			: with_alpha(fg, c->is_dead ? 32 : 58);

		atom_draw_rrect(s, r, cr, fill);
		atom_draw_rrect_border(s, r, cr, (marked || down) ? b2 : b1, border);

		atom_color tc = (down || led_lit) ? bg : (c->is_dead ? with_alpha(fg, 100) : fg);
		if (f_main && c->label[0]) {
			int pad = atom_widget_px(canvas, 3);
			int avail = cw - 2 * pad;
			size_t llen = strlen(c->label);
			struct atom_font *f = f_main;
			if (f_small && atom_text_width(f_main, c->label, llen) > avail)
				f = f_small;
			int tw = atom_text_width(f, c->label, llen);
			int tx = cx + pad + (tw < avail ? (avail - tw) / 2 : 0);
			int ty = cy + (ch - f->line_h) / 2 + f->ascent;
			atom_text_draw_fit(s, f, tx, ty, c->label, llen, avail, tc);
		}
		if (c->is_dead && !c->is_led && f_small) {
			const char *mark = "\xe2\x97\x8b"; /* ○ */
			int mw = atom_text_width(f_small, mark, strlen(mark));
			int pad = atom_widget_px(canvas, 3);
			atom_text_draw_fit(s, f_small, cx + cw - mw - pad,
				cy + pad + f_small->ascent, mark, strlen(mark), mw + 2,
				with_alpha(fg, 110));
		}
	}
}

static int hit_cell(atom_widget *canvas, int px, int py)
{
	double unit = (kb.open_panel && kb.open_panel->last_unit > 0.0)
		? kb.open_panel->last_unit : (double)atom_widget_px(canvas, KB_UNIT);
	if (unit <= 0.0)
		return -1;
	for (size_t i = 0; i < kb.cur_board.cell_count; i++) {
		const struct kb_cell *c = &kb.cur_board.cells[i];
		int cx = (int)lround(c->x * unit);
		int cy = (int)lround(c->y * unit);
		int cw = (int)lround(c->w * unit);
		int ch = (int)lround(c->h * unit);
		if (px >= cx && px < cx + cw && py >= cy && py < cy + ch)
			return (int)i;
	}
	return -1;
}

static bool board_input(atom_widget *canvas, const struct atom_canvas_input *in, void *data)
{
	(void)data;
	if (!kb.open_panel)
		return false;
	if (in->type == ATOM_CANVAS_LEAVE) {
		if (kb.open_panel->hover_idx != -1) {
			kb.open_panel->hover_idx = -1;
			atom_tooltip_set(canvas, NULL);
			atom_canvas_redraw(canvas);
		}
		return false;
	}
	if (in->type == ATOM_CANVAS_MOTION) {
		int idx = hit_cell(canvas, in->x, in->y);
		if (idx != kb.open_panel->hover_idx) {
			kb.open_panel->hover_idx = idx;
			g_autofree char *tip = idx >= 0 ? kb_cell_tooltip_text(&kb.cur_board.cells[idx]) : NULL;
			atom_tooltip_set(canvas, tip);
			if (tip)
				atom_tooltip_show(canvas, tip);
			atom_canvas_redraw(canvas);
		}
		return false;
	}
	if (in->type == ATOM_CANVAS_PRESS) {
		int idx = hit_cell(canvas, in->x, in->y);
		kb.open_panel->selected_idx = idx;
		kb.open_panel->pressed_code = -1;
		kb.open_panel->pressed_mods = 0;
		kb.open_panel->has_pressed_chord = false;
		update_results();
		atom_canvas_redraw(canvas);
		return true;
	}
	if (in->type == ATOM_CANVAS_KEY) {
		if (in->key == ATOM_KEY_ESC && !kb.open_panel->capture_on)
			return false;
		/* Highlight pressed key if it matches a cell by evdev or label */
		kb.open_panel->selected_idx = -1;
		kb.open_panel->pressed_code = (int)in->key;
		update_results();
		atom_canvas_redraw(canvas);
		return true;
	}
	return false;
}

/* ---------- panel controls ---------- */

static void update_results(void)
{
	if (!kb.open_panel || !kb.open_panel->results_host)
		return;
	atom_del(kb.open_panel->results_box);
	kb.open_panel->results_box = atom_box_add(kb.open_panel->results_host, ATOM_VERTICAL);
	if (!kb.open_panel->results_box)
		return;
	atom_box_padding_set(kb.open_panel->results_box, 0);
	atom_box_spacing_set(kb.open_panel->results_box, 2);

	if (kb.open_panel->query[0]) {
		size_t shown = 0;
		for (size_t i = 0; i < kb.bind_count && shown < 10; i++) {
			if (!kb_bind_matches_query(&kb.binds[i], kb.open_panel->query))
				continue;
			g_autofree char *line = g_strdup_printf("%s  —  %s",
				kb.binds[i].chord, kb.binds[i].desc);
			atom_widget *l = atom_label_add(kb.open_panel->results_box, line);
			if (l)
				atom_style(l, "small");
			shown++;
		}
		if (shown == 0) {
			atom_widget *l = atom_label_add(kb.open_panel->results_box, "No matching keybindings.");
			if (l)
				atom_style(l, "small");
		}
		return;
	}

	if (kb.open_panel->has_pressed_chord && kb.open_panel->status_label) {
		const struct kb_bind *exact = kb_find_exact_bind(kb.open_panel->pressed_mods,
			kb.open_panel->pressed_code);
		g_autofree char *hdr = exact
			? g_strdup_printf("Pressed: %s — Runs: %s",
				kb.open_panel->pressed_chord, exact->desc)
			: g_strdup_printf("Pressed: %s — Not bound",
				kb.open_panel->pressed_chord);
		atom_label_text_set(kb.open_panel->status_label, hdr);
	}

	if (kb.open_panel->selected_idx >= 0 &&
	    (size_t)kb.open_panel->selected_idx < kb.cur_board.cell_count) {
		const struct kb_cell *c = &kb.cur_board.cells[kb.open_panel->selected_idx];
		if (!kb.open_panel->has_pressed_chord && kb.open_panel->status_label) {
			g_autofree char *hdr = g_strdup_printf("Key: %s", c->label);
			atom_label_text_set(kb.open_panel->status_label, hdr);
		}
		size_t shown = 0;
		for (size_t i = 0; i < kb.bind_count && shown < 8; i++) {
			if (!kb_cell_has_code(c, kb.binds[i].evdev))
				continue;
			g_autofree char *line = g_strdup_printf("%s  —  %s",
				kb.binds[i].chord, kb.binds[i].desc);
			atom_widget *l = atom_label_add(kb.open_panel->results_box, line);
			if (l)
				atom_style(l, "small");
			shown++;
		}
		if (shown == 0) {
			const char *msg = c->is_dead
				? "Firmware-local key (never reaches the OS)."
				: "No compositor keybinding on this key.";
			atom_widget *l = atom_label_add(kb.open_panel->results_box, msg);
			if (l)
				atom_style(l, "small");
		}
	} else if (!kb.open_panel->has_pressed_chord && kb.open_panel->status_label) {
		atom_label_text_set(kb.open_panel->status_label,
			"Click or hover a key to inspect its bindings.");
	}
}

static void update_orphans(void)
{
	if (!kb.open_panel || !kb.open_panel->orphan_btn || !kb.open_panel->orphan_host)
		return;
	size_t orphans = 0;
	for (size_t i = 0; i < kb.bind_count; i++)
		if (kb.binds[i].evdev >= 0 && !kb.binds[i].on_board)
			orphans++;
	g_autofree char *lbl = g_strdup_printf("%s %zu of %zu binds use keys this keyboard does not have",
		kb.open_panel->orphans_open ? "\xe2\x96\xbe" : "\xe2\x96\xb8",
		orphans, kb.bind_count);
	atom_button_text_set(kb.open_panel->orphan_btn, lbl);
	atom_del(kb.open_panel->orphan_box);
	kb.open_panel->orphan_box = NULL;
	if (kb.open_panel->orphans_open && orphans > 0) {
		kb.open_panel->orphan_box = atom_box_add(kb.open_panel->orphan_host, ATOM_VERTICAL);
		if (kb.open_panel->orphan_box) {
			atom_box_padding_set(kb.open_panel->orphan_box, 4);
			atom_box_spacing_set(kb.open_panel->orphan_box, 2);
		}
		size_t shown = 0;
		for (size_t i = 0; i < kb.bind_count && shown < 12 && kb.open_panel->orphan_box; i++) {
			if (kb.binds[i].evdev < 0 || kb.binds[i].on_board)
				continue;
			g_autofree char *line = g_strdup_printf("%s  —  %s",
				kb.binds[i].chord, kb.binds[i].desc);
			atom_widget *l = atom_label_add(kb.open_panel->orphan_box, line);
			if (l)
				atom_style(l, "small");
			shown++;
		}
	}
}

static void search_changed(atom_widget *entry, void *unused)
{
	(void)unused;
	if (!kb.open_panel)
		return;
	const char *t = atom_entry_text_get(entry);
	g_strlcpy(kb.open_panel->query, t ? t : "", sizeof(kb.open_panel->query));
	update_results();
	if (kb.open_panel->canvas)
		atom_canvas_redraw(kb.open_panel->canvas);
}

void kb_set_capture_mode(bool on)
{
	if (!kb.open_panel)
		return;
	if (on && kb.open_panel->win) {
		if (!atom_win_shortcuts_inhibit_available(kb.open_panel->win) ||
		    atom_win_inhibit_shortcuts(kb.open_panel->win, true) != 0) {
			kb.open_panel->capture_on = false;
			if (kb.open_panel->capture_toggle)
				atom_canvas_redraw(kb.open_panel->capture_toggle);
			if (kb.open_panel->capture_hint)
				atom_label_text_set(kb.open_panel->capture_hint,
					"Unavailable. This compositor did not allow shortcut inhibition for this panel.");
			return;
		}
	} else if (!on && kb.open_panel->win) {
		atom_win_inhibit_shortcuts(kb.open_panel->win, false);
	}
	kb.open_panel->capture_on = on;
	if (kb.open_panel->capture_toggle)
		atom_canvas_redraw(kb.open_panel->capture_toggle);
	if (kb.open_panel->capture_hint)
		atom_label_text_set(kb.open_panel->capture_hint, kb.open_panel->capture_on
			? "On. Bound combinations arrive at this panel instead of running. Switch off or press Esc to exit."
			: "Off. Bound combinations such as Meta+K still run their command and never reach this panel. Switch on to inspect them.");
}

static void draw_capture_switch(atom_widget *canvas, struct atom_surface *s,
	struct atom_rect area, void *data)
{
	(void)data;
	bool on = kb.open_panel && kb.open_panel->capture_on;
	atom_color bg = atom_widget_color(canvas, "bg");
	atom_color fg = atom_widget_color(canvas, "fg");
	atom_color accent = atom_widget_color(canvas, "accent");
	atom_draw_fill(s, area, bg);

	int sw = atom_widget_px(canvas, 44);
	int sh = atom_widget_px(canvas, 24);
	int x = area.x + (area.w - sw) / 2;
	int y = area.y + (area.h - sh) / 2;
	struct atom_rect pill = { x, y, sw, sh };
	int rad = sh / 2;
	int bw = atom_widget_px(canvas, 1);
	if (bw < 1) bw = 1;
	atom_draw_rrect(s, pill, rad, on ? accent : with_alpha(fg, 36));
	atom_draw_rrect_border(s, pill, rad, bw, on ? accent : with_alpha(fg, 90));

	int pad = atom_widget_px(canvas, 3);
	int knob = sh - 2 * pad;
	int kx = on ? (x + sw - pad - knob) : (x + pad);
	struct atom_rect kr = { kx, y + pad, knob, knob };
	atom_draw_rrect(s, kr, knob / 2, on ? bg : fg);
}

static bool capture_switch_input(atom_widget *canvas,
	const struct atom_canvas_input *in, void *data)
{
	(void)canvas;
	(void)data;
	if (in->type == ATOM_CANVAS_PRESS && kb.open_panel) {
		kb_set_capture_mode(!kb.open_panel->capture_on);
		return true;
	}
	return false;
}

bool kb_key_filter(atom_widget *win, uint32_t code, unsigned mods,
	const char *keysym, bool pressed, void *data)
{
	(void)win;
	(void)data;
	if (!kb.open_panel)
		return false;
	if (code < 512)
		kb.open_panel->held[code] = pressed;
	if (pressed) {
		if (code == ATOM_KEY_ESC && !kb.open_panel->capture_on)
			return false;
		if (kb.open_panel->capture_on && code == ATOM_KEY_ESC && mods == 0) {
			kb_set_capture_mode(false);
			if (kb.open_panel->canvas)
				atom_canvas_redraw(kb.open_panel->canvas);
			return true;
		}
		kb.open_panel->selected_idx = -1;
		for (size_t i = 0; i < kb.cur_board.cell_count; i++) {
			if (kb_cell_has_code(&kb.cur_board.cells[i], (int)code)) {
				kb.open_panel->selected_idx = (int)i;
				break;
			}
		}
		kb.open_panel->pressed_code = (int)code;
		kb.open_panel->pressed_mods = mods;
		kb.open_panel->has_pressed_chord = true;
		kb_format_pressed_chord(mods, (int)code, keysym,
			kb.open_panel->pressed_chord, sizeof(kb.open_panel->pressed_chord));
		update_results();
	}
	if (kb.open_panel->canvas)
		atom_canvas_redraw(kb.open_panel->canvas);
	if (kb.open_panel->capture_on)
		return true;
	return false;
}

static void toggle_orphans(atom_widget *button, void *unused)
{
	(void)button;
	(void)unused;
	if (!kb.open_panel)
		return;
	kb.open_panel->orphans_open = !kb.open_panel->orphans_open;
	update_orphans();
}

static bool led_tick(void *unused)
{
	(void)unused;
	if (!kb.open_panel)
		return false;
	if (!kb.has_dev || !kb.cur_dev.has_leds)
		return true;
	bool caps = kb_read_led(kb.cur_dev.event_idx, "capslock");
	bool num = kb_read_led(kb.cur_dev.event_idx, "numlock");
	if (caps != kb.open_panel->caps_on || num != kb.open_panel->num_on) {
		kb.open_panel->caps_on = caps;
		kb.open_panel->num_on = num;
		if (kb.open_panel->canvas)
			atom_canvas_redraw(kb.open_panel->canvas);
	}
	return true;
}

static void panel_destroyed(atom_widget *widget, void *data)
{
	(void)widget;
	struct kb_panel_view *view = data;
	if (view->win) {
		atom_win_key_filter_set(view->win, NULL, NULL);
		if (view->capture_on)
			atom_win_inhibit_shortcuts(view->win, false);
	}
	if (view->led_timer)
		atom_loop_timer_cancel(atom_main_loop(), view->led_timer);
	if (kb.open_panel == view)
		kb.open_panel = NULL;
	g_free(view);
}

/* ---------- public API ---------- */

void keyboard_board_start(void)
{
	kb_detect_device();
	kb_resolve_and_load_board(&kb.cur_board);
}

void keyboard_board_stop(void)
{
	g_clear_pointer(&kb.binds_job, tam_exec_finish);
	g_clear_pointer(&kb.cached_tooltip, g_free);
	kb.open_panel = NULL;
	kb.bind_count = 0;
	kb.binds_loaded = false;
}

const char *keyboard_board_tooltip(void)
{
	if (!kb.cached_tooltip)
		kb_detect_device();
	return kb.cached_tooltip ? kb.cached_tooltip : "Keyboard explorer";
}

bool keyboard_board_panel(atom_widget *parent, atom_widget *win,
	void (*close_cb)(void))
{
	if (!parent)
		return kb.open_panel != NULL;
	kb_detect_device();
	if (kb.cur_board.cell_count == 0)
		kb_resolve_and_load_board(&kb.cur_board);
	fetch_binds();

	atom_widget *root = atom_box_add(parent, ATOM_VERTICAL);
	if (!root)
		return false;
	atom_expand(root, 1, 1);
	atom_box_padding_set(root, 4);
	atom_box_spacing_set(root, 8);

	struct kb_panel_view *view = g_new0(struct kb_panel_view, 1);
	view->root = root;
	view->win = win;
	view->close_cb = close_cb;
	view->hover_idx = -1;
	view->selected_idx = -1;
	view->pressed_code = -1;
	if (kb.has_dev && kb.cur_dev.has_leds) {
		view->caps_on = kb_read_led(kb.cur_dev.event_idx, "capslock");
		view->num_on = kb_read_led(kb.cur_dev.event_idx, "numlock");
	}
	if (atom_on(root, ATOM_DESTROY, panel_destroyed, view) != 0) {
		g_free(view);
		atom_del(root);
		return false;
	}
	kb.open_panel = view;

	/* Header */
	atom_widget *hdr = atom_box_add(root, ATOM_HORIZONTAL);
	atom_box_padding_set(hdr, 0);
	atom_box_spacing_set(hdr, 8);
	g_autofree char *title_s = kb.has_dev
		? g_strdup_printf("%s - %s", kb.cur_dev.short_name, kb.cur_dev.bus_label)
		: g_strdup("Physical Keyboard");
	atom_widget *title = atom_label_add(hdr, title_s);
	atom_style(title, "title");
	atom_expand(title, 1, 0);

	g_autofree char *sub_s = g_strdup_printf(
		"Layout: %s - %s. Tinted keys have keybindings - hover a key to see them.",
		kb.cur_board.layout_id[0] ? kb.cur_board.layout_id : "pc104",
		kb.cur_board.exact ? "transcribed for this board" : "stand-in layout");
	atom_widget *sub = atom_label_add(root, sub_s);
	atom_style(sub, "small");

	/* Physical keyboard canvas */
	view->canvas = atom_canvas_add(root, draw_board, NULL);
	if (view->canvas) {
		int cw = kb.cur_board.width_units > 0
			? (int)ceil(kb.cur_board.width_units * KB_UNIT) : 760;
		int ch = kb.cur_board.height_units > 0
			? (int)ceil(kb.cur_board.height_units * KB_UNIT) : 228;
		atom_min_size(view->canvas, cw, ch);
		atom_canvas_input_set(view->canvas, board_input, NULL);
		atom_canvas_cursor_set(view->canvas, ATOM_CANVAS_CURSOR_POINTER);
	}

	/* Status / inspection prompt */
	view->status_label = atom_label_add(root, "Click or hover a key to inspect its bindings.");
	atom_style(view->status_label, "small");

	/* Command search entry */
	view->search_entry = atom_entry_add(root);
	if (view->search_entry) {
		atom_entry_placeholder_set(view->search_entry,
			"Find a command: volume, workspace, screenshot...");
		atom_expand(view->search_entry, 1, 0);
		atom_on(view->search_entry, ATOM_CHANGED, search_changed, NULL);
	}

	/* Search / key inspection results */
	view->results_host = atom_box_add(root, ATOM_VERTICAL);
	atom_box_padding_set(view->results_host, 0);
	atom_box_spacing_set(view->results_host, 0);

	/* Capture mode card */
	atom_widget *cap_card = atom_box_add(root, ATOM_HORIZONTAL);
	atom_style(cap_card, "card");
	atom_box_spacing_set(cap_card, 12);
	atom_widget *cap_text = atom_box_add(cap_card, ATOM_VERTICAL);
	atom_expand(cap_text, 1, 0);
	atom_box_padding_set(cap_text, 0);
	atom_box_spacing_set(cap_text, 2);
	atom_widget *cap_title = atom_label_add(cap_text, "Capture mode");
	atom_style(cap_title, "heading");
	view->capture_hint = atom_label_add(cap_text,
		"Off. Bound combinations such as Meta+K still run their command and never reach this panel. Switch on to inspect them.");
	if (view->capture_hint)
		atom_style(view->capture_hint, "small");
	view->capture_toggle = atom_canvas_add(cap_card, draw_capture_switch, NULL);
	if (view->capture_toggle) {
		atom_min_size(view->capture_toggle, 48, 28);
		atom_canvas_input_set(view->capture_toggle, capture_switch_input, NULL);
		atom_canvas_cursor_set(view->capture_toggle, ATOM_CANVAS_CURSOR_POINTER);
		atom_tooltip_set(view->capture_toggle, "Toggle Capture mode");
	}
	if (view->win)
		atom_win_key_filter_set(view->win, kb_key_filter, NULL);

	/* Orphan binds toggle */
	view->orphan_btn = atom_button_add(root, "Loading binds...");
	if (view->orphan_btn) {
		atom_style(view->orphan_btn, "flat");
		atom_on(view->orphan_btn, ATOM_CLICKED, toggle_orphans, NULL);
	}
	view->orphan_host = atom_box_add(root, ATOM_VERTICAL);
	atom_box_padding_set(view->orphan_host, 0);
	atom_box_spacing_set(view->orphan_host, 0);

	/* Footer */
	atom_widget *ver = atom_label_add(root, "fred.keyboard v" KEYBOARD_BOARD_VERSION);
	atom_style(ver, "small");

	update_results();
	update_orphans();

	if (atom_main_loop())
		view->led_timer = atom_loop_timer(atom_main_loop(), KB_LED_POLL_MS, led_tick, NULL);
	return true;
}

/* ---------- Settings right-pane summary ---------- */

static struct {
	atom_widget *root;
	atom_widget *count_label;
	atom_widget *shortcuts_host;
	atom_widget *shortcuts_box;
} kb_summary;

static void kb_summary_destroyed(atom_widget *w, void *data)
{
	(void)data;
	if (kb_summary.root == w)
		memset(&kb_summary, 0, sizeof(kb_summary));
}

static void kb_summary_row(atom_widget *parent, const char *key, const char *value)
{
	atom_widget *row = atom_box_add(parent, ATOM_HORIZONTAL);
	if (!row)
		return;
	atom_box_padding_set(row, 0);
	atom_box_spacing_set(row, 8);
	atom_widget *k = atom_label_add(row, key);
	if (k) {
		atom_style(k, "muted");
		atom_min_size(k, 110, 0);
	}
	atom_widget *v = atom_label_add(row, value ? value : "");
	if (v) {
		atom_style(v, "small");
		atom_expand(v, 1, 0);
	}
}

static void update_summary_shortcuts(void)
{
	if (!kb_summary.root || !kb_summary.shortcuts_host)
		return;
	if (kb_summary.count_label) {
		g_autofree char *text = kb.binds_loaded
			? g_strdup_printf("%zu shortcuts bound", kb.bind_count)
			: g_strdup("Loading shortcuts...");
		atom_label_text_set(kb_summary.count_label, text);
	}
	atom_del(kb_summary.shortcuts_box);
	kb_summary.shortcuts_box = NULL;

	atom_widget *box = atom_box_add(kb_summary.shortcuts_host, ATOM_VERTICAL);
	if (!box)
		return;
	atom_box_padding_set(box, 0);
	atom_box_spacing_set(box, 3);
	kb_summary.shortcuts_box = box;

	if (!kb.binds_loaded) {
		atom_widget *wait = atom_label_add(box, "Reading compositor keybindings...");
		if (wait)
			atom_style(wait, "muted");
		return;
	}
	if (kb.bind_count == 0) {
		atom_widget *none = atom_label_add(box, "No compositor shortcuts reported.");
		if (none)
			atom_style(none, "muted");
		return;
	}

	/* Prefer Meta+ shortcuts with descriptions so the preview is immediately useful. */
	size_t shown = 0;
	for (int pass = 0; pass < 2 && shown < 8; pass++) {
		for (size_t i = 0; i < kb.bind_count && shown < 8; i++) {
			const struct kb_bind *b = &kb.binds[i];
			bool preferred = b->desc[0] && g_str_has_prefix(b->chord, "Meta+");
			if ((pass == 0) != preferred)
				continue;
			const char *what = b->desc[0] ? b->desc : b->action;
			kb_summary_row(box, b->chord, what);
			shown++;
		}
	}
}

bool keyboard_summary_panel(atom_widget *col, atom_cb open_explorer_cb,
	void *cb_data)
{
	if (!col)
		return false;
	kb_detect_device();
	if (kb.cur_board.cell_count == 0)
		kb_resolve_and_load_board(&kb.cur_board);
	if (!kb.binds_loaded)
		fetch_binds();

	atom_widget *root = atom_box_add(col, ATOM_VERTICAL);
	if (!root || atom_on(root, ATOM_DESTROY, kb_summary_destroyed, NULL) != 0) {
		atom_del(root);
		return false;
	}
	atom_box_padding_set(root, 0);
	atom_box_spacing_set(root, 8);
	atom_expand(root, 1, 0);

	memset(&kb_summary, 0, sizeof(kb_summary));
	kb_summary.root = root;

	g_autofree char *title_s = kb.has_dev
		? g_strdup_printf("%s \xc2\xb7 %s", kb.cur_dev.short_name, kb.cur_dev.bus_label)
		: g_strdup("Keyboard");
	atom_style(atom_label_add(root, title_s), "title");

	const char *board_name = kb.cur_board.layout_name[0]
		? kb.cur_board.layout_name
		: (kb.cur_board.layout_id[0] ? kb.cur_board.layout_id : "pc104");
	g_autofree char *sub_s = g_strdup_printf("Board profile: %s%s", board_name,
		kb.cur_board.exact ? " (exact)" : "");
	atom_style(atom_label_add(root, sub_s), "small");

	/* Status & layout card */
	atom_widget *card = atom_box_add(root, ATOM_VERTICAL);
	if (card) {
		atom_style(card, "card");
		atom_box_padding_set(card, 8);
		atom_box_spacing_set(card, 4);
		if (keyboard_layout_visible()) {
			keyboard_layout_add(card, true);
		} else {
			kb_summary_row(card, "Layout", "Single layout configured");
		}
		if (kb.has_dev && kb.cur_dev.has_leds) {
			bool caps = kb_read_led(kb.cur_dev.event_idx, "capslock");
			bool num = kb_read_led(kb.cur_dev.event_idx, "numlock");
			g_autofree char *leds = g_strdup_printf("Caps Lock %s \xc2\xb7 Num Lock %s",
				caps ? "on" : "off", num ? "on" : "off");
			kb_summary_row(card, "Indicators", leds);
		}
		atom_widget *cnt_row = atom_box_add(card, ATOM_HORIZONTAL);
		if (cnt_row) {
			atom_box_padding_set(cnt_row, 0);
			atom_box_spacing_set(cnt_row, 8);
			atom_widget *k = atom_label_add(cnt_row, "Shortcuts");
			if (k) {
				atom_style(k, "muted");
				atom_min_size(k, 110, 0);
			}
			kb_summary.count_label = atom_label_add(cnt_row, "");
			if (kb_summary.count_label)
				atom_style(kb_summary.count_label, "small");
		}
	}

	/* Common shortcuts preview */
	atom_widget *sh_hdr = atom_label_add(root, "COMMON SHORTCUTS");
	if (sh_hdr)
		atom_style(sh_hdr, "heading");
	kb_summary.shortcuts_host = atom_box_add(root, ATOM_VERTICAL);
	if (kb_summary.shortcuts_host) {
		atom_box_padding_set(kb_summary.shortcuts_host, 0);
		atom_box_spacing_set(kb_summary.shortcuts_host, 0);
	}
	update_summary_shortcuts();

	if (open_explorer_cb)
		dock_button_add(root, "Open Keyboard Explorer", open_explorer_cb, cb_data);
	return true;
}
