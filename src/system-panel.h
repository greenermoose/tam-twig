/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_SYSTEM_PANEL_H
#define DOCK_SYSTEM_PANEL_H

#include <atom/atom.h>
#include <glib.h>
#include <stdbool.h>

#define SYSTEM_ID "tamlinux.system"

enum { SYSTEM_WIDTH = 476 };

/* What the gear at the end of the bar holds: a line for each control, then
 * the rest. The last three are there only while the bar has no room. */
enum system_item {
	SYSTEM_NETWORK, SYSTEM_BLUETOOTH, SYSTEM_SOUND, SYSTEM_KEYBOARD, SYSTEM_DISPLAY,
	SYSTEM_CONTROLS, /* how many of the above */
	SYSTEM_SYSINFO = SYSTEM_CONTROLS, SYSTEM_NOTIFY, SYSTEM_TRAY, SYSTEM_POWER,
	SYSTEM_WEATHER, SYSTEM_TIDES, SYSTEM_AGENTS,
	SYSTEM_ITEMS,
};

const char *system_item_name(enum system_item item);
const char *system_item_glyph(enum system_item item);
/* The applet that draws the item's panel, or -1. */
int system_item_applet(enum system_item item);
/* False where the computer has no such thing. */
bool system_item_exists(enum system_item item);
/* How the item is now, in a few words, or "". */
void system_item_state(enum system_item item, char *text, size_t size);

typedef void (*system_pick_cb)(enum system_item item, void *data);

/* Fill page, width wide. extra says which of the last three to list. from has
 * the keyboard: the item you come back from, or the first. */
bool system_panel(atom_widget *page, int width, const bool extra[SYSTEM_ITEMS],
	enum system_item from,
	system_pick_cb pick, void *data);
/* Add a button after the others. name is what system_panel_report says. */
atom_widget *system_panel_button(const char *text, const char *name, atom_cb cb, void *data);
bool system_panel_open(void);
/* A widget's state has changed. */
void system_panel_changed(void);
/* The names on the open page, with commas between. */
void system_panel_report(GString *out);
bool system_panel_lists(const char *name);

#endif
