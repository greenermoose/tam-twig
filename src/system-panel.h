/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_SYSTEM_PANEL_H
#define DOCK_SYSTEM_PANEL_H

#include <atom/atom.h>
#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

#define SYSTEM_ID "tamlinux.system"

enum {
	SYSTEM_WIDTH = 680,
	SYSTEM_HEIGHT = 580,
	SYSTEM_RAIL_W = 204,
	SYSTEM_ROW_H = 34,
	SYSTEM_DIVIDER_H = 9,
};

/* What the gear at the end of the bar holds, in three groups:
 * 1) This Computer: About this computer (always first), System information.
 * 2) Connectivity & Hardware: Network, Bluetooth, Sound, Display, Battery, Keyboard.
 * 3) Backdrop & Bar: Notifications, Tray icons, and displaced bar applets
 *    (WEATHER..AGENTS appear only while the bar has no room for them). */
enum system_item {
	SYSTEM_ABOUT,
	SYSTEM_SYSINFO,
	SYSTEM_COMPUTER_END,
	SYSTEM_NETWORK = SYSTEM_COMPUTER_END,
	SYSTEM_BLUETOOTH, SYSTEM_SOUND, SYSTEM_DISPLAY, SYSTEM_POWER, SYSTEM_KEYBOARD,
	SYSTEM_HARDWARE_END,
	SYSTEM_CONTROLS = SYSTEM_HARDWARE_END, /* compatibility alias for dock-designs */
	SYSTEM_NOTIFY = SYSTEM_HARDWARE_END,
	SYSTEM_TRAY,
	SYSTEM_WEATHER, SYSTEM_TIDES, SYSTEM_AGENTS,
	SYSTEM_ITEMS,
};

/* Displaced bar items without a fixed enum system_item (Calendar, Version,
 * pinned apps). The strings are copied by system_panel(). */
struct system_extra {
	const char *name;
	const char *glyph;
	const char *detail;
	const char *action_label;
	atom_cb cb;
	void *data;
};

const char *system_item_name(enum system_item item);
const char *system_item_glyph(enum system_item item);
/* The applet that draws the item's panel, or -1. */
int system_item_applet(enum system_item item);
/* False where the computer has no such thing. */
bool system_item_exists(enum system_item item);
/* How the item is now, in a few words, or "". */
void system_item_state(enum system_item item, char *text, size_t size);

typedef bool (*system_fill_cb)(atom_widget *col, enum system_item item, void *data);
typedef void (*system_pick_cb)(enum system_item item, void *data);

/* Build the Settings panel inside page: full-width Find entry at top,
 * left rail with hover-to-preview, live sub-panels on the right, and
 * indicators pinned at the bottom of the left rail. */
bool system_panel(atom_widget *page, int width, int height,
	const bool extra[SYSTEM_ITEMS], const struct system_extra *displaced,
	size_t displaced_count, enum system_item from, system_fill_cb fill,
	system_pick_cb pick, atom_widget *close_btn,
	atom_widget **footer_out, void *data);
bool system_panel_open(void);
/* Select an item inline in the open left rail. Returns false if unavailable. */
bool system_panel_select(enum system_item item);
/* Filter the open left rail by query (empty string clears the filter). */
void system_panel_filter(const char *query);
/* The strip pinned under the rail, while the keyboard is on the rail. */
atom_widget *system_panel_footer(void);
void system_panel_leave_rail(void);
/* Handle navigation and Find keys for the panel. Returns true if consumed. */
bool system_panel_key(uint32_t code, unsigned mods, bool pressed);
/* A widget's state has changed. */
void system_panel_changed(void);
/* The names currently shown on the open page, with commas between. */
void system_panel_report(GString *out);
bool system_panel_lists(const char *name);

#endif
