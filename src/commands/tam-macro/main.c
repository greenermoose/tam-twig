/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tam-macro -- Tamlinux text-expansion macro CLI and injection engine. */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <tam.h>
#include <tam_actions.h>
#include <tam_keymap.h>

#define TAM_MACRO_VERSION "0.5.1"
#define MAX_MACROS        512u
#define MAX_MACRO_TEXT    10000u
#define MAX_MACRO_DESC    512u
#define MAX_REPLACE_STDIN 6000001u

struct macro_item {
	char *key;         /* Uppercase normalized key identity (e.g. "M", "SLASH", "CODE:38") */
	char *xkb;         /* Canonical XKB keysym or code:<N> (e.g. "m", "slash", "BackSpace") */
	char *text;        /* Macro body (UTF-8, no NUL) */
	size_t text_len;
	char *description; /* Trimmed description (UTF-8, no NUL) */
	char *action_id;   /* Optional existing action ID when loaded from actions file */
};

struct macro_list {
	struct macro_item *items;
	size_t count;
	size_t cap;
};

static const char *g_argv0 = "tam-macro";

static const char HELP_TOP[] =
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

static void die_msg(const char *fmt, ...) TAM_PRINTF(1, 2);
static void die_msg(const char *fmt, ...)
{
	va_list ap;
	fputs("tam-macro: ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

static void die_usage(const char *fmt, ...) TAM_PRINTF(1, 2);
static void die_usage(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	fputs(HELP_TOP, stderr);
	exit(2);
}

static char *xstrdup(const char *s)
{
	size_t n = strlen(s);
	char *p = malloc(n + 1);
	if (!p)
		die_msg("out of memory");
	memcpy(p, s, n + 1);
	return p;
}

static char *xstrndup(const char *s, size_t n)
{
	char *p = malloc(n + 1);
	if (!p)
		die_msg("out of memory");
	memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

static void macro_item_free(struct macro_item *m)
{
	free(m->key);
	free(m->xkb);
	free(m->text);
	free(m->description);
	free(m->action_id);
	memset(m, 0, sizeof(*m));
}

static void macro_list_free(struct macro_list *list)
{
	for (size_t i = 0; i < list->count; i++)
		macro_item_free(&list->items[i]);
	free(list->items);
	list->items = NULL;
	list->count = 0;
	list->cap = 0;
}

static void macro_list_push(struct macro_list *list, struct macro_item item)
{
	if (list->count == list->cap) {
		size_t ncap = list->cap ? list->cap * 2 : 16;
		struct macro_item *ni = realloc(list->items, ncap * sizeof(*ni));
		if (!ni)
			die_msg("out of memory");
		list->items = ni;
		list->cap = ncap;
	}
	list->items[list->count++] = item;
}

static size_t utf8_char_count(const char *s, size_t len)
{
	size_t n = 0;
	for (size_t i = 0; i < len; i++) {
		if (((unsigned char)s[i] & 0xC0u) != 0x80u)
			n++;
	}
	return n;
}

static char *trim_ascii_dup(const char *s, size_t len)
{
	while (len > 0 && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) {
		s++;
		len--;
	}
	while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
	                   s[len - 1] == '\r' || s[len - 1] == '\n')) {
		len--;
	}
	return xstrndup(s, len);
}

static void trim_inplace(char *s)
{
	if (!s)
		return;
	char *p = s;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		p++;
	size_t len = strlen(p);
	while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t' ||
	                   p[len - 1] == '\r' || p[len - 1] == '\n'))
		len--;
	if (p != s)
		memmove(s, p, len);
	s[len] = '\0';
}

static void sleep_ms(long ms)
{
	struct timespec req;
	req.tv_sec = ms / 1000;
	req.tv_nsec = (ms % 1000) * 1000000L;
	while (nanosleep(&req, &req) == -1 && errno == EINTR)
		;
}

/* ========================================================================= */
/* Key normalization (via libtam-actions, no libxkbcommon)                   */
/* ========================================================================= */

