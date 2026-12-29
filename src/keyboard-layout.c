/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kb-private.h"

/* ---------- text & device helpers ---------- */

static char *read_trim(const char *path)
{
	g_autofree char *raw = NULL;
	if (!path || !g_file_get_contents(path, &raw, NULL, NULL) || !raw)
		return NULL;
	g_strstrip(raw);
	return g_steal_pointer(&raw);
}

static bool is_noise_name(const char *name)
{
	if (!name || !*name)
		return true;
	g_autofree char *low = g_ascii_strdown(name, -1);
	static const char *const noise[] = {
		"virtual", "fcitx", "power button", "video bus", "sleep button",
		"at raw set", "consumer control", "system control", NULL
	};
	for (size_t i = 0; noise[i]; i++)
		if (strstr(low, noise[i]))
			return true;
	return false;
}

static int count_hex_bits(const char *s)
{
	static const int lut[16] = { 0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4 };
	int n = 0;
	for (; s && *s; s++) {
		char c = *s;
		if (c >= '0' && c <= '9')
			n += lut[c - '0'];
		else if (c >= 'a' && c <= 'f')
			n += lut[10 + (c - 'a')];
		else if (c >= 'A' && c <= 'F')
			n += lut[10 + (c - 'A')];
	}
	return n;
}

static const char *bus_label_for(const char *bus)
{
	if (!strcmp(bus, "0001")) return "PCI";
	if (!strcmp(bus, "0003")) return "USB";
	if (!strcmp(bus, "0005")) return "Bluetooth";
	if (!strcmp(bus, "0010")) return "ISA";
	if (!strcmp(bus, "0011")) return "PS/2";
	if (!strcmp(bus, "0018")) return "I2C";
	if (!strcmp(bus, "0019")) return "Host";
	return bus;
}

static void make_short_name(const char *name, char out[128])
{
	g_auto(GStrv) words = g_strsplit(name ? name : "", " ", -1);
	GString *s = g_string_new(NULL);
	for (size_t i = 0; words[i]; i++) {
		const char *w = words[i];
		if (!*w)
			continue;
		if (!g_ascii_strcasecmp(w, "USB") ||
		    !g_ascii_strcasecmp(w, "Keyboard") ||
		    !g_ascii_strcasecmp(w, "LiteOn"))
			continue;
		if (s->len)
			g_string_append_c(s, ' ');
		g_string_append(s, w);
	}
	if (s->len)
		g_strlcpy(out, s->str, 128);
	else
		g_strlcpy(out, name ? name : "Keyboard", 128);
	g_string_free(s, true);
}

