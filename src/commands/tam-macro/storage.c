/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "macro-private.h"

/* ========================================================================= */
/* JSON parsing & formatting (macros.json and replace)                       */
/* ========================================================================= */

int parse_macro_array_from_reader(tam_json_t *j, struct macro_list *out,
                                         char *err, size_t err_cap)
{
	tam_json_type_t tok = tam_json_next(j);
	if (tok != TAM_JSON_ARRAY_START) {
		snprintf(err, err_cap, "Expected a list of at most 512 macros");
		return -1;
	}

	while (true) {
		tok = tam_json_next(j);
		if (tok == TAM_JSON_ARRAY_END)
			break;
		if (tok != TAM_JSON_OBJECT_START) {
			snprintf(err, err_cap, "Invalid macro record");
			return -1;
		}
		if (out->count >= MAX_MACROS) {
			snprintf(err, err_cap, "Expected a list of at most 512 macros");
			return -1;
		}

		char *raw_key = NULL;
		size_t raw_key_len = 0;
		bool has_key = false;
		bool key_bad_type = false;

		char *raw_text = NULL;
		size_t raw_text_len = 0;
		bool has_text = false;
		bool text_bad_type = false;

		char *raw_desc = NULL;
		size_t raw_desc_len = 0;
		bool has_desc = false;
		bool desc_bad_type = false;

		while (true) {
			tok = tam_json_next(j);
			if (tok == TAM_JSON_OBJECT_END)
				break;
			if (tok != TAM_JSON_KEY) {
				free(raw_key);
				free(raw_text);
				free(raw_desc);
				snprintf(err, err_cap, "Expecting value: line 1 column 1 (char 0)");
				return -1;
			}
			bool is_k = tam_json_string_eq_cstr(j, "key");
			bool is_t = !is_k && tam_json_string_eq_cstr(j, "text");
			bool is_d = !is_k && !is_t && tam_json_string_eq_cstr(j, "description");

			if (is_k || is_t || is_d) {
				tok = tam_json_next(j);
				if (tok == TAM_JSON_STRING) {
					size_t slen = 0;
					char *s = tam_json_string_dup(j, &slen);
					if (!s)
						die_msg("out of memory");
					if (is_k) {
						free(raw_key);
						raw_key = s;
						raw_key_len = slen;
						has_key = true;
					} else if (is_t) {
						free(raw_text);
						raw_text = s;
						raw_text_len = slen;
						has_text = true;
					} else {
						free(raw_desc);
						raw_desc = s;
						raw_desc_len = slen;
						has_desc = true;
					}
				} else if (tok == TAM_JSON_NULL) {
					/* Treat null like missing/empty to match Lua `item.x or ""`. */
				} else if (tok == TAM_JSON_ERROR || tok == TAM_JSON_END) {
					free(raw_key);
					free(raw_text);
					free(raw_desc);
					snprintf(err, err_cap, "Expecting value: line 1 column 1 (char 0)");
					return -1;
				} else {
					if (tam_json_skip(j) != 0) {
						free(raw_key);
						free(raw_text);
						free(raw_desc);
						snprintf(err, err_cap, "Expecting value: line 1 column 1 (char 0)");
						return -1;
					}
					if (is_k) key_bad_type = true;
					else if (is_t) text_bad_type = true;
					else desc_bad_type = true;
				}
			} else {
				if (tam_json_skip(j) != 0) {
					free(raw_key);
					free(raw_text);
					free(raw_desc);
					snprintf(err, err_cap, "Expecting value: line 1 column 1 (char 0)");
					return -1;
				}
			}
		}

		if (key_bad_type) {
			free(raw_key);
			free(raw_text);
			free(raw_desc);
			snprintf(err, err_cap, "Key must be text");
			return -1;
		}
		if (raw_key && memchr(raw_key, '\0', raw_key_len) != NULL) {
			free(raw_key);
			free(raw_text);
			free(raw_desc);
			snprintf(err, err_cap, "Unknown key: ");
			return -1;
		}

		char xkb[128], key_id[128];
		const char *kstr = has_key ? raw_key : "";
		if (normalize_key(kstr, xkb, sizeof(xkb), key_id, sizeof(key_id),
		                  err, err_cap) != 0) {
			free(raw_key);
			free(raw_text);
			free(raw_desc);
			return -1;
		}
		free(raw_key);

		for (size_t i = 0; i < out->count; i++) {
			if (strcmp(out->items[i].key, key_id) == 0) {
				free(raw_text);
				free(raw_desc);
				snprintf(err, err_cap, "Duplicate macro key: %s", key_id);
				return -1;
			}
		}

		if (text_bad_type || !has_text || raw_text_len == 0 ||
		    raw_text_len > MAX_MACRO_TEXT ||
		    memchr(raw_text, '\0', raw_text_len) != NULL ||
		    utf8_char_count(raw_text, raw_text_len) > MAX_MACRO_TEXT) {
			free(raw_text);
			free(raw_desc);
			snprintf(err, err_cap,
			         "Macro text must contain 1\xe2\x80\x93" "10,000 characters, without NUL");
			return -1;
		}

		if (desc_bad_type ||
		    (has_desc && (memchr(raw_desc, '\0', raw_desc_len) != NULL ||
		                  utf8_char_count(raw_desc, raw_desc_len) > MAX_MACRO_DESC))) {
			free(raw_text);
			free(raw_desc);
			snprintf(err, err_cap,
			         "Description must contain at most 512 characters, without NUL");
			return -1;
		}

		struct macro_item item = {0};
		item.key = xstrdup(key_id);
		item.xkb = xstrdup(xkb);
		item.text = raw_text;
		item.text_len = raw_text_len;
		item.description = has_desc ? trim_ascii_dup(raw_desc, raw_desc_len) : xstrdup("");
		free(raw_desc);
		macro_list_push(out, item);
	}

	return 0;
}

