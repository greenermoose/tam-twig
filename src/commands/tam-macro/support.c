/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "macro-private.h"

void die_msg(const char *fmt, ...)
{
	va_list ap;
	fputs("tam-macro: ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

void die_usage(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	fputs(HELP_TOP, stderr);
	exit(2);
}

char *xstrdup(const char *s)
{
	size_t n = strlen(s);
	char *p = malloc(n + 1);
	if (!p)
		die_msg("out of memory");
	memcpy(p, s, n + 1);
	return p;
}

char *xstrndup(const char *s, size_t n)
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

void macro_list_free(struct macro_list *list)
{
	for (size_t i = 0; i < list->count; i++)
		macro_item_free(&list->items[i]);
	free(list->items);
	list->items = NULL;
	list->count = 0;
	list->cap = 0;
}

void macro_list_push(struct macro_list *list, struct macro_item item)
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

size_t utf8_char_count(const char *s, size_t len)
{
	size_t n = 0;
	for (size_t i = 0; i < len; i++) {
		if (((unsigned char)s[i] & 0xC0u) != 0x80u)
			n++;
	}
	return n;
}

char *trim_ascii_dup(const char *s, size_t len)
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

void trim_inplace(char *s)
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

void sleep_ms(long ms)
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
int normalize_key(const char *key, char *xkb_out, size_t xkb_cap,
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

void normalize_key_or_die(const char *key, char *xkb_out, size_t xkb_cap,
                                 char *id_out, size_t id_cap)
{
	char err[256];
	if (normalize_key(key, xkb_out, xkb_cap, id_out, id_cap, err, sizeof(err)) != 0)
		die_msg("%s", err);
}

/* Build deterministic action ID from canonical XKB name: `macro.<norm>`. */
void make_macro_action_id(const char *xkb, char *out, size_t cap)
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

char *get_macros_file(void)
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

char *get_pane_macros_file(void)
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

char *get_actions_file(void)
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

char *lock_path_for(const char *macros_file)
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

int acquire_lock(const char *lock_path)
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

void release_lock(int fd)
{
	if (fd >= 0) {
		(void)flock(fd, LOCK_UN);
		close(fd);
	}
}

int atomic_write_file(const char *path, const char *data, size_t len,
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

char *macro_entry_path(void)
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

char *cmd_repr(const char *const argv[])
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

int checked_pane(const char *const args[], char **stdout_out,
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

int reload_config(char *err, size_t err_cap)
{
	const char *skip = getenv("TAMLINUX_MACRO_SKIP_RELOAD");
	if (skip && skip[0] != '\0')
		return 0;
	const char *args[] = { "reload", NULL };
	return checked_pane(args, NULL, err, err_cap);
}
