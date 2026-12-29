/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "macro-private.h"

const char *g_argv0 = "tam-macro";

const char HELP_TOP[] =
	"usage: tam-macro [-h] [--version] {run,replace,sync,list,add,remove,import,export} ...\n"
	"\n"
	"Tamlinux text-expansion macro CLI and injection engine.\n"
	"\n"
	"positional arguments:\n"
	"  {run,replace,sync,list,add,remove,import,export}\n"
	"                        Subcommand to execute\n"
	"\n"
	"options:\n"
	"  -h, --help            show this help message and exit\n"
	"  --version             show program's version number and exit\n";

/* ========================================================================= */
/* Subcommands                                                               */
/* ========================================================================= */

static bool actions_mode_active(char **actions_file_out)
{
	char *af = get_actions_file();
	bool active = (access(af, F_OK) == 0);
	if (actions_file_out)
		*actions_file_out = af;
	else
		free(af);
	return active;
}

static void print_human_list(const struct macro_list *list)
{
	if (list->count == 0) {
		fputs("No macros configured.\n", stdout);
		return;
	}
	for (size_t i = 0; i < list->count; i++) {
		const struct macro_item *m = &list->items[i];
		/* Escape newlines as \n for preview. */
		tam_str_t flat = tam_str_new("");
		if (!flat) die_msg("out of memory");
		for (size_t j = 0; j < m->text_len; j++) {
			if (m->text[j] == '\n')
				flat = tam_str_cat(flat, "\\n");
			else
				flat = tam_str_cat_len(flat, &m->text[j], 1);
			if (!flat) die_msg("out of memory");
		}
		size_t flen = tam_str_len(flat);
		size_t nchars = utf8_char_count(flat, flen);
		printf("Meta + Alt + %s", m->key);
		if (m->description && m->description[0] != '\0')
			printf(" (%s)", m->description);
		fputs(": \"", stdout);
		if (nchars > 50) {
			size_t seen = 0, byte_end = 0;
			while (byte_end < flen) {
				unsigned char b = (unsigned char)flat[byte_end];
				size_t step = 1;
				if (b >= 0xf0) step = 4;
				else if (b >= 0xe0) step = 3;
				else if (b >= 0xc0) step = 2;
				if (seen == 47)
					break;
				byte_end += step;
				if (byte_end > flen) byte_end = flen;
				seen++;
			}
			fwrite(flat, 1, byte_end, stdout);
			fputs("...\"\n", stdout);
		} else {
			fwrite(flat, 1, flen, stdout);
			fputs("\"\n", stdout);
		}
		tam_str_free(flat);
	}
}

static int cmd_list(int argc, char **argv)
{
	bool as_json = false;
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "--json") == 0)
			as_json = true;
		else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		} else {
			die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
		}
	}

	struct macro_list list = {0};
	char *af = NULL;
	if (actions_mode_active(&af)) {
		tam_actions_t *set = load_actions_file_or_die(af);
		extract_macros_from_actions(set, &list);
		tam_actions_free(set);
	} else {
		char *mf = get_macros_file();
		load_macros_json_file(mf, &list);
		free(mf);
	}
	free(af);

	if (as_json) {
		char *js = encode_macros_json(&list, true);
		printf("%s\n", js);
		free(js);
	} else {
		print_human_list(&list);
	}
	macro_list_free(&list);
	return 0;
}

