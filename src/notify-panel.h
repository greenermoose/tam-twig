/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The notification bar entry and its history panel. */
#ifndef DOCK_NOTIFY_PANEL_H
#define DOCK_NOTIFY_PANEL_H

#include <atom/atom.h>
#include <stdbool.h>

#define NOTIFY_ID "tamlinux.notifications"

/* A bell, crossed out while silenced, with the number not yet seen. */
const char *notify_label(void);
bool notify_panel(atom_widget *parent, void (*close_cb)(void));
/* Redraw an open panel after a change. */
void notify_panel_refresh(void);

#endif
