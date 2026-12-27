/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "dock-util.h"
#include "dock-data.h"
#include <limits.h>

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char **dock_closed_env(const char *const keys[])
{
	const char *const prefix[] = { "/usr/bin/env", "-i", "PATH=/usr/bin:/bin" };
	size_t count = 0;
	while (keys && keys[count])
		++count;
	char **env = calloc(count + TAM_ARRAY_LEN(prefix) + 1, sizeof *env);
	if (!env)
		return NULL;
	size_t used = 0;
	for (; used < TAM_ARRAY_LEN(prefix); ++used) {
		env[used] = strdup(prefix[used]);
		if (!env[used])
			goto fail;
	}
	for (size_t i = 0; i < count; ++i) {
		const char *value = getenv(keys[i]);
		if (value && *value) {
			env[used] = dock_format("%s=%s", keys[i], value);
			if (!env[used++])
				goto fail;
		}
	}
	return env;
fail:
	dock_strings_free(env);
	return NULL;
}

static char *dock_exe_dir(void)
{
	char buf[PATH_MAX];
	ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
	if (len <= 0 || (size_t)len >= sizeof(buf))
		return NULL;
	buf[len] = '\0';
	char *slash = strrchr(buf, '/');
	if (!slash || slash == buf)
		return NULL;
	*slash = '\0';
	return strdup(buf);
}

static char *dock_exe_prefix(void)
{
	char *dir = dock_exe_dir();
	if (!dir)
		return NULL;
	char *slash = strrchr(dir, '/');
	if (!slash || slash == dir || strcmp(slash + 1, "bin") != 0) {
		free(dir);
		return NULL;
	}
	*slash = '\0';
	return dir;
}

static bool is_dir_path(const char *path)
{
	struct stat info;
	return path && stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

static bool is_reg_path(const char *path)
{
	struct stat info;
	return path && stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

static char *dock_share_path(const char *rel_path, bool (*match)(const char *))
{
	if (!rel_path || !*rel_path || *rel_path == '/')
		return NULL;
	char *prefix = dock_exe_prefix();
	if (prefix) {
		char *cand = dock_path(prefix, "share", "tamlinux", rel_path, NULL);
		free(prefix);
		if (match(cand))
			return cand;
		free(cand);
	}
	static const char *const roots[] = {
		"/usr/share/tamlinux",
		"/usr/lib/tamlinux/current/share/tamlinux",
		NULL
	};
	for (size_t i = 0; roots[i]; i++) {
		char *cand = dock_path(roots[i], rel_path, NULL);
		if (match(cand))
			return cand;
		free(cand);
	}
	return NULL;
}

char *dock_share_dir(const char *rel_path)
{
	return dock_share_path(rel_path, is_dir_path);
}

char *dock_share_file(const char *rel_path)
{
	return dock_share_path(rel_path, is_reg_path);
}

char *dock_plugin_helper(const char *plugin_id, const char *rel_path)
{
	const char *env_root = getenv("TAMLINUX_PLUGINS_DIR");
	if (env_root && *env_root) {
		if (*env_root != '/')
			return NULL;
		char *path = dock_path(env_root, plugin_id, rel_path, NULL);
		if (is_reg_path(path))
			return path;
		free(path);
		return NULL;
	}
	char *prefix = dock_exe_prefix();
	if (prefix) {
		char *path = dock_path(prefix, "share", "tamlinux", "plugins",
			plugin_id, rel_path, NULL);
		free(prefix);
		if (is_reg_path(path))
			return path;
		free(path);
	}
	static const char *const roots[] = {
		"/usr/share/tamlinux/plugins",
		"/usr/lib/tamlinux/current/share/tamlinux/plugins",
		NULL
	};
	for (size_t i = 0; roots[i]; i++) {
		char *path = dock_path(roots[i], plugin_id, rel_path, NULL);
		if (is_reg_path(path))
			return path;
		free(path);
	}
	return NULL;
}

void prog_keep(size_t count, size_t anchor, size_t keep, bool *kept)
{
	/* From the right: the status end outlives left pins, so a narrow
	 * bar keeps the anchor plus the last keep other controls. */
	size_t kept_others = 0;
	for (size_t i = count; i-- > 0;) {
		if (i == anchor) {
			kept[i] = true;
			continue;
		}
		kept[i] = kept_others < keep;
		kept_others += kept[i] ? 1 : 0;
	}
}

char *dock_tam_helper(const char *command)
{
	const char *bin = getenv("TAMLINUX_BIN");
	if (bin && *bin) {
		if (*bin != '/')
			return NULL;
		char *staged = tam_path_join(bin, command);
		if (staged && access(staged, X_OK) == 0)
			return staged;
		free(staged);
	}
	char *exe_dir = dock_exe_dir();
	if (exe_dir) {
		char *sibling = tam_path_join(exe_dir, command);
		free(exe_dir);
		if (sibling && access(sibling, X_OK) == 0)
			return sibling;
		free(sibling);
	}
	static const char *const sys_dirs[] = {
		"/usr/bin/tamlinux",
		"/usr/lib/tamlinux/current/bin",
		"/usr/bin",
		NULL
	};
	for (size_t i = 0; sys_dirs[i]; i++) {
		char *cand = tam_path_join(sys_dirs[i], command);
		if (cand && access(cand, X_OK) == 0)
			return cand;
		free(cand);
	}
	char *home = dock_home_dir();
	char *local = dock_path(home, ".local", "bin", command, NULL);
	free(home);
	if (local && access(local, X_OK) == 0)
		return local;
	free(local);
	return tam_which(command);
}

char *dock_tam_pane(void)
{
	/* The session exports the compositor it started; run that same binary
	 * so `tam-pane msg` always matches the running compositor, even when
	 * a ~/.local/bin development build overrides the installed stage. */
	const char *pane = getenv("TAM_PANE_BIN");
	if (pane && *pane == '/' && access(pane, X_OK) == 0)
		return strdup(pane);
	return dock_tam_helper("tam-pane");
}