static int cmd_run(int argc, char **argv)
{
	const char *key_arg = NULL;
	const char *target = NULL;
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		} else if (strcmp(argv[i], "--target") == 0) {
			if (i + 1 >= argc)
				die_usage("tam-macro: error: argument --target: expected one argument");
			target = argv[++i];
		} else if (strncmp(argv[i], "--target=", 9) == 0) {
			target = argv[i] + 9;
		} else if (strncmp(argv[i], "--", 2) == 0) {
			die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
		} else if (!key_arg) {
			key_arg = argv[i];
		} else {
			die_usage("tam-macro: error: the following arguments are required: key");
		}
	}
	if (!key_arg)
		die_usage("tam-macro: error: the following arguments are required: key");

	char xkb[128], target_key[128];
	normalize_key_or_die(key_arg, xkb, sizeof(xkb), target_key, sizeof(target_key));

	char *mf = get_macros_file();
	char *lpath = lock_path_for(mf);
	int lfd = acquire_lock(lpath);
	free(lpath);

	struct macro_list list = {0};
	char *af = NULL;
	if (actions_mode_active(&af)) {
		tam_actions_t *set = load_actions_file_or_die(af);
		extract_macros_from_actions(set, &list);
		tam_actions_free(set);
	} else {
		load_macros_json_file(mf, &list);
	}
	free(af);
	free(mf);

	char *found_text = NULL;
	size_t found_len = 0;
	for (size_t i = 0; i < list.count; i++) {
		if (strcmp(list.items[i].key, target_key) == 0) {
			found_text = xstrndup(list.items[i].text, list.items[i].text_len);
			found_len = list.items[i].text_len;
			break;
		}
	}
	macro_list_free(&list);
	release_lock(lfd);

	if (!found_text)
		die_msg("No macro found for key: %s", key_arg);

	inject_text(found_text, found_len, target);
	free(found_text);
	return 0;
}