static bool looks_like_modifier_name(const char *s)
{
	while (*s == ' ' || *s == '\t')
		s++;
	static const char *const prefixes[] = {
		"shift_", "control_", "alt_", "meta_", "super_", "hyper_"
	};
	for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
		size_t plen = strlen(prefixes[i]);
		bool match = true;
		for (size_t j = 0; j < plen; j++) {
			if (tolower((unsigned char)s[j]) != prefixes[i][j]) {
				match = false;
				break;
			}
		}
		if (match)
			return true;
	}
	return false;
}

/* Normalize key to canonical XKB name (`xkb_out`) and uppercase identity (`id_out`).
 * Returns 0 on success, or -1 and writes an error message to `err` on failure. */
static int normalize_key(const char *key, char *xkb_out, size_t xkb_cap,
                         char *id_out, size_t id_cap,
                         char *err, size_t err_cap)
{
	if (!key) {
		snprintf(err, err_cap, "Key must be text");
		return -1;
	}
	int n = tam_actions_key_identity(key, xkb_out, xkb_cap);
	if (n < 0) {
		if (looks_like_modifier_name(key))
			snprintf(err, err_cap, "Choose a key other than a modifier");
		else
			snprintf(err, err_cap, "Unknown key: %s", key);
		return -1;
	}
	/* Fold single ASCII uppercase letter to lowercase to match xkbcommon
	 * case-insensitive lookup (e.g. "M" -> "m", identity "M"). */
	if (n == 1 && xkb_out[0] >= 'A' && xkb_out[0] <= 'Z')
		xkb_out[0] = (char)(xkb_out[0] + 32);

	if ((size_t)n + 1 > id_cap) {
		snprintf(err, err_cap, "Key name too long: %s", key);
		return -1;
	}
	for (int i = 0; i < n; i++)
		id_out[i] = (char)toupper((unsigned char)xkb_out[i]);
	id_out[n] = '\0';
	return 0;
}

static void normalize_key_or_die(const char *key, char *xkb_out, size_t xkb_cap,
                                 char *id_out, size_t id_cap)
{
	char err[256];
	if (normalize_key(key, xkb_out, xkb_cap, id_out, id_cap, err, sizeof(err)) != 0)
		die_msg("%s", err);
}