void load_macros_json_file(const char *path, struct macro_list *out)
{
	if (access(path, F_OK) != 0)
		return;
	size_t len = 0;
	char *data = tam_fs_read(path, MAX_REPLACE_STDIN, &len);
	if (!data)
		die_msg("%s: %s", path, strerror(errno));

	tam_json_t j;
	if (tam_json_init(&j, data, len, NULL) != 0) {
		free(data);
		die_msg("Expecting value: line 1 column 1 (char 0)");
	}

	char err[256] = {0};
	if (parse_macro_array_from_reader(&j, out, err, sizeof(err)) != 0) {
		free(data);
		macro_list_free(out);
		die_msg("%s", err);
	}
	if (tam_json_next(&j) != TAM_JSON_END) {
		free(data);
		macro_list_free(out);
		die_msg("Expecting value: line 1 column 1 (char 0)");
	}
	free(data);
}

char *encode_macros_json(const struct macro_list *list, bool pretty)
{
	if (list->count == 0)
		return xstrdup("[]");

	tam_str_t s = tam_str_new("[");
	if (!s)
		die_msg("out of memory");

	for (size_t i = 0; i < list->count; i++) {
		const struct macro_item *m = &list->items[i];
		if (i > 0) {
			tam_str_t t = tam_str_cat(s, pretty ? "," : ", ");
			if (!t)
				die_msg("out of memory");
			s = t;
		}
		if (pretty) {
			tam_str_t t = tam_str_cat(s, "\n  {\n    \"key\": ");
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat_json_str(s, m->key);
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat(s, ",\n    \"text\": ");
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat_json_str(s, m->text);
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat(s, ",\n    \"description\": ");
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat_json_str(s, m->description);
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat(s, "\n  }");
			if (!t) die_msg("out of memory");
			s = t;
		} else {
			tam_str_t t = tam_str_cat(s, "{\"key\": ");
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat_json_str(s, m->key);
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat(s, ", \"text\": ");
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat_json_str(s, m->text);
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat(s, ", \"description\": ");
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat_json_str(s, m->description);
			if (!t) die_msg("out of memory");
			s = t;
			t = tam_str_cat(s, "}");
			if (!t) die_msg("out of memory");
			s = t;
		}
	}

	tam_str_t t = tam_str_cat(s, pretty ? "\n]" : "]");
	if (!t)
		die_msg("out of memory");
	s = t;
	char *res = xstrdup(s);
	tam_str_free(s);
	return res;
}

/* ========================================================================= */
/* Generated tam-pane/macros.lua (legacy mode, byte-identical to Lua)        */
/* ========================================================================= */