static void commit_actions_buf(const char *actions_file, const char *new_buf,
                               size_t new_len, bool remove_pane_lua)
{
	char *pane_file = get_pane_macros_file();
	struct file_backup b_act = {0}, b_pane = {0};
	backup_take(&b_act, actions_file);
	if (remove_pane_lua)
		backup_take(&b_pane, pane_file);

	char orig_err[512] = {0};
	bool ok = true;
	if (atomic_write_file(actions_file, new_buf, new_len,
	                      orig_err, sizeof(orig_err)) != 0) {
		ok = false;
	} else {
		if (remove_pane_lua && access(pane_file, F_OK) == 0)
			(void)unlink(pane_file);
		if (reload_config(orig_err, sizeof(orig_err)) != 0)
			ok = false;
	}

	if (!ok) {
		tam_str_t rec = tam_str_new("");
		char rerr[512];
		if (backup_restore(&b_act, rerr, sizeof(rerr)) != 0)
			rec = tam_str_cat(rec, rerr);
		if (remove_pane_lua && backup_restore(&b_pane, rerr, sizeof(rerr)) != 0) {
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
		backup_free(&b_act);
		if (remove_pane_lua)
			backup_free(&b_pane);
		free(pane_file);
		if (tam_str_len(rec) > 0) {
			char *rmsg = xstrdup(rec);
			tam_str_free(rec);
			die_msg("%s; recovery failed: %s", orig_err, rmsg);
		}
		tam_str_free(rec);
		die_msg("%s", orig_err);
	}

	backup_free(&b_act);
	if (remove_pane_lua)
		backup_free(&b_pane);
	free(pane_file);
}

static int cmd_add(int argc, char **argv)
{
	const char *pos[2] = {0};
	int npos = 0;
	const char *desc = "";

	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		} else if (strcmp(argv[i], "--desc") == 0) {
			if (i + 1 >= argc)
				die_usage("tam-macro: error: argument --desc: expected one argument");
			desc = argv[++i];
		} else if (strncmp(argv[i], "--desc=", 7) == 0) {
			desc = argv[i] + 7;
		} else if (strncmp(argv[i], "--", 2) == 0) {
			die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
		} else if (npos < 2) {
			pos[npos++] = argv[i];
		} else {
			die_usage("tam-macro: error: the following arguments are required: key, text");
		}
	}
	if (npos != 2)
		die_usage("tam-macro: error: the following arguments are required: key, text");

	char xkb[128], key_id[128];
	normalize_key_or_die(pos[0], xkb, sizeof(xkb), key_id, sizeof(key_id));

	size_t text_len = strlen(pos[1]);
	if (text_len == 0 || text_len > MAX_MACRO_TEXT ||
	    utf8_char_count(pos[1], text_len) > MAX_MACRO_TEXT)
		die_msg("Macro text must contain 1\xe2\x80\x93" "10,000 characters, without NUL");

	size_t desc_len = strlen(desc);
	if (utf8_char_count(desc, desc_len) > MAX_MACRO_DESC)
		die_msg("Description must contain at most 512 characters, without NUL");

	char *mf = get_macros_file();
	char *lpath = lock_path_for(mf);
	int lfd = acquire_lock(lpath);
	free(lpath);

	char *af = NULL;
	if (actions_mode_active(&af)) {
		size_t orig_len = 0;
		char *orig = tam_fs_read(af, TAM_ACTIONS_MAX_FILE_SIZE, &orig_len);
		if (!orig)
			die_msg("%s: %s", af, strerror(errno));
		char err[768] = {0};
		tam_actions_t *set = load_actions_buf(af, orig, orig_len, err, sizeof(err));
		if (!set) {
			free(orig);
			die_msg("%s", err);
		}
		struct macro_list existing = {0};
		extract_macros_from_actions(set, &existing);
		tam_actions_free(set);

		char action_id[128];
		make_macro_action_id(xkb, action_id, sizeof(action_id));
		for (size_t i = 0; i < existing.count; i++) {
			if (strcmp(existing.items[i].key, key_id) == 0 &&
			    existing.items[i].action_id) {
				snprintf(action_id, sizeof(action_id), "%s",
				         existing.items[i].action_id);
				break;
			}
		}
		macro_list_free(&existing);

		struct macro_item m = {
			.key = key_id,
			.xkb = xkb,
			.text = (char *)pos[1],
			.text_len = text_len,
			.description = (char *)desc,
		};
		char *new_buf = NULL;
		size_t new_len = 0;
		if (merge_macro_into_actions_buf(orig, orig_len, action_id, &m,
		                                 &new_buf, &new_len, err, sizeof(err)) != 0) {
			free(orig);
			die_msg("%s", err);
		}
		free(orig);

		tam_actions_t *checked = load_actions_buf(af, new_buf, new_len, err, sizeof(err));
		if (!checked) {
			free(new_buf);
			die_msg("%s", err);
		}
		tam_actions_free(checked);

		commit_actions_buf(af, new_buf, new_len, false);
		free(new_buf);
	} else {
		struct macro_list current = {0};
		load_macros_json_file(mf, &current);

		struct macro_list kept = {0};
		for (size_t i = 0; i < current.count; i++) {
			if (strcmp(current.items[i].key, key_id) != 0) {
				macro_list_push(&kept, current.items[i]);
				memset(&current.items[i], 0, sizeof(current.items[i]));
			}
		}
		macro_list_free(&current);

		if (kept.count >= MAX_MACROS) {
			macro_list_free(&kept);
			die_msg("Expected a list of at most 512 macros");
		}
		struct macro_item item = {
			.key = xstrdup(key_id),
			.xkb = xstrdup(xkb),
			.text = xstrndup(pos[1], text_len),
			.text_len = text_len,
			.description = trim_ascii_dup(desc, desc_len),
		};
		macro_list_push(&kept, item);
		commit_legacy_macros(&kept, true);
		macro_list_free(&kept);
	}

	free(af);
	free(mf);
	release_lock(lfd);
	return 0;
}