/* Build deterministic action ID from canonical XKB name: `macro.<norm>`. */
static void make_macro_action_id(const char *xkb, char *out, size_t cap)
{
	size_t pos = 0;
	const char *prefix = "macro.";
	size_t plen = strlen(prefix);
	if (plen + 1 >= cap)
		die_msg("action id buffer too small");
	memcpy(out, prefix, plen);
	pos = plen;
	for (const char *p = xkb; *p && pos + 1 < cap; p++) {
		unsigned char c = (unsigned char)*p;
		if (c == ':')
			out[pos++] = '.';
		else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		         (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')
			out[pos++] = (char)tolower(c);
		else
			out[pos++] = '_';
	}
	out[pos] = '\0';
}

/* ========================================================================= */
/* Paths, locking, and atomic writes                                         */
/* ========================================================================= */

static char *parent_dir_dup(const char *path)
{
	const char *slash = strrchr(path, '/');
	if (!slash)
		return xstrdup(".");
	if (slash == path)
		return xstrdup("/");
	return xstrndup(path, (size_t)(slash - path));
}

static char *get_config_dir(void)
{
	const char *xdg = getenv("XDG_CONFIG_HOME");
	if (xdg && xdg[0] != '\0')
		return tam_path_join(xdg, "tamlinux");

	const char *home = getenv("HOME");
	if (!home || home[0] == '\0') {
		struct passwd *pw = getpwuid(getuid());
		home = (pw && pw->pw_dir) ? pw->pw_dir : "";
	}
	char *cfg = tam_path_join(home, ".config");
	if (!cfg)
		die_msg("out of memory");
	char *res = tam_path_join(cfg, "tamlinux");
	free(cfg);
	if (!res)
		die_msg("out of memory");
	return res;
}

static char *get_macros_file(void)
{
	const char *o = getenv("TAMLINUX_MACROS_FILE");
	if (o && o[0] != '\0')
		return xstrdup(o);
	char *cfg = get_config_dir();
	char *res = tam_path_join(cfg, "macros.json");
	free(cfg);
	if (!res)
		die_msg("out of memory");
	return res;
}

static char *get_pane_macros_file(void)
{
	const char *o = getenv("TAMLINUX_PANE_MACROS_FILE");
	if (o && o[0] != '\0')
		return xstrdup(o);
	char *cfg = get_config_dir();
	char *pane = tam_path_join(cfg, "tam-pane");
	free(cfg);
	if (!pane)
		die_msg("out of memory");
	char *res = tam_path_join(pane, "macros.lua");
	free(pane);
	if (!res)
		die_msg("out of memory");
	return res;
}

static char *get_actions_file(void)
{
	const char *o = getenv("TAMLINUX_ACTIONS_FILE");
	if (o && o[0] != '\0')
		return xstrdup(o);
	char *cfg = get_config_dir();
	char *res = tam_path_join(cfg, "actions");
	free(cfg);
	if (!res)
		die_msg("out of memory");
	return res;
}

static char *lock_path_for(const char *macros_file)
{
	const char *slash = strrchr(macros_file, '/');
	const char *dot = strrchr(macros_file, '.');
	size_t base_len = strlen(macros_file);
	if (dot && (!slash || dot > slash))
		base_len = (size_t)(dot - macros_file);
	char *out = malloc(base_len + 6);
	if (!out)
		die_msg("out of memory");
	memcpy(out, macros_file, base_len);
	memcpy(out + base_len, ".lock", 6);
	return out;
}

static int acquire_lock(const char *lock_path)
{
	char *dir = parent_dir_dup(lock_path);
	if (!tam_fs_mkdir_p(dir, 0777)) {
		int e = errno;
		free(dir);
		die_msg("%s: %s", lock_path, strerror(e));
	}
	free(dir);

	bool existed = (access(lock_path, F_OK) == 0);
	int fd = open(lock_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666);
	if (fd < 0)
		die_msg("%s: %s", lock_path, strerror(errno));
	if (!existed)
		(void)fchmod(fd, 0644);
	if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
		close(fd);
		die_msg("Another macro operation is still running; try again");
	}
	return fd;
}

static void release_lock(int fd)
{
	if (fd >= 0) {
		(void)flock(fd, LOCK_UN);
		close(fd);
	}
}

static int atomic_write_file(const char *path, const char *data, size_t len,
                             char *err, size_t err_cap)
{
	char *dir = parent_dir_dup(path);
	if (!tam_fs_mkdir_p(dir, 0777)) {
		int e = errno;
		free(dir);
		snprintf(err, err_cap, "%s: %s", path, strerror(e));
		return -1;
	}
	free(dir);

	if (tam_fs_write_atomic(path, data, len, 0, 0644) < 0) {
		snprintf(err, err_cap, "%s: %s", path, strerror(errno));
		return -1;
	}
	return 0;
}

/* Lexically normalize an absolute path without resolving symlinks. */
static char *normalize_abs_lexical(const char *path)
{
	size_t n = strlen(path);
	char **parts = calloc(n + 1, sizeof(*parts));
	if (!parts)
		die_msg("out of memory");
	size_t count = 0;

	const char *p = path;
	while (*p) {
		while (*p == '/')
			p++;
		if (!*p)
			break;
		const char *start = p;
		while (*p && *p != '/')
			p++;
		size_t len = (size_t)(p - start);
		if (len == 1 && start[0] == '.') {
			continue;
		} else if (len == 2 && start[0] == '.' && start[1] == '.') {
			if (count > 0) {
				free(parts[--count]);
				parts[count] = NULL;
			}
		} else {
			parts[count++] = xstrndup(start, len);
		}
	}

	tam_str_t out = tam_str_new("/");
	if (!out)
		die_msg("out of memory");
	for (size_t i = 0; i < count; i++) {
		if (i > 0) {
			tam_str_t t = tam_str_cat(out, "/");
			if (!t)
				die_msg("out of memory");
			out = t;
		}
		tam_str_t t = tam_str_cat(out, parts[i]);
		if (!t)
			die_msg("out of memory");
		out = t;
		free(parts[i]);
	}
	free(parts);
	char *res = xstrdup(out);
	tam_str_free(out);
	return res;
}

