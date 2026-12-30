/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "dock-util.h"
#include "dock-data.h"
#include <tam.h>
#include <limits.h>

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char **dock_closed_env(const char *const keys[])
{
	return tam_env_closed(keys);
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
	return tam_plugin_helper(plugin_id, rel_path);
}

char *dock_applet_program(void)
{
	return dock_tam_helper("tam-lets");
}

char *dock_tam_helper(const char *command)
{
	return tam_command(command);
}

char *dock_tam_pane(void)
{
	/* The session exports the compositor it started; run that same binary
	 * so `tam-pane msg` always matches the running compositor, even when
	 * ~/.local/bin has another one since. */
	const char *pane = getenv("TAM_PANE_BIN");
	if (pane && *pane == '/' && access(pane, X_OK) == 0)
		return strdup(pane);
	return dock_tam_helper("tam-pane");
}

const char *dock_hostname(void)
{
	static char host[256];
	static bool loaded;
	if (!loaded) {
		loaded = true;
		if (gethostname(host, sizeof(host) - 1) != 0)
			host[0] = '\0';
		host[sizeof(host) - 1] = '\0';
		size_t n = strlen(host);
		while (n > 0 && (host[n - 1] == '\n' || host[n - 1] == '\r' ||
		    host[n - 1] == ' ' || host[n - 1] == '\t'))
			host[--n] = '\0';
		if (strcmp(host, "(none)") == 0)
			host[0] = '\0';
	}
	return host;
}