static int cmd_remove(int argc, char **argv)
{
	const char *key_arg = NULL;
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		} else if (strncmp(argv[i], "--", 2) == 0) {
			die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
		} else if (!key_arg) {
			key_arg = argv[i];
		} else {
			die_usage("tam-macro: error: the following arguments are required: key");
		}
	}
	if (!key_arg)
		die_usage("tam-macro: error: the following arguments are required: key");

	char xkb[128], key_id[128];
	normalize_key_or_die(key_arg, xkb, sizeof(xkb), key_id, sizeof(key_id));

	char *mf = get_macros_file();
	char *lpath = lock_path_for(mf);
	int lfd = acquire_lock(lpath);
	free(lpath);

	char *af = NULL;
	if (actions_mode_active(&af)) {
		size_t orig_len = 0;
		char *orig = tam_fs_read(af, TAM_ACTIONS_MAX_FILE_SIZE, &orig_len);
		if (!orig)
			die_msg("%s: %s", af, strerror(errno));
		char err[768] = {0};
		tam_actions_t *set = load_actions_buf(af, orig, orig_len, err, sizeof(err));
		if (!set) {
			free(orig);
			die_msg("%s", err);
		}
		struct macro_list existing = {0};
		extract_macros_from_actions(set, &existing);
		tam_actions_free(set);

		char *target_id = NULL;
		for (size_t i = 0; i < existing.count; i++) {
			if (strcmp(existing.items[i].key, key_id) == 0 &&
			    existing.items[i].action_id) {
				target_id = xstrdup(existing.items[i].action_id);
				break;
			}
		}
		macro_list_free(&existing);

		if (!target_id) {
			free(orig);
			die_msg("no macro found for key '%s'", key_arg);
		}

		char *new_buf = NULL;
		size_t new_len = 0;
		if (tam_actions_remove_entry_buf(orig, orig_len, target_id,
		                                 &new_buf, &new_len) != 0) {
			free(orig);
			free(target_id);
			die_msg("failed to remove action: %s", strerror(errno));
		}
		free(orig);
		free(target_id);

		tam_actions_t *checked = load_actions_buf(af, new_buf, new_len, err, sizeof(err));
		if (!checked) {
			free(new_buf);
			die_msg("%s", err);
		}
		tam_actions_free(checked);

		commit_actions_buf(af, new_buf, new_len, false);
		free(new_buf);
	} else {
		struct macro_list current = {0};
		load_macros_json_file(mf, &current);

		struct macro_list kept = {0};
		for (size_t i = 0; i < current.count; i++) {
			if (strcmp(current.items[i].key, key_id) != 0) {
				macro_list_push(&kept, current.items[i]);
				memset(&current.items[i], 0, sizeof(current.items[i]));
			}
		}
		size_t orig_count = current.count;
		macro_list_free(&current);

		if (kept.count == orig_count) {
			macro_list_free(&kept);
			die_msg("no macro found for key '%s'", key_arg);
		}
		commit_legacy_macros(&kept, true);
		macro_list_free(&kept);
	}

	free(af);
	free(mf);
	release_lock(lfd);
	return 0;
}

static int cmd_sync(int argc, char **argv)
{
	bool pane_only = false;
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "--pane-only") == 0)
			pane_only = true;
		else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		} else {
			die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
		}
	}

	char *mf = get_macros_file();
	char *lpath = lock_path_for(mf);
	int lfd = acquire_lock(lpath);
	free(lpath);

	char *af = NULL;
	if (actions_mode_active(&af)) {
		/* Actions file is active: validate it, remove any stale macros.lua,
		 * and reload tam-pane unless --pane-only. Never generate macros.lua. */
		tam_actions_t *set = load_actions_file_or_die(af);
		tam_actions_free(set);

		char *pane_file = get_pane_macros_file();
		if (access(pane_file, F_OK) == 0)
			(void)unlink(pane_file);
		free(pane_file);

		if (!pane_only) {
			char err[512];
			if (reload_config(err, sizeof(err)) != 0) {
				free(af);
				free(mf);
				release_lock(lfd);
				die_msg("%s", err);
			}
		}
	} else {
		struct macro_list macros = {0};
		load_macros_json_file(mf, &macros);
		if (!pane_only) {
			commit_legacy_macros(&macros, false);
		} else {
			char *pane_file = get_pane_macros_file();
			char *content = generated_pane_lua(&macros);
			size_t clen = strlen(content);
			bool same = false;
			if (access(pane_file, F_OK) == 0) {
				size_t olen = 0;
				char *old = tam_fs_read(pane_file, 16 * 1024 * 1024, &olen);
				if (old && olen == clen && memcmp(old, content, clen) == 0)
					same = true;
				free(old);
			}
			if (!same) {
				char err[512];
				if (atomic_write_file(pane_file, content, clen,
				                      err, sizeof(err)) != 0) {
					free(content);
					free(pane_file);
					macro_list_free(&macros);
					free(af);
					free(mf);
					release_lock(lfd);
					die_msg("%s", err);
				}
			}
			free(content);
			free(pane_file);
		}
		macro_list_free(&macros);
	}

	free(af);
	free(mf);
	release_lock(lfd);
	return 0;
}