bool kb_parse_proc_devices(const char *text, struct kb_device *best)
{
	if (!text)
		return false;
	bool found = false;
	struct kb_device cur;
	memset(&cur, 0, sizeof(cur));
	cur.event_idx = -1;
	bool has_id = false, has_name = false, has_kbd = false, has_key = false;

	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	for (size_t i = 0; ; i++) {
		const char *line = lines[i];
		bool end = !line || !*line;
		if (end) {
			if (has_id && has_name && has_kbd && has_key &&
			    !is_noise_name(cur.name)) {
				if (!found || cur.key_count > best->key_count) {
					*best = cur;
					found = true;
				}
			}
			memset(&cur, 0, sizeof(cur));
			cur.event_idx = -1;
			has_id = has_name = has_kbd = has_key = false;
			if (!line)
				break;
			continue;
		}
		if (g_str_has_prefix(line, "I: ")) {
			char b[16] = "", v[16] = "", p[16] = "";
			if (sscanf(line, "I: Bus=%15s Vendor=%15s Product=%15s", b, v, p) == 3) {
				g_autofree char *bl = g_ascii_strdown(b, -1);
				g_autofree char *vl = g_ascii_strdown(v, -1);
				g_autofree char *pl = g_ascii_strdown(p, -1);
				g_strlcpy(cur.bus, bl, sizeof(cur.bus));
				g_strlcpy(cur.bus_label, bus_label_for(bl), sizeof(cur.bus_label));
				g_strlcpy(cur.vendor, vl, sizeof(cur.vendor));
				g_strlcpy(cur.product, pl, sizeof(cur.product));
				has_id = true;
			}
		} else if (g_str_has_prefix(line, "N: Name=\"")) {
			const char *s = line + 9;
			const char *e = strrchr(s, '"');
			if (e && e > s) {
				size_t n = MIN((size_t)(e - s), sizeof(cur.name) - 1);
				memcpy(cur.name, s, n);
				cur.name[n] = '\0';
				make_short_name(cur.name, cur.short_name);
				has_name = true;
			}
		} else if (g_str_has_prefix(line, "H: Handlers=")) {
			const char *h = line + 12;
			g_strlcpy(cur.handlers, h, sizeof(cur.handlers));
			has_kbd = strstr(h, "kbd") != NULL;
			cur.has_leds = strstr(h, "leds") != NULL;
			const char *ev = strstr(h, "event");
			if (ev && g_ascii_isdigit(ev[5]))
				cur.event_idx = (int)strtol(ev + 5, NULL, 10);
		} else if (g_str_has_prefix(line, "B: KEY=")) {
			cur.key_count = count_hex_bits(line + 7);
			has_key = true;
		}
	}
	return found;
}

void kb_detect_device(void)
{
	g_autofree char *raw = NULL;
	const char *override = g_getenv("TAMLINUX_KEYBOARD_DEVICES");
	const char *path = (override && *override) ? override : "/proc/bus/input/devices";
	if (g_file_get_contents(path, &raw, NULL, NULL) && raw)
		kb.has_dev = kb_parse_proc_devices(raw, &kb.cur_dev);
	else
		kb.has_dev = false;
	g_free(kb.cached_tooltip);
	if (kb.has_dev)
		kb.cached_tooltip = g_strdup_printf("%s - %s\n\nfred.keyboard v%s",
			kb.cur_dev.short_name, kb.cur_dev.bus_label, KEYBOARD_BOARD_VERSION);
	else
		kb.cached_tooltip = g_strdup_printf("Keyboard explorer\n\nfred.keyboard v%s",
			KEYBOARD_BOARD_VERSION);
}

bool kb_read_led(int event_idx, const char *led_name)
{
	if (event_idx < 0 || !led_name)
		return false;
	g_autofree char *path = g_strdup_printf("/sys/class/leds/input%d::%s/brightness",
		event_idx, led_name);
	g_autofree char *val = read_trim(path);
	return val && strtol(val, NULL, 10) > 0;
}

/* ---------- layout directory & JSON loading ---------- */

char *kb_find_layouts_dir(void)
{
	const char *env = g_getenv("TAMLINUX_KEYBOARD_LAYOUTS");
	if (env && *env && g_file_test(env, G_FILE_TEST_IS_DIR))
		return g_strdup(env);
	g_autofree char *idx = dock_plugin_helper("fred.keyboard", "layouts/index.json");
	if (idx)
		return g_path_get_dirname(idx);
	return NULL;
}