static tam_str_t cat_lua_string(tam_str_t s, const char *text)
{
	tam_str_t t = tam_str_cat(s, "\"");
	if (!t) die_msg("out of memory");
	s = t;
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		if (*p == '"' || *p == '\\') {
			char buf[2] = { '\\', (char)*p };
			t = tam_str_cat_len(s, buf, 2);
		} else if (*p < 32 || *p == 127) {
			char buf[8];
			snprintf(buf, sizeof(buf), "\\%03u", (unsigned)*p);
			t = tam_str_cat(s, buf);
		} else {
			t = tam_str_cat_len(s, p, 1);
		}
		if (!t) die_msg("out of memory");
		s = t;
	}
	t = tam_str_cat(s, "\"");
	if (!t) die_msg("out of memory");
	return t;
}

static bool shlex_is_safe_char(unsigned char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
	       (c >= '0' && c <= '9') ||
	       c == '@' || c == '+' || c == '=' || c == ':' ||
	       c == ',' || c == '.' || c == '/' || c == '-';
}

static char *shlex_join3(const char *a, const char *b, const char *c)
{
	const char *args[3] = { a, b, c };
	tam_str_t s = tam_str_new("");
	if (!s) die_msg("out of memory");
	for (int i = 0; i < 3; i++) {
		if (i > 0) {
			tam_str_t t = tam_str_cat(s, " ");
			if (!t) die_msg("out of memory");
			s = t;
		}
		const char *arg = args[i];
		if (arg[0] == '\0') {
			tam_str_t t = tam_str_cat(s, "''");
			if (!t) die_msg("out of memory");
			s = t;
			continue;
		}
		bool needs_quote = false;
		for (const unsigned char *p = (const unsigned char *)arg; *p; p++) {
			if (!shlex_is_safe_char(*p)) {
				needs_quote = true;
				break;
			}
		}
		if (!needs_quote) {
			tam_str_t t = tam_str_cat(s, arg);
			if (!t) die_msg("out of memory");
			s = t;
		} else {
			tam_str_t t = tam_str_cat(s, "'");
			if (!t) die_msg("out of memory");
			s = t;
			for (const char *p = arg; *p; p++) {
				if (*p == '\'')
					t = tam_str_cat(s, "'\\''");
				else
					t = tam_str_cat_len(s, p, 1);
				if (!t) die_msg("out of memory");
				s = t;
			}
			t = tam_str_cat(s, "'");
			if (!t) die_msg("out of memory");
			s = t;
		}
	}
	char *res = xstrdup(s);
	tam_str_free(s);
	return res;
}

char *generated_pane_lua(const struct macro_list *list)
{
	char *entry = macro_entry_path();
	tam_str_t s = tam_str_new(
		"-- Generated by tam-macro for tam-pane. Meta+Alt assignments take precedence.\n");
	if (!s) die_msg("out of memory");

	for (size_t i = 0; i < list->count; i++) {
		const struct macro_item *m = &list->items[i];
		char chord[160];
		snprintf(chord, sizeof(chord), "Meta+Alt+%s", m->xkb);
		char *command = shlex_join3(entry, "run", m->xkb);
		const char *label = (m->description && m->description[0] != '\0')
		                        ? m->description : m->key;
		tam_str_t desc = tam_str_new("Macro: ");
		if (!desc) die_msg("out of memory");
		desc = tam_str_cat(desc, label);
		if (!desc) die_msg("out of memory");

		tam_str_t t = tam_str_cat(s, "tp.bind(");
		if (!t) die_msg("out of memory");
		s = cat_lua_string(t, chord);
		t = tam_str_cat(s, ", tp.dsp.spawn(");
		if (!t) die_msg("out of memory");
		s = cat_lua_string(t, command);
		t = tam_str_cat(s, ", true), { release = true, desc = ");
		if (!t) die_msg("out of memory");
		s = cat_lua_string(t, desc);
		t = tam_str_cat(s, " })\n");
		if (!t) die_msg("out of memory");
		s = t;

		free(command);
		tam_str_free(desc);
	}

	free(entry);
	char *res = xstrdup(s);
	tam_str_free(s);
	return res;
}

/* ========================================================================= */
/* Actions file helpers (libtam-actions)                                     */
/* ========================================================================= */

static void format_first_diag(const struct tam_action_diag_list *diags,
                              char *err, size_t err_cap)
{
	for (size_t i = 0; i < diags->count; i++) {
		const struct tam_action_diag *d = &diags->items[i];
		if (d->level == TAM_ACTION_DIAG_ERROR) {
			const char *file = d->file[0] ? d->file : "<actions>";
			const char *msg = d->message[0]
			                      ? d->message
			                      : tam_actions_diag_code_name(d->code);
			if (d->line > 0)
				snprintf(err, err_cap, "%s:%u: %s", file, d->line, msg);
			else
				snprintf(err, err_cap, "%s: %s", file, msg);
			return;
		}
	}
	snprintf(err, err_cap, "failed to load actions file");
}