static bool macro_lists_equal(const struct macro_list *a, const struct macro_list *b)
{
	if (a->count != b->count)
		return false;
	for (size_t i = 0; i < a->count; i++) {
		if (strcmp(a->items[i].key, b->items[i].key) != 0 ||
		    a->items[i].text_len != b->items[i].text_len ||
		    memcmp(a->items[i].text, b->items[i].text, a->items[i].text_len) != 0 ||
		    strcmp(a->items[i].description, b->items[i].description) != 0)
			return false;
	}
	return true;
}

static int cmd_replace(int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		}
		die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
	}

	char *af = NULL;
	if (actions_mode_active(&af)) {
		char *msg = xstrdup(af);
		free(af);
		die_msg("Macros have been imported into the actions file (%s); "
		        "'replace' is refused to avoid losing actions. "
		        "Edit the actions file or run 'tam-macro export' instead.", msg);
	}
	free(af);

	size_t in_len = 0;
	char *input = tam_fd_read_all(STDIN_FILENO, MAX_REPLACE_STDIN, &in_len);
	if (!input)
		die_msg("failed to read stdin: %s", strerror(errno));

	tam_json_t j;
	if (tam_json_init(&j, input, in_len, NULL) != 0 ||
	    tam_json_next(&j) != TAM_JSON_OBJECT_START) {
		free(input);
		die_msg("Expecting value: line 1 column 1 (char 0)");
	}

	struct macro_list expected = {0}, next_macros = {0};
	bool has_expected = false, has_macros = false;
	char err[256] = {0};

	while (true) {
		tam_json_type_t tok = tam_json_next(&j);
		if (tok == TAM_JSON_OBJECT_END)
			break;
		if (tok != TAM_JSON_KEY) {
			free(input);
			macro_list_free(&expected);
			macro_list_free(&next_macros);
			die_msg("Expecting value: line 1 column 1 (char 0)");
		}
		if (tam_json_string_eq_cstr(&j, "expected")) {
			macro_list_free(&expected);
			if (parse_macro_array_from_reader(&j, &expected, err, sizeof(err)) != 0) {
				free(input);
				macro_list_free(&expected);
				macro_list_free(&next_macros);
				die_msg("%s", err);
			}
			has_expected = true;
		} else if (tam_json_string_eq_cstr(&j, "macros")) {
			macro_list_free(&next_macros);
			if (parse_macro_array_from_reader(&j, &next_macros, err, sizeof(err)) != 0) {
				free(input);
				macro_list_free(&expected);
				macro_list_free(&next_macros);
				die_msg("%s", err);
			}
			has_macros = true;
		} else {
			if (tam_json_skip(&j) != 0) {
				free(input);
				macro_list_free(&expected);
				macro_list_free(&next_macros);
				die_msg("Expecting value: line 1 column 1 (char 0)");
			}
		}
	}
	if (tam_json_next(&j) != TAM_JSON_END) {
		free(input);
		macro_list_free(&expected);
		macro_list_free(&next_macros);
		die_msg("Expecting value: line 1 column 1 (char 0)");
	}
	free(input);

	if (!has_expected || !has_macros) {
		macro_list_free(&expected);
		macro_list_free(&next_macros);
		die_msg("Expected a list of at most 512 macros");
	}

	char *mf = get_macros_file();
	char *lpath = lock_path_for(mf);
	int lfd = acquire_lock(lpath);
	free(lpath);

	struct macro_list current = {0};
	load_macros_json_file(mf, &current);
	if (!macro_lists_equal(&expected, &current)) {
		macro_list_free(&current);
		macro_list_free(&expected);
		macro_list_free(&next_macros);
		free(mf);
		release_lock(lfd);
		die_msg("Macros changed in another window. Reopen the editor and try again.");
	}
	macro_list_free(&current);
	macro_list_free(&expected);

	commit_legacy_macros(&next_macros, true);
	macro_list_free(&next_macros);

	struct macro_list saved = {0};
	load_macros_json_file(mf, &saved);
	char *out = encode_macros_json(&saved, false);
	printf("%s\n", out);
	free(out);
	macro_list_free(&saved);
	free(mf);
	release_lock(lfd);
	return 0;
}

