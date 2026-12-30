/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Tell tam-pane that a program is starting, before it starts, so that its
 * frame opens on the click (tam-pane's arch/launch.md). */
#ifndef LAUNCH_NOTICE_H
#define LAUNCH_NOTICE_H

#include <stdbool.h>
#include <stddef.h>

/* What the program gets in its environment. A zeroed one adds nothing. */
struct launch_notice {
	char id[33];
	char variables[2][64];
	const char *env[3]; /* for tam_proc_opts_t.env */
};

/* name is the command. app_id and label may be NULL: tam-pane then knows them
 * from an earlier launch or from the list below. Never waits for tam-pane.
 * False when there is none, and the program starts without a frame. */
bool launch_notice_send(struct launch_notice *n, const char *name,
	const char *app_id, const char *label);
/* Like launch_notice_send, with optional workspace tag (1..9, 0 = focused)
 * and follow mode (-1 = compositor default, 0 = stay, 1 = switch view). */
bool launch_notice_send_tagged(struct launch_notice *n, const char *name,
	const char *app_id, const char *label, unsigned tag, int follow);
/* It could not be started. */
void launch_notice_end(const struct launch_notice *n);

/* The program that a menu command starts with tam-app ("tam-app -- chromium
 * --new-window" starts "chromium"), or false. */
bool launch_notice_name(const char *command, char *name, size_t size);

/* The command names of the installed programs, for tam-pane and tam-clam.
 * text has a line for each: NAME, APP_ID, LABEL. Written when it changed. */
void launch_programs_save(const char *text);
bool launch_programs_saved(void);

#endif
