/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Draws live notifications as toasts at the top right of one output. */
#ifndef DOCK_NOTIFY_TOAST_H
#define DOCK_NOTIFY_TOAST_H

#include "notify-server.h"

extern const struct notify_view notify_toasts;
/* Theme classes the toasts use; add to the dock's theme once. */
extern const char notify_toast_style[];
/* Open toasts that have no surface, such as after an output went away. */
void notify_toasts_sync(void);

#endif