bool kb_load_board_json(const char *path, struct kb_board *board, bool exact, const char *match_kind)
{
	g_autofree char *raw = NULL;
	gsize len = 0;
	if (!path || !g_file_get_contents(path, &raw, &len, NULL) || !raw)
		return false;
	tam_jtree *doc = tam_jtree_parse_strict(raw, len, TAM_JTREE_OBJECT);
	if (!doc)
		return false;
	memset(board, 0, sizeof(*board));
	g_strlcpy(board->layout_id, tam_jtree_str(doc, "id", "pc104"), sizeof(board->layout_id));
	g_strlcpy(board->layout_name, tam_jtree_str(doc, "name", board->layout_id), sizeof(board->layout_name));
	g_strlcpy(board->match_kind, match_kind ? match_kind : "fallback", sizeof(board->match_kind));
	board->exact = exact;

	tam_jtree *rows = tam_jtree_object_get(doc, "rows");
	tam_jtree *row_heights = tam_jtree_object_get(doc, "rowHeights");
	tam_jtree *row_gaps = tam_jtree_object_get(doc, "rowGaps");
	if (!tam_jtree_is_type(rows, TAM_JTREE_ARRAY)) {
		tam_jtree_put(doc);
		return false;
	}
	double y_cursor = 0.0;
	size_t nrows = tam_jtree_array_length(rows);
	for (size_t r = 0; r < nrows; r++) {
		tam_jtree *row = tam_jtree_array_get_idx(rows, r);
		if (!tam_jtree_is_type(row, TAM_JTREE_ARRAY))
			continue;
		double row_h = 1.0;
		if (tam_jtree_is_type(row_heights, TAM_JTREE_ARRAY) &&
		    r < tam_jtree_array_length(row_heights)) {
			double v = tam_jtree_get_double(tam_jtree_array_get_idx(row_heights, r));
			if (v > 0)
				row_h = v;
		}
		double gap_after = 0.0;
		if (tam_jtree_is_type(row_gaps, TAM_JTREE_ARRAY) &&
		    r < tam_jtree_array_length(row_gaps))
			gap_after = tam_jtree_get_double(tam_jtree_array_get_idx(row_gaps, r));

		double x = 0.0;
		size_t ncols = tam_jtree_array_length(row);
		for (size_t c = 0; c < ncols && board->cell_count < KB_MAX_CELLS; c++) {
			tam_jtree *cj = tam_jtree_array_get_idx(row, c);
			if (!tam_jtree_is_type(cj, TAM_JTREE_OBJECT))
				continue;
			tam_jtree *xj = tam_jtree_object_get(cj, "x");
			if (xj)
				x = tam_jtree_get_double(xj);
			else
				x += tam_jtree_num(cj, "gap", 0.0);
			double w = tam_jtree_num(cj, "w", 1.0);
			if (w <= 0)
				w = 1.0;
			double h = tam_jtree_num(cj, "h", row_h);
			if (h <= 0)
				h = row_h;
			double y_off = tam_jtree_num(cj, "y", 0.0);

			struct kb_cell *cell = &board->cells[board->cell_count++];
			memset(cell, 0, sizeof(*cell));
			g_strlcpy(cell->id, tam_jtree_str(cj, "id", ""), sizeof(cell->id));
			const char *lbl = tam_jtree_str(cj, "label", NULL);
			g_strlcpy(cell->label, lbl ? lbl : cell->id, sizeof(cell->label));
			g_strlcpy(cell->secondary, tam_jtree_str(cj, "secondaryLabel", ""), sizeof(cell->secondary));
			g_strlcpy(cell->led, tam_jtree_str(cj, "led", ""), sizeof(cell->led));
			cell->is_led = cell->led[0] != '\0';
			tam_jtree *code_j = tam_jtree_object_get(cj, "code");
			if (code_j && (tam_jtree_is_type(code_j, TAM_JTREE_INT) ||
			    tam_jtree_is_type(code_j, TAM_JTREE_DOUBLE)))
				cell->code = tam_jtree_get_int(code_j);
			else
				cell->code = -1;
			cell->is_dead = !cell->is_led && cell->code < 0;

			tam_jtree *acts = tam_jtree_object_get(cj, "actions");
			if (tam_jtree_is_type(acts, TAM_JTREE_ARRAY)) {
				size_t na = tam_jtree_array_length(acts);
				for (size_t a = 0; a < na && cell->extra_count < KB_MAX_ACTIONS; a++) {
					tam_jtree *aj = tam_jtree_array_get_idx(acts, a);
					tam_jtree *ac = tam_jtree_object_get(aj, "code");
					if (ac && tam_jtree_is_type(ac, TAM_JTREE_INT))
						cell->extra_codes[cell->extra_count++] = tam_jtree_get_int(ac);
				}
			}

			cell->x = x;
			cell->y = y_cursor + y_off;
			cell->w = w;
			cell->h = h;
			x += w;
			if (x > board->width_units)
				board->width_units = x;
			if (cell->y + cell->h > board->height_units)
				board->height_units = cell->y + cell->h;
		}
		y_cursor += row_h + gap_after;
		if (y_cursor > board->height_units)
			board->height_units = y_cursor;
	}
	tam_jtree_put(doc);
	return board->cell_count > 0;
}

