/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_QUICKLAUNCH_PANEL_H
#define DOCK_QUICKLAUNCH_PANEL_H

#include <atom/atom.h>

bool quicklaunch_open(atom_widget *parent, void (*done)(void));
void quicklaunch_close(void);
bool quicklaunch_active(void);
bool quicklaunch_key(uint32_t code, unsigned mods);

#endif
