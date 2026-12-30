/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_KEYBOARD_BOARD_H
#define DOCK_KEYBOARD_BOARD_H

#include <atom/atom.h>
#include <stdbool.h>

#define KEYBOARD_BOARD_VERSION "2.0.5"

void keyboard_board_start(void);
void keyboard_board_stop(void);
const char *keyboard_board_tooltip(void);
bool keyboard_board_panel(atom_widget *parent, atom_widget *win,
	void (*close_cb)(void));
/* Compact first-screen overview for the Settings right pane, with a button
 * to open the full interactive Keyboard Explorer. */
bool keyboard_summary_panel(atom_widget *col, atom_cb open_explorer_cb,
	void *cb_data);

#endif