bool kb_resolve_board_from_dir(const char *dir, const char *sys_vendor,
	const char *sys_sku, struct kb_board *board)
{
	if (!dir || !*dir)
		return false;
	g_autofree char *idx_path = g_build_filename(dir, "index.json", NULL);
	g_autofree char *raw = NULL;
	gsize len = 0;
	if (!g_file_get_contents(idx_path, &raw, &len, NULL) || !raw) {
		g_autofree char *fb = g_build_filename(dir, "pc104-standin.json", NULL);
		return kb_load_board_json(fb, board, false, "fallback");
	}
	tam_jtree *reg = tam_jtree_parse_strict(raw, len, TAM_JTREE_OBJECT);
	tam_jtree *entries = tam_jtree_object_get(reg, "layouts");
	const char *chosen_file = NULL;
	const char *match_kind = "fallback";
	bool exact = false;

	if (kb.has_dev && tam_jtree_is_type(entries, TAM_JTREE_ARRAY)) {
		size_t n = tam_jtree_array_length(entries);
		/* 1. USB vendor:product */
		for (size_t i = 0; i < n && !chosen_file; i++) {
			tam_jtree *e = tam_jtree_array_get_idx(entries, i);
			tam_jtree *m = tam_jtree_object_get(e, "match");
			const char *v = tam_jtree_str(m, "vendor", "");
			const char *p = tam_jtree_str(m, "product", "");
			if (*v && *p && !g_ascii_strcasecmp(v, kb.cur_dev.vendor) &&
			    !g_ascii_strcasecmp(p, kb.cur_dev.product)) {
				chosen_file = tam_jtree_str(e, "file", NULL);
				match_kind = "usb-id";
				exact = true;
			}
		}
		/* 2. Laptop system SKU + bus + name */
		for (size_t i = 0; i < n && !chosen_file; i++) {
			tam_jtree *e = tam_jtree_array_get_idx(entries, i);
			tam_jtree *m = tam_jtree_object_get(e, "match");
			const char *sv = tam_jtree_str(m, "systemVendor", "");
			const char *ss = tam_jtree_str(m, "systemSku", "");
			const char *mb = tam_jtree_str(m, "bus", "");
			const char *np = tam_jtree_str(m, "namePattern", "");
			if (*sv && *ss && *mb && *np && sys_vendor && sys_sku &&
			    !g_ascii_strcasecmp(sv, sys_vendor) &&
			    !g_ascii_strcasecmp(ss, sys_sku) &&
			    !g_ascii_strcasecmp(mb, kb.cur_dev.bus) &&
			    !g_ascii_strcasecmp(np, kb.cur_dev.name)) {
				chosen_file = tam_jtree_str(e, "file", NULL);
				match_kind = "system-sku";
				exact = true;
			}
		}
		/* 3. Name pattern */
		g_autofree char *low_name = g_ascii_strdown(kb.cur_dev.name, -1);
		for (size_t i = 0; i < n && !chosen_file; i++) {
			tam_jtree *e = tam_jtree_array_get_idx(entries, i);
			tam_jtree *m = tam_jtree_object_get(e, "match");
			const char *ss = tam_jtree_str(m, "systemSku", "");
			const char *np = tam_jtree_str(m, "namePattern", "");
			if (!*ss && *np) {
				g_autofree char *low_np = g_ascii_strdown(np, -1);
				if (strstr(low_name, low_np)) {
					chosen_file = tam_jtree_str(e, "file", NULL);
					match_kind = "name-pattern";
					exact = true;
				}
			}
		}
	}

	g_autofree char *file_path = g_build_filename(dir,
		chosen_file ? chosen_file : "pc104-standin.json", NULL);
	bool ok = kb_load_board_json(file_path, board, exact, match_kind);
	tam_jtree_put(reg);
	return ok;
}

