/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_COMPONENTS_PANEL_H
#define DOCK_COMPONENTS_PANEL_H

#include <atom/atom.h>
#include <stdbool.h>
#include <stddef.h>

enum { COMPONENTS_RAIL = 230, COMPONENTS_NOTES = 490,
	COMPONENTS_WIDTH = COMPONENTS_RAIL + COMPONENTS_NOTES + 24 };

/* Fill page, inside window, with the components of Tamlinux and their notes.
 * False, with nothing added, when the installation has no components.json or
 * it is for another version than installed. */
bool components_panel(atom_widget *page, atom_widget *window, const char *installed,
	int height, void (*close)(void), atom_cb back_cb, void *back_data);
/* Point at one of the rail's items. text gets its name and version. */
void components_panel_point(size_t index, char *text, size_t size);

#endif
