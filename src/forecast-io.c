/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "forecast-io.h"
#include "dock-util.h"

#include <atom/atom.h>
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

tam_jtree *forecast_parse(const char *bytes, size_t n)
{
	if (!bytes || !n || memchr(bytes, 0, n))
		return NULL;
	tam_jtree *result = tam_jtree_parse_n(bytes, n, 32);
	if (!tam_jtree_is_type(result, TAM_JTREE_OBJECT)) {
		tam_jtree_put(result);
		result = NULL;
	}
	return result;
}

tam_jtree *forecast_cache_read(int dir, const char *name, size_t cap, bool private)
{
	int fd = openat(dir, name, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	struct stat st;
	tam_jtree *result = NULL;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() &&
	    !(st.st_mode & (private ? 077 : 022)) && st.st_size <= (off_t)cap) {
		size_t n;
		g_autofree char *buf = tam_fd_read_all(fd, cap, &n);
		if (buf) result = forecast_parse(buf, n);
	}
	close(fd);
	return result;
}

int forecast_cache_open(const char *path)
{
	if (!path)
		return -1;
	int fd = open(path, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	struct stat st;
	if (fd >= 0 && (fstat(fd, &st) < 0 || st.st_uid != getuid() || (st.st_mode & 077))) {
		close(fd);
		return -1;
	}
	return fd;
}

/* Older widgets left caches that others could read, which are never read or
 * written through. The folder is ours, so close it; a loose file is replaced
 * by the private one written below. */
static void make_private(const char *path)
{
	int fd = open(path, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	struct stat st;
	if (fd < 0)
		return;
	if (fstat(fd, &st) == 0 && st.st_uid == getuid() && (st.st_mode & 077))
		(void)fchmod(fd, 0700);
	close(fd);
}

void forecast_cache_write(const char *path, const char *name, size_t cap, tam_jtree *cache)
{
	if (!path || !tam_fs_mkdir_p(path, 0700))
		return;
	make_private(path);
	int dir = forecast_cache_open(path);
	if (dir < 0)
		return;
	struct stat st;
	int status = fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW);
	if ((status == 0 && (!S_ISREG(st.st_mode) || st.st_uid != getuid())) ||
	    (status < 0 && errno != ENOENT)) {
		close(dir);
		return;
	}

	const char *bytes = tam_jtree_format(cache, TAM_JTREE_COMPACT);
	if (!bytes) {
		close(dir);
		return;
	}
	size_t length = strlen(bytes);
	g_autofree char *uuid = g_uuid_string_random();
	g_autofree char *tmp = g_strdup_printf(".forecast-%s", uuid);
	int fd = length <= cap ? openat(dir, tmp,
		O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
	if (fd >= 0) {
		bool ok = tam_write_all(fd, bytes, length) == 0 && fsync(fd) == 0;
		if (close(fd) == 0 && ok && renameat(dir, tmp, dir, name) == 0)
			tam_fs_sync_dirat(dir, ".");
		else
			unlinkat(dir, tmp, 0);
	}
	close(dir);
}

tam_exec_proc_t *forecast_start(const char *const args[], int ms, size_t cap,
	bool desktop_helper, tam_exec_done_fn done, void *data)
{
	GPtrArray *argv = g_ptr_array_new_with_free_func(g_free);
	const char *const base[] = {"/usr/bin/env", "-i", "PATH=/usr/bin:/bin", "LC_ALL=C"};
	for (size_t i = 0; i < G_N_ELEMENTS(base); i++) g_ptr_array_add(argv, g_strdup(base[i]));
	if (desktop_helper) {
		const char *const keys[] = {"HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME",
			"XDG_DATA_HOME", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS", "WAYLAND_DISPLAY",
			"DISPLAY", "XDG_CURRENT_DESKTOP"};
		for (size_t i = 0; i < G_N_ELEMENTS(keys); i++) {
			const char *v = g_getenv(keys[i]);
			if (v && *v) g_ptr_array_add(argv, g_strdup_printf("%s=%s", keys[i], v));
		}
		const char *bin = g_getenv("TAMLINUX_BIN");
		g_autofree char *helper_dir = (!bin || !*bin) && args[0] && g_path_is_absolute(args[0]) ?
			g_path_get_dirname(args[0]) : NULL;
		g_autofree char *fallback = g_build_filename(g_get_home_dir(), ".local", "bin", NULL);
		if (!bin || !*bin)
			bin = helper_dir ? helper_dir : fallback;
		if (g_path_is_absolute(bin)) {
			g_ptr_array_add(argv, g_strdup_printf("TAMLINUX_BIN=%s", bin));
			g_ptr_array_add(argv, g_strdup_printf("PATH=%s:/usr/bin:/bin", bin));
		}
	}
	for (size_t i = 0; args[i]; i++) g_ptr_array_add(argv, g_strdup(args[i]));
	g_ptr_array_add(argv, NULL);
	tam_exec_opts_t opts = {.timeout_ms = ms, .max_output = cap};
	tam_exec_proc_t *job = tam_exec_start(atom_main_loop(),
		(const char *const *)argv->pdata, &opts, done, data);
	g_ptr_array_unref(argv);
	return job;
}

tam_exec_proc_t *forecast_fetch(const char *url, unsigned seconds, size_t cap,
	tam_exec_done_fn done, void *data)
{
	g_autofree char *max_time = g_strdup_printf("%u", seconds);
	g_autofree char *max_bytes = g_strdup_printf("%zu", cap);
	const char *args[] = {"/usr/bin/curl", "-q", "-gfsS", "--proto", "=https",
		"--connect-timeout", "5", "--max-time", max_time, "--max-filesize",
		max_bytes, "--", url, NULL};
	return forecast_start(args, seconds * 1000 + 250, cap, false, done, data);
}

char *forecast_helper(const char *command)
{
	char *path = dock_tam_helper(command);
	if (!path)
		return NULL;
	char *copy = g_strdup(path);
	free(path);
	return copy;
}
