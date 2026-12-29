/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_BAR_WIDGETS_H
#define DOCK_BAR_WIDGETS_H

#include <atom/atom.h>
#include <tam_jtree.h>

void bar_widgets_start(void);
void bar_widgets_stop(void);
void bar_widgets_settings(tam_jtree *settings);
void bar_widgets_refresh(bool indicators_now);
void bar_widgets_update(void);
/* A workspace or indicator job is running or due. */
bool bar_widgets_pending(void);
bool bar_widgets_supported(const char *id);
/* frozen marks a group on the bar: while true it does not change. Without it
 * the group is on a page, which lists the indicators that are off too. */
atom_widget *bar_widgets_add(atom_widget *parent, const char *id, const char *output,
	const bool *frozen, atom_cb recording_menu, void *data);
/* Whether the bar has room for the indicators. They stay hidden without it. */
void bar_widgets_room(atom_widget *group, bool room);
/* The workspaces in row, or NULL. */
atom_widget *bar_widgets_workspaces(atom_widget *row);
bool bar_widgets_recording_idle(atom_widget *widget);
/* Mark the recording button while its menu is open, or restore its look. */
void bar_widgets_recording_select(atom_widget *button, bool selected);

/* The first button that can be used in the widgets added to box; NULL when
 * there is none. */
atom_widget *bar_widgets_first_button(atom_widget *box);

/* For a workshop's designs (dock-designs.h), only in tam-dock-designs. */
#ifdef DOCK_DESIGNS
/* The workspaces, each with up to titles characters of its window titles. */
atom_widget *bar_widgets_add_titled(atom_widget *parent, const char *output,
	unsigned titles, const bool *frozen);
/* The recording indicator alone, shown only while recording. */
atom_widget *bar_widgets_add_recording(atom_widget *parent, const bool *frozen,
	atom_cb recording_menu, void *data);
#endif

#endif