static char *macro_entry_path(void)
{
	const char *entry = getenv("TAMLINUX_MACRO_ENTRY");
	if (entry && entry[0] != '\0') {
		if (entry[0] != '/')
			die_msg("Macro entry point must be an absolute path");
		return xstrdup(entry);
	}

	if (g_argv0 && strchr(g_argv0, '/')) {
		if (g_argv0[0] == '/')
			return normalize_abs_lexical(g_argv0);
		char cwd[PATH_MAX];
		if (!getcwd(cwd, sizeof(cwd)))
			die_msg("getcwd: %s", strerror(errno));
		char *joined = tam_path_join(cwd, g_argv0);
		if (!joined)
			die_msg("out of memory");
		char *norm = normalize_abs_lexical(joined);
		free(joined);
		return norm;
	}

	if (g_argv0 && g_argv0[0] != '\0') {
		char *found = tam_which(g_argv0);
		if (found) {
			char *norm = normalize_abs_lexical(found);
			free(found);
			return norm;
		}
	}

	char self[PATH_MAX];
	ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
	if (n > 0) {
		self[n] = '\0';
		return xstrdup(self);
	}
	return xstrdup("/usr/bin/tam-macro");
}

/* ========================================================================= */
/* Subprocess & tam-pane IPC helpers                                         */
/* ========================================================================= */

static char *cmd_repr(const char *const argv[])
{
	tam_str_t s = tam_str_new("[");
	if (!s)
		die_msg("out of memory");
	for (size_t i = 0; argv[i]; i++) {
		if (i > 0) {
			tam_str_t t = tam_str_cat(s, ", ");
			if (!t)
				die_msg("out of memory");
			s = t;
		}
		tam_str_t t = tam_str_cat(s, "'");
		if (!t)
			die_msg("out of memory");
		s = t;
		for (const char *p = argv[i]; *p; p++) {
			if (*p == '\\' || *p == '\'') {
				t = tam_str_cat_len(s, "\\", 1);
				if (!t)
					die_msg("out of memory");
				s = t;
			}
			t = tam_str_cat_len(s, p, 1);
			if (!t)
				die_msg("out of memory");
			s = t;
		}
		t = tam_str_cat(s, "'");
		if (!t)
			die_msg("out of memory");
		s = t;
	}
	tam_str_t t = tam_str_cat(s, "]");
	if (!t)
		die_msg("out of memory");
	s = t;
	char *res = xstrdup(s);
	tam_str_free(s);
	return res;
}

