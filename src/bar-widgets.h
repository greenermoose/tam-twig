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
atom_widget *bar_widgets_add(atom_widget *parent, const char *id, const char *output,
	const bool *reveal, const bool *frozen, atom_cb recording_menu, void *data);
bool bar_widgets_recording_idle(atom_widget *widget);
/* Mark the recording button while its menu is open, or restore its look. */
void bar_widgets_recording_select(atom_widget *button, bool selected);

#endif