static void check_pane_supports_actions(void)
{
	const char *args[] = { "actions", NULL };
	char *out = NULL;
	char err[512] = {0};
	if (checked_pane(args, &out, err, sizeof(err)) != 0) {
		die_msg("Cannot import: running tam-pane did not answer the actions query (%s)",
		        err);
	}
	bool valid = (strncmp(out, "actions\t", 8) == 0);
	free(out);
	if (!valid) {
		die_msg("Cannot import: running tam-pane returned an unexpected reply to the actions query");
	}
}

static int cmd_import(int argc, char **argv)
{
	bool preview = false;
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "--preview") == 0 || strcmp(argv[i], "--dry-run") == 0)
			preview = true;
		else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		} else {
			die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
		}
	}

	if (!preview)
		check_pane_supports_actions();

	char *mf = get_macros_file();
	char *af = get_actions_file();
	int lfd = -1;
	if (!preview) {
		char *lpath = lock_path_for(mf);
		lfd = acquire_lock(lpath);
		free(lpath);
	}

	struct macro_list macros = {0};
	load_macros_json_file(mf, &macros);

	char *buf = NULL;
	size_t buf_len = 0;
	struct macro_list existing_actions = {0};
	if (access(af, F_OK) == 0) {
		buf = tam_fs_read(af, TAM_ACTIONS_MAX_FILE_SIZE, &buf_len);
		if (!buf) {
			macro_list_free(&macros);
			release_lock(lfd);
			die_msg("%s: %s", af, strerror(errno));
		}
		char err[768] = {0};
		tam_actions_t *set = load_actions_buf(af, buf, buf_len, err, sizeof(err));
		if (!set) {
			free(buf);
			macro_list_free(&macros);
			release_lock(lfd);
			die_msg("%s", err);
		}
		extract_macros_from_actions(set, &existing_actions);
		tam_actions_free(set);
	}

	char err[768] = {0};
	for (size_t i = 0; i < macros.count; i++) {
		char action_id[128];
		make_macro_action_id(macros.items[i].xkb, action_id, sizeof(action_id));
		for (size_t j = 0; j < existing_actions.count; j++) {
			if (strcmp(existing_actions.items[j].key, macros.items[i].key) == 0 &&
			    existing_actions.items[j].action_id) {
				snprintf(action_id, sizeof(action_id), "%s",
				         existing_actions.items[j].action_id);
				break;
			}
		}
		char *next_buf = NULL;
		size_t next_len = 0;
		if (merge_macro_into_actions_buf(buf, buf_len, action_id, &macros.items[i],
		                                 &next_buf, &next_len, err, sizeof(err)) != 0) {
			free(buf);
			macro_list_free(&existing_actions);
			macro_list_free(&macros);
			release_lock(lfd);
			die_msg("%s", err);
		}
		free(buf);
		buf = next_buf;
		buf_len = next_len;
	}
	macro_list_free(&existing_actions);
	macro_list_free(&macros);

	if (!buf) {
		buf = xstrdup("version 1\n");
		buf_len = strlen(buf);
	}

	tam_actions_t *checked = load_actions_buf(af, buf, buf_len, err, sizeof(err));
	if (!checked) {
		free(buf);
		release_lock(lfd);
		die_msg("%s", err);
	}
	tam_actions_free(checked);

	if (preview) {
		fwrite(buf, 1, buf_len, stdout);
		free(buf);
		free(af);
		free(mf);
		return 0;
	}

	commit_actions_buf(af, buf, buf_len, true);
	free(buf);
	free(af);
	free(mf);
	release_lock(lfd);
	return 0;
}

