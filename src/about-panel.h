/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_ABOUT_PANEL_H
#define DOCK_ABOUT_PANEL_H

#include <atom/atom.h>
#include <stdbool.h>
#include <tam_jtree.h>

enum { ABOUT_ROW_H = 28, ABOUT_HEADING_H = 28, ABOUT_NOTE_H = 28 };

/* Widest "<key>:" string across all non-heading rows in facts, in surface px. */
int about_key_column_width(atom_widget *w, tam_jtree *facts, struct atom_font *font,
	int max_width);

/* Draw one About row inside r: optional glyph in fixed left column,
 * right-aligned "<key>:" up to key_col_w, and left-aligned value. */
void about_draw_fact(atom_widget *w, struct atom_surface *s, struct atom_rect r,
	const char *key, const char *value, const char *glyph, bool continuation,
	int key_col_w);

/* Build a standalone scrollable About panel inside parent (for Settings and controls). */
atom_widget *about_panel_add(atom_widget *parent);
void about_panel_refresh(void);

#endif
