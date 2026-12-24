/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef APP_LAUNCH_H
#define APP_LAUNCH_H
#include <stdbool.h>

/* Start the desktop entry `id` (for example "tam-edit.desktop"). In a session
 * the start goes through tam-app, which gives the app its own scope. Returns
 * false when the entry is unknown or nothing could be started. */
bool app_launch(const char *id, bool in_session);

#endif