static int cmd_export(int argc, char **argv)
{
	const char *output_path = NULL;
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fputs(HELP_TOP, stdout);
			return 0;
		} else if (strcmp(argv[i], "--output") == 0) {
			if (i + 1 >= argc)
				die_usage("tam-macro: error: argument --output: expected one argument");
			output_path = argv[++i];
		} else if (strncmp(argv[i], "--output=", 9) == 0) {
			output_path = argv[i] + 9;
		} else {
			die_usage("tam-macro: error: unrecognized arguments: %s", argv[i]);
		}
	}

	char *af = get_actions_file();
	if (access(af, F_OK) != 0) {
		char *copy = xstrdup(af);
		free(af);
		die_msg("Actions file not found: %s", copy);
	}

	tam_actions_t *set = load_actions_file_or_die(af);
	free(af);

	struct macro_list list = {0};
	extract_macros_from_actions(set, &list);
	tam_actions_free(set);

	char *raw = encode_macros_json(&list, true);
	macro_list_free(&list);

	tam_str_t out = tam_str_new(raw);
	free(raw);
	out = tam_str_cat(out, "\n");
	if (!out)
		die_msg("out of memory");

	if (output_path) {
		char err[512];
		if (atomic_write_file(output_path, out, tam_str_len(out),
		                      err, sizeof(err)) != 0) {
			tam_str_free(out);
			die_msg("%s", err);
		}
	} else {
		fwrite(out, 1, tam_str_len(out), stdout);
	}
	tam_str_free(out);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc > 0 && argv[0])
		g_argv0 = argv[0];

	if (argc < 2) {
		fputs(HELP_TOP, stderr);
		return 1;
	}

	const char *sub = argv[1];
	if (strcmp(sub, "--version") == 0) {
		printf("tam-macro %s\n", TAM_MACRO_VERSION);
		return 0;
	}
	if (strcmp(sub, "-h") == 0 || strcmp(sub, "--help") == 0) {
		fputs(HELP_TOP, stdout);
		return 0;
	}

	if (strcmp(sub, "run") == 0)
		return cmd_run(argc - 2, argv + 2);
	if (strcmp(sub, "replace") == 0)
		return cmd_replace(argc - 2, argv + 2);
	if (strcmp(sub, "sync") == 0)
		return cmd_sync(argc - 2, argv + 2);
	if (strcmp(sub, "list") == 0)
		return cmd_list(argc - 2, argv + 2);
	if (strcmp(sub, "add") == 0)
		return cmd_add(argc - 2, argv + 2);
	if (strcmp(sub, "remove") == 0)
		return cmd_remove(argc - 2, argv + 2);
	if (strcmp(sub, "import") == 0)
		return cmd_import(argc - 2, argv + 2);
	if (strcmp(sub, "export") == 0)
		return cmd_export(argc - 2, argv + 2);

	fputs(HELP_TOP, stderr);
	return 1;
}