static int checked_pane(const char *const args[], char **stdout_out,
                        char *err, size_t err_cap)
{
	const char *argv[16];
	size_t argc = 0;
	argv[argc++] = "tam-pane";
	argv[argc++] = "msg";
	for (size_t i = 0; args[i] && argc + 1 < 16; i++)
		argv[argc++] = args[i];
	argv[argc] = NULL;

	tam_exec_opts_t opts = { .timeout_ms = 5000 };
	tam_exec_result_t res = tam_exec_opts(argv, &opts);
	if (res.timed_out) {
		char *repr = cmd_repr(argv);
		snprintf(err, err_cap, "Command %s timed out after 5 seconds", repr);
		free(repr);
		tam_exec_result_free(&res);
		return -1;
	}
	if (res.exit_code != 0) {
		char *ebuf = res.stderr_buf ? xstrdup(res.stderr_buf) : xstrdup("");
		trim_inplace(ebuf);
		if (ebuf[0] != '\0') {
			snprintf(err, err_cap, "%s", ebuf);
		} else if (res.error != 0) {
			snprintf(err, err_cap, "tam-pane: %s", strerror(res.error));
		} else {
			char *repr = cmd_repr(argv);
			snprintf(err, err_cap,
			         "Command %s returned non-zero exit status %d.",
			         repr, res.exit_code);
			free(repr);
		}
		free(ebuf);
		tam_exec_result_free(&res);
		return -1;
	}
	if (stdout_out) {
		char *out = res.stdout_buf ? xstrdup(res.stdout_buf) : xstrdup("");
		trim_inplace(out);
		*stdout_out = out;
	}
	tam_exec_result_free(&res);
	return 0;
}

static int reload_config(char *err, size_t err_cap)
{
	const char *skip = getenv("TAMLINUX_MACRO_SKIP_RELOAD");
	if (skip && skip[0] != '\0')
		return 0;
	const char *args[] = { "reload", NULL };
	return checked_pane(args, NULL, err, err_cap);
}

/* ========================================================================= */
/* JSON parsing & formatting (macros.json and replace)                       */
/* ========================================================================= */

