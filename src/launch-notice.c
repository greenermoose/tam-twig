/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "launch-notice.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <tam.h>
#include <unistd.h>

enum { CONNECT_MS = 50, PROGRAMS_MAX = 256 * 1024 };

/* One line, written whole or not at all; the reply is not read. */
static bool send_line(const char *line)
{
	const char *path = getenv("TAM_PANE_SOCKET");
	int fd = path && *path ? tam_sock_connect(path, CONNECT_MS) : -1;
	if (fd < 0)
		return false;
	size_t size = strlen(line);
	bool sent = send(fd, line, size, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)size;
	close(fd);
	return sent;
}

static bool plain(const char *text)
{
	for (const unsigned char *p = (const unsigned char *)text; *p; p++)
		if (*p <= ' ' || *p == 0x7f)
			return false;
	return *text != '\0';
}

bool launch_notice_send_tagged(struct launch_notice *n, const char *name,
	const char *app_id, const char *label, unsigned tag, int follow)
{
	unsigned char random[16];
	char line[512];
	char tag_part[16] = "", follow_part[16] = "";
	*n = (struct launch_notice){0};
	if (!name || !plain(name) || tam_random_bytes(random, sizeof(random)) != 0)
		return false;
	if (tag >= 1 && tag <= 9)
		snprintf(tag_part, sizeof(tag_part), " tag=%u", tag);
	if (follow == 0 || follow == 1)
		snprintf(follow_part, sizeof(follow_part), " follow=%d", follow);
	for (size_t i = 0; i < sizeof(random); i++)
		snprintf(n->id + 2 * i, 3, "%02x", random[i]);
	bool id = app_id && plain(app_id), title = label && *label && !strpbrk(label, "\r\n");
	int size = snprintf(line, sizeof(line), "launch new id=%s name=%s%s%s%s%s%s%s\n",
		n->id, name, id ? " app_id=" : "", id ? app_id : "",
		tag_part, follow_part,
		title ? " label=" : "", title ? label : "");
	if (size < 0 || (size_t)size >= sizeof(line) || !send_line(line)) {
		*n = (struct launch_notice){0};
		return false;
	}
	snprintf(n->variables[0], sizeof(n->variables[0]), "TAM_LAUNCH_ID=%s", n->id);
	snprintf(n->variables[1], sizeof(n->variables[1]), "XDG_ACTIVATION_TOKEN=%s", n->id);
	n->env[0] = n->variables[0];
	n->env[1] = n->variables[1];
	return true;
}

bool launch_notice_send(struct launch_notice *n, const char *name,
	const char *app_id, const char *label)
{
	return launch_notice_send_tagged(n, name, app_id, label, 0, -1);
}

void launch_notice_end(const struct launch_notice *n)
{
	char line[64];
	if (!n->id[0])
		return;
	snprintf(line, sizeof(line), "launch end id=%s\n", n->id);
	send_line(line);
}

bool launch_notice_name(const char *command, char *name, size_t size)
{
	static const char prefix[] = "tam-app -- ";
	if (!command || strncmp(command, prefix, sizeof(prefix) - 1) != 0)
		return false;
	const char *word = command + sizeof(prefix) - 1;
	word += strspn(word, " ");
	size_t len = strcspn(word, " ");
	/* Only a plain word: the shell may make something else of the others. */
	for (size_t i = 0; i < len; i++)
		if (!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
			"0123456789._+-/", word[i]))
			return false;
	for (size_t i = len; i > 0; i--)
		if (word[i - 1] == '/') {
			word += i;
			len -= i;
			break;
		}
	if (!len || len >= size)
		return false;
	memcpy(name, word, len);
	name[len] = '\0';
	return true;
}

static bool programs_dir(char *dir, size_t size)
{
	const char *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
	int n = state && *state == '/' ? snprintf(dir, size, "%s/tamlinux", state) :
		home && *home == '/' ? snprintf(dir, size, "%s/.local/state/tamlinux", home) : -1;
	return n >= 0 && (size_t)n < size;
}

bool launch_programs_saved(void)
{
	char dir[PATH_MAX - 16], path[PATH_MAX];
	if (!programs_dir(dir, sizeof(dir)))
		return true;
	snprintf(path, sizeof(path), "%s/programs", dir);
	return access(path, F_OK) == 0;
}

void launch_programs_save(const char *text)
{
	char dir[PATH_MAX - 16], path[PATH_MAX];
	if (!programs_dir(dir, sizeof(dir)))
		return;
	snprintf(path, sizeof(path), "%s/programs", dir);
	char *old = tam_fs_read(path, PROGRAMS_MAX, NULL);
	bool same = old && strcmp(old, text) == 0;
	free(old);
	if (same)
		return;
	if (!tam_fs_mkdir_p(dir, 0700) ||
	    tam_fs_write_atomic(path, text, strlen(text), TAM_FS_KEEP_MODE, 0600) < 0)
		fprintf(stderr, "tam-dock: cannot write %s: %s\n", path, strerror(errno));
}
