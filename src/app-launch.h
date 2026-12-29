/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef APP_LAUNCH_H
#define APP_LAUNCH_H
#include <glib.h>
#include <stdbool.h>

/* Start the desktop entry `id` (for example "tam-edit.desktop"). In a session
 * its window's frame opens at once, and the start goes through tam-app, which
 * gives the app its own scope. Returns false when the entry is unknown or
 * nothing could be started. */
bool app_launch(const char *id, bool in_session);

/* Tell tam-pane and tam-clam the commands of these GAppInfos. */
void app_launch_list(GList *apps);
/* The same for all programs, when no list was ever written. */
void app_launch_first_list(void *unused);

#endif