static int parse_macro_array_from_reader(tam_json_t *j, struct macro_list *out,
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

static void load_macros_json_file(const char *path, struct macro_list *out)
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

static char *encode_macros_json(const struct macro_list *list, bool pretty)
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

static char *generated_pane_lua(const struct macro_list *list)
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

static tam_actions_t *load_actions_buf(const char *path, const char *data,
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

static tam_actions_t *load_actions_file_or_die(const char *actions_file)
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

static void extract_macros_from_actions(const tam_actions_t *set,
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
static int merge_macro_into_actions_buf(const char *src, size_t src_len,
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

struct file_backup {
	char *path;
	bool existed;
	char *data;
	size_t len;
};

static void backup_take(struct file_backup *b, const char *path)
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

static void backup_free(struct file_backup *b)
{
	free(b->path);
	free(b->data);
	memset(b, 0, sizeof(*b));
}

static int backup_restore(const struct file_backup *b, char *err, size_t err_cap)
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

static void commit_legacy_macros(const struct macro_list *list, bool save_json)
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

/* ========================================================================= */
/* Injection engine (`run`)                                                  */
/* ========================================================================= */

struct focused_window {
	char address[64];
	char app_id[256];
};

static bool parse_pane_focused(const char *output, struct focused_window *out)
{
	memset(out, 0, sizeof(*out));
	const char *p = output;
	while (*p) {
		const char *nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		if (len >= 7 && memcmp(p, "window\t", 7) == 0) {
			const char *q = p + 7;
			const char *end = p + len;
			while (q < end) {
				const char *tab = memchr(q, '\t', (size_t)(end - q));
				const char *fend = tab ? tab : end;
				const char *eq = memchr(q, '=', (size_t)(fend - q));
				if (eq) {
					size_t klen = (size_t)(eq - q);
					const char *val = eq + 1;
					size_t vlen = (size_t)(fend - val);
					if (klen == 2 && memcmp(q, "id", 2) == 0) {
						size_t c = vlen < sizeof(out->address) - 1 ? vlen : sizeof(out->address) - 1;
						memcpy(out->address, val, c);
						out->address[c] = '\0';
					} else if (klen == 6 && memcmp(q, "app_id", 6) == 0) {
						size_t c = vlen < sizeof(out->app_id) - 1 ? vlen : sizeof(out->app_id) - 1;
						memcpy(out->app_id, val, c);
						out->app_id[c] = '\0';
					}
				}
				q = tab ? tab + 1 : end;
			}
			return true;
		}
		p = nl ? nl + 1 : p + len;
	}
	return false;
}

static bool active_window(struct focused_window *out)
{
	const char *args[] = { "focused", NULL };
	char *stdout_buf = NULL;
	char err[512];
	if (checked_pane(args, &stdout_buf, err, sizeof(err)) != 0)
		die_msg("%s", err);
	bool found = parse_pane_focused(stdout_buf, out);
	free(stdout_buf);
	return found;
}

static bool window_is_terminal(const struct focused_window *w)
{
	char cls[256];
	size_t n = strlen(w->app_id);
	if (n >= sizeof(cls))
		n = sizeof(cls) - 1;
	for (size_t i = 0; i < n; i++)
		cls[i] = (char)tolower((unsigned char)w->app_id[i]);
	cls[n] = '\0';

	if (strcmp(cls, "foot") == 0 ||
	    strcmp(cls, "org.codeberg.dnkl.foot") == 0 ||
	    strcmp(cls, "kitty") == 0 ||
	    strcmp(cls, "alacritty") == 0 ||
	    strcmp(cls, "wezterm") == 0 ||
	    strcmp(cls, "tam-last") == 0)
		return true;
	if (strncmp(cls, "org.tamlinux.", 13) == 0 ||
	    strncmp(cls, "tui.", 4) == 0)
		return true;
	return false;
}

static bool is_valid_window_address(const char *addr)
{
	if (!addr || addr[0] != '0' || addr[1] != 'x' || addr[2] == '\0')
		return false;
	if (strcmp(addr, "0x0") == 0)
		return false;
	for (const char *p = addr + 2; *p; p++) {
		if (!isxdigit((unsigned char)*p))
			return false;
	}
	return true;
}

static bool str_contains_ci(const char *hay, const char *needle)
{
	size_t nlen = strlen(needle);
	if (nlen == 0)
		return true;
	for (const char *p = hay; *p; p++) {
		size_t i = 0;
		while (i < nlen && p[i] &&
		       tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
			i++;
		if (i == nlen)
			return true;
	}
	return false;
}

#ifndef INSERT_TIMEOUT_MS /* the test build waits less */
#define INSERT_TIMEOUT_MS 5000
#endif

static char *insert_text_via_pane(const char *address, const char *text, size_t text_len)
{
	char len_str[32];
	snprintf(len_str, sizeof(len_str), "%zu", text_len);
	const char *argv[] = { "tam-pane", "msg", "insert-text", address, len_str, NULL };
	tam_exec_opts_t opts = {
		.timeout_ms = INSERT_TIMEOUT_MS,
		.input = text,
		.input_len = text_len,
	};
	tam_exec_result_t res = tam_exec_opts(argv, &opts);
	if (res.timed_out) {
		tam_exec_result_free(&res);
		die_msg("insert-text timed out after 5 seconds; not pasting to avoid duplicate insertion");
	}
	if (res.exit_code != 0) {
		char *ebuf = res.stderr_buf ? xstrdup(res.stderr_buf) : xstrdup("");
		char *obuf = res.stdout_buf ? xstrdup(res.stdout_buf) : xstrdup("");
		trim_inplace(ebuf);
		trim_inplace(obuf);
		if (res.exit_code == 1 && obuf[0] == '\0' &&
		    str_contains_ci(ebuf, "unknown command")) {
			free(ebuf);
			free(obuf);
			tam_exec_result_free(&res);
			return xstrdup("unsupported");
		}
		free(obuf);
		if (ebuf[0] != '\0') {
			tam_exec_result_free(&res);
			die_msg("%s", ebuf);
		}
		free(ebuf);
		char *repr = cmd_repr(argv);
		int code = res.exit_code;
		tam_exec_result_free(&res);
		die_msg("Command %s returned non-zero exit status %d.", repr, code);
	}
	char *status = res.stdout_buf ? xstrdup(res.stdout_buf) : xstrdup("");
	trim_inplace(status);
	tam_exec_result_free(&res);
	return status;
}

static void fallback_paste(const char *text, size_t text_len,
                           const struct focused_window *target,
                           const char *address, const char *reason)
{
	const char *copy_argv[] = { "tam-copy", "--type", "text/plain;charset=utf-8", NULL };
	tam_exec_opts_t opts = {
		.timeout_ms = 3000,
		.input = text,
		.input_len = text_len,
	};
	tam_exec_result_t res = tam_exec_opts(copy_argv, &opts);
	if (res.timed_out) {
		char *repr = cmd_repr(copy_argv);
		tam_exec_result_free(&res);
		die_msg("Command %s timed out after 3 seconds", repr);
	}
	if (res.exit_code != 0) {
		char *repr = cmd_repr(copy_argv);
		int code = res.exit_code;
		tam_exec_result_free(&res);
		die_msg("Command %s returned non-zero exit status %d.", repr, code);
	}
	tam_exec_result_free(&res);

	struct focused_window after;
	active_window(&after);
	if (strcmp(after.address, address) != 0)
		die_msg("Focus changed; macro was copied but not pasted");

	const char *chord = window_is_terminal(target) ? "Ctrl+Shift+v" : "Ctrl+v";
	const char *args[] = { "dispatch", "send_key_if_focused", address, chord, NULL };
	char err[512];
	if (checked_pane(args, NULL, err, sizeof(err)) != 0)
		die_msg("%s", err);

	sleep_ms(200);
	fprintf(stderr, "tam-macro: Pasted via clipboard (replaced clipboard): %s\n", reason);
}

static void inject_text(const char *text, size_t text_len, const char *expected_address)
{
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	if (!runtime || runtime[0] == '\0')
		die_msg("Macros need a running tam-pane session (missing XDG_RUNTIME_DIR and tam-pane socket)");

	char *lock_path = tam_path_join(runtime, "tamlinux-macro.lock");
	if (!lock_path)
		die_msg("out of memory");
	int lock_fd = acquire_lock(lock_path);
	free(lock_path);

	struct focused_window target;
	active_window(&target);
	if (!is_valid_window_address(target.address)) {
		release_lock(lock_fd);
		die_msg("Focus an application text field before running a macro");
	}
	if (expected_address && strcmp(target.address, expected_address) != 0) {
		release_lock(lock_fd);
		die_msg("Focus changed before the macro started; nothing inserted");
	}

	char *status = insert_text_via_pane(target.address, text, text_len);
	if (strcmp(status, "inserted") == 0) {
		free(status);
		release_lock(lock_fd);
		return;
	} else if (strcmp(status, "no-editor") == 0) {
		free(status);
		fallback_paste(text, text_len, &target, target.address,
		               "focused window has no text-input editor");
	} else if (strcmp(status, "terminal-multiline") == 0) {
		free(status);
		fallback_paste(text, text_len, &target, target.address,
		               "multiline text in terminal");
	} else if (strcmp(status, "unsupported") == 0) {
		free(status);
		fallback_paste(text, text_len, &target, target.address,
		               "tam-pane does not support insert-text");
	} else if (strcmp(status, "sensitive") == 0) {
		free(status);
		release_lock(lock_fd);
		die_msg("Refused: focused field is sensitive (password or hidden text); nothing inserted");
	} else if (strcmp(status, "focus-changed") == 0) {
		free(status);
		release_lock(lock_fd);
		die_msg("Focus changed before the macro could be inserted; nothing inserted");
	} else if (strcmp(status, "composing") == 0) {
		free(status);
		release_lock(lock_fd);
		die_msg("Refused: active Compose sequence in progress; nothing inserted");
	} else if (strcmp(status, "locked") == 0) {
		free(status);
		release_lock(lock_fd);
		die_msg("Refused: session is locked; nothing inserted");
	} else {
		const char *label = status[0] != '\0' ? status : "empty";
		release_lock(lock_fd);
		die_msg("Uncertain insert-text reply (%s); not pasting to avoid duplicate insertion",
		        label);
	}

	release_lock(lock_fd);
}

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