tam_actions_t *load_actions_buf(const char *path, const char *data,
                                       size_t len, char *err, size_t err_cap)
{
	struct tam_action_source src = {
		.layer = TAM_ACTION_LAYER_USER,
		.path = path,
		.data = data,
		.len = len,
	};
	tam_actions_t *set = NULL;
	struct tam_action_diag_list diags = {0};
	if (tam_actions_load_sources(&src, 1, &set, &diags) != 0) {
		format_first_diag(&diags, err, err_cap);
		tam_action_diag_list_free(&diags);
		return NULL;
	}
	tam_action_diag_list_free(&diags);
	return set;
}

tam_actions_t *load_actions_file_or_die(const char *actions_file)
{
	size_t len = 0;
	char *data = tam_fs_read(actions_file, TAM_ACTIONS_MAX_FILE_SIZE, &len);
	if (!data)
		die_msg("%s: %s", actions_file, strerror(errno));
	char err[768] = {0};
	tam_actions_t *set = load_actions_buf(actions_file, data, len, err, sizeof(err));
	free(data);
	if (!set)
		die_msg("%s", err);
	return set;
}

static bool extract_macro_key_from_entry(const struct tam_action_entry *e,
                                         char *xkb_out, size_t xkb_cap,
                                         char *id_out, size_t id_cap)
{
	if (!e || e->disabled || !e->context || strcmp(e->context, "editor") != 0 ||
	    e->kind != TAM_ACTION_TEXT)
		return false;

	for (size_t i = 0; i < e->trigger_count; i++) {
		const struct tam_action_trigger *tr = &e->triggers[i];
		if (tr->kind == TAM_ACTION_TRIGGER_CHORD &&
		    tr->chord.mods == (TAM_ACTION_MOD_META | TAM_ACTION_MOD_ALT)) {
			char raw[128];
			if (tr->chord.keycode != 0) {
				snprintf(raw, sizeof(raw), "code:%u", tr->chord.keycode);
			} else if (tam_keysym_to_name(tr->chord.keysym, raw, sizeof(raw)) < 0) {
				continue;
			}
			char err[128];
			if (normalize_key(raw, xkb_out, xkb_cap, id_out, id_cap,
			                  err, sizeof(err)) == 0)
				return true;
		}
	}
	return false;
}

void extract_macros_from_actions(const tam_actions_t *set,
                                        struct macro_list *out)
{
	size_t n = tam_actions_count(set);
	for (size_t i = 0; i < n; i++) {
		const struct tam_action_entry *e = tam_actions_get(set, i);
		char xkb[128], key_id[128];
		if (!extract_macro_key_from_entry(e, xkb, sizeof(xkb),
		                                  key_id, sizeof(key_id)))
			continue;

		struct macro_item item = {0};
		item.key = xstrdup(key_id);
		item.xkb = xstrdup(xkb);
		item.text = xstrndup(e->text ? e->text : "", e->text_len);
		item.text_len = e->text_len;
		if (e->title && e->id && strcmp(e->title, e->id) != 0)
			item.description = xstrdup(e->title);
		else
			item.description = xstrdup("");
		item.action_id = e->id ? xstrdup(e->id) : NULL;
		macro_list_push(out, item);
	}
}

static char *sanitize_action_title(const char *desc)
{
	if (!desc)
		return NULL;
	char *trimmed = trim_ascii_dup(desc, strlen(desc));
	if (trimmed[0] == '\0') {
		free(trimmed);
		return NULL;
	}
	for (char *p = trimmed; *p; p++) {
		unsigned char c = (unsigned char)*p;
		if (c < 0x20 || c == 0x7f)
			*p = ' ';
	}
	return trimmed;
}