bool kb_resolve_and_load_board(struct kb_board *board)
{
	g_autofree char *dir = kb_find_layouts_dir();
	if (!dir)
		return false;
	g_autofree char *sys_vendor = read_trim("/sys/class/dmi/id/sys_vendor");
	g_autofree char *sys_sku = read_trim("/sys/class/dmi/id/product_sku");
	return kb_resolve_board_from_dir(dir, sys_vendor, sys_sku, board);
}

/* ---------- keysym -> evdev mapping & bind parsing ---------- */

static int keysym_to_evdev(const char *key)
{
	if (!key || !*key)
		return -1;
	if (g_str_has_prefix(key, "code:")) {
		long xkb = strtol(key + 5, NULL, 10);
		return xkb >= 8 ? (int)(xkb - 8) : -1;
	}
	if (g_str_has_prefix(key, "mouse:") || g_str_has_prefix(key, "mouse_"))
		return -1;

	/* Single ASCII letter */
	if (key[1] == '\0') {
		char c = (char)g_ascii_tolower(key[0]);
		static const struct { char ch; int ev; } single[] = {
			{'1',2},{'2',3},{'3',4},{'4',5},{'5',6},{'6',7},{'7',8},{'8',9},{'9',10},{'0',11},
			{'-',12},{'=',13},{'q',16},{'w',17},{'e',18},{'r',19},{'t',20},{'y',21},{'u',22},
			{'i',23},{'o',24},{'p',25},{'[',26},{']',27},{'a',30},{'s',31},{'d',32},{'f',33},
			{'g',34},{'h',35},{'j',36},{'k',37},{'l',38},{';',39},{'\'',40},{'`',41},{'\\',43},
			{'z',44},{'x',45},{'c',46},{'v',47},{'b',48},{'n',49},{'m',50},{',',51},{'.',52},{'/',53}
		};
		for (size_t i = 0; i < G_N_ELEMENTS(single); i++)
			if (single[i].ch == c)
				return single[i].ev;
	}

	static const struct { const char *sym; int ev; } named[] = {
		{"Escape", 1}, {"BackSpace", 14}, {"Tab", 15}, {"ISO_Left_Tab", 15},
		{"Return", 28}, {"space", 57}, {"Caps_Lock", 58},
		{"minus", 12}, {"equal", 13}, {"bracketleft", 26}, {"bracketright", 27},
		{"semicolon", 39}, {"apostrophe", 40}, {"grave", 41}, {"backslash", 43},
		{"comma", 51}, {"period", 52}, {"slash", 53},
		{"F1", 59}, {"F2", 60}, {"F3", 61}, {"F4", 62}, {"F5", 63}, {"F6", 64},
		{"F7", 65}, {"F8", 66}, {"F9", 67}, {"F10", 68}, {"F11", 87}, {"F12", 88},
		{"Num_Lock", 69}, {"Scroll_Lock", 70},
		{"KP_7", 71}, {"KP_8", 72}, {"KP_9", 73}, {"KP_Subtract", 74},
		{"KP_4", 75}, {"KP_5", 76}, {"KP_6", 77}, {"KP_Add", 78},
		{"KP_1", 79}, {"KP_2", 80}, {"KP_3", 81}, {"KP_0", 82}, {"KP_Decimal", 83},
		{"KP_Enter", 96}, {"KP_Divide", 98}, {"KP_Multiply", 55},
		{"Print", 99}, {"Pause", 119}, {"Home", 102}, {"Up", 103}, {"Prior", 104},
		{"Page_Up", 104}, {"Left", 105}, {"Right", 106}, {"End", 107},
		{"Down", 108}, {"Next", 109}, {"Page_Down", 109}, {"Insert", 110}, {"Delete", 111},
		{"Menu", 127}, {"Super_L", 125}, {"Super_R", 126},
		{"Control_L", 29}, {"Control_R", 97}, {"Shift_L", 42}, {"Shift_R", 54},
		{"Alt_L", 56}, {"Alt_R", 100},
		{"XF86AudioMute", 113}, {"XF86AudioLowerVolume", 114}, {"XF86AudioRaiseVolume", 115},
		{"XF86AudioMicMute", 190}, {"XF86MonBrightnessDown", 224}, {"XF86MonBrightnessUp", 225},
		{"XF86AudioPlay", 164}, {"XF86AudioNext", 163}, {"XF86AudioPrev", 165},
		{"XF86AudioStop", 166}, {"XF86Calculator", 140}, {"XF86Sleep", 142},
		{"XF86TouchpadToggle", 530}, {"XF86KbdBrightnessUp", 230}, {"XF86KbdBrightnessDown", 229}
	};
	for (size_t i = 0; i < G_N_ELEMENTS(named); i++)
		if (!g_ascii_strcasecmp(named[i].sym, key))
			return named[i].ev;
	return -1;
}

