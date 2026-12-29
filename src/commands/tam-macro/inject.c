/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "macro-private.h"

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

void inject_text(const char *text, size_t text_len, const char *expected_address)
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