/* Merge a single macro into an in-memory actions buffer via libtam-actions. */
int merge_macro_into_actions_buf(const char *src, size_t src_len,
                                        const char *action_id,
                                        const struct macro_item *m,
                                        char **out_buf, size_t *out_len,
                                        char *err, size_t err_cap)
{
	char chord_spec[160];
	snprintf(chord_spec, sizeof(chord_spec), "Meta+Alt+%s", m->xkb);

	struct tam_action_write_trigger trig = {
		.kind = TAM_ACTION_TRIGGER_CHORD,
		.spec = chord_spec,
		.replace = false,
	};
	char *title = sanitize_action_title(m->description);
	struct tam_action_write_spec spec = {
		.id = action_id,
		.replace = false,
		.title = title,
		.context = "editor",
		.triggers = &trig,
		.trigger_count = 1,
		.kind = TAM_ACTION_TEXT,
		.text = m->text,
		.text_len = m->text_len,
	};

	int rc = tam_actions_write_entry_buf(src, src_len, &spec, out_buf, out_len);
	free(title);
	if (rc != 0) {
		snprintf(err, err_cap, "failed to format action '%s': %s",
		         action_id, strerror(errno));
		return -1;
	}
	return 0;
}

/* ========================================================================= */
/* Legacy commit with rollback                                               */
/* ========================================================================= */

void backup_take(struct file_backup *b, const char *path)
{
	memset(b, 0, sizeof(*b));
	b->path = xstrdup(path);
	if (access(path, F_OK) == 0) {
		b->data = tam_fs_read(path, 16 * 1024 * 1024, &b->len);
		if (!b->data)
			die_msg("%s: %s", path, strerror(errno));
		b->existed = true;
	}
}

void backup_free(struct file_backup *b)
{
	free(b->path);
	free(b->data);
	memset(b, 0, sizeof(*b));
}

int backup_restore(const struct file_backup *b, char *err, size_t err_cap)
{
	if (!b->existed) {
		if (access(b->path, F_OK) == 0 && unlink(b->path) != 0) {
			snprintf(err, err_cap, "could not restore %s: %s",
			         b->path, strerror(errno));
			return -1;
		}
		return 0;
	}
	char werr[256];
	if (atomic_write_file(b->path, b->data, b->len, werr, sizeof(werr)) != 0) {
		snprintf(err, err_cap, "could not restore %s: %s", b->path, werr);
		return -1;
	}
	return 0;
}

void commit_legacy_macros(const struct macro_list *list, bool save_json)
{
	char *json_file = get_macros_file();
	char *pane_file = get_pane_macros_file();

	struct file_backup b_pane = {0}, b_json = {0};
	backup_take(&b_pane, pane_file);
	if (save_json)
		backup_take(&b_json, json_file);

	char *lua_text = generated_pane_lua(list);
	char *json_text = NULL;
	if (save_json) {
		char *raw = encode_macros_json(list, true);
		tam_str_t s = tam_str_new(raw);
		free(raw);
		s = tam_str_cat(s, "\n");
		if (!s) die_msg("out of memory");
		json_text = xstrdup(s);
		tam_str_free(s);
	}

	char orig_err[512] = {0};
	bool ok = true;
	if (atomic_write_file(pane_file, lua_text, strlen(lua_text),
	                      orig_err, sizeof(orig_err)) != 0) {
		ok = false;
	} else if (save_json && atomic_write_file(json_file, json_text, strlen(json_text),
	                                          orig_err, sizeof(orig_err)) != 0) {
		ok = false;
	} else if (reload_config(orig_err, sizeof(orig_err)) != 0) {
		ok = false;
	}

	free(lua_text);
	free(json_text);

	if (!ok) {
		tam_str_t rec = tam_str_new("");
		char rerr[512];
		if (backup_restore(&b_pane, rerr, sizeof(rerr)) != 0) {
			rec = tam_str_cat(rec, rerr);
		}
		if (save_json && backup_restore(&b_json, rerr, sizeof(rerr)) != 0) {
			if (tam_str_len(rec) > 0)
				rec = tam_str_cat(rec, "; ");
			rec = tam_str_cat(rec, rerr);
		}
		if (reload_config(rerr, sizeof(rerr)) != 0) {
			if (tam_str_len(rec) > 0)
				rec = tam_str_cat(rec, "; ");
			rec = tam_str_cat(rec, "could not reload restored bindings: ");
			rec = tam_str_cat(rec, rerr);
		}
		backup_free(&b_pane);
		if (save_json)
			backup_free(&b_json);
		free(json_file);
		free(pane_file);
		if (tam_str_len(rec) > 0) {
			char *rmsg = xstrdup(rec);
			tam_str_free(rec);
			die_msg("%s; recovery failed: %s", orig_err, rmsg);
		}
		tam_str_free(rec);
		die_msg("%s", orig_err);
	}

	backup_free(&b_pane);
	if (save_json)
		backup_free(&b_json);
	free(json_file);
	free(pane_file);
}