bool kb_cell_has_code(const struct kb_cell *c, int code)
{
	if (!c || code < 0)
		return false;
	if (c->code == code)
		return true;
	for (int i = 0; i < c->extra_count; i++)
		if (c->extra_codes[i] == code)
			return true;
	return false;
}

static bool board_has_code(const struct kb_board *b, int code)
{
	if (code < 0)
		return false;
	for (size_t i = 0; i < b->cell_count; i++)
		if (kb_cell_has_code(&b->cells[i], code))
			return true;
	return false;
}

static void refresh_bind_board_flags(void)
{
	for (size_t i = 0; i < kb.bind_count; i++)
		kb.binds[i].on_board = board_has_code(&kb.cur_board, kb.binds[i].evdev);
}

void kb_parse_binds_text(const char *text)
{
	kb.bind_count = 0;
	if (!text)
		return;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	for (size_t i = 0; lines[i] && kb.bind_count < KB_MAX_BINDS; i++) {
		if (!g_str_has_prefix(lines[i], "bind\t"))
			continue;
		struct kb_bind b;
		memset(&b, 0, sizeof(b));
		g_auto(GStrv) fields = g_strsplit(lines[i], "\t", -1);
		for (size_t j = 1; fields[j]; j++) {
			if (g_str_has_prefix(fields[j], "mods="))
				g_strlcpy(b.mods, fields[j] + 5, sizeof(b.mods));
			else if (g_str_has_prefix(fields[j], "key="))
				g_strlcpy(b.key, fields[j] + 4, sizeof(b.key));
			else if (g_str_has_prefix(fields[j], "action="))
				g_strlcpy(b.action, fields[j] + 7, sizeof(b.action));
			else if (g_str_has_prefix(fields[j], "desc="))
				g_strlcpy(b.desc, fields[j] + 5, sizeof(b.desc));
		}
		if (!b.key[0])
			continue;
		b.evdev = keysym_to_evdev(b.key);
		if (b.mods[0] && strcmp(b.mods, "none") != 0)
			snprintf(b.chord, sizeof(b.chord), "%s+%s", b.mods, b.key);
		else
			g_strlcpy(b.chord, b.key, sizeof(b.chord));
		if (!b.desc[0])
			g_strlcpy(b.desc, b.action, sizeof(b.desc));
		kb.binds[kb.bind_count++] = b;
	}
	kb.binds_loaded = true;
	refresh_bind_board_flags();
}
