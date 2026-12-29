/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_POWER_WIDGET_H
#define DOCK_POWER_WIDGET_H

#include <atom/atom.h>
#include <tam_jtree.h>
#include <stdbool.h>

#define POWER_ID "tamlinux.power"

void power_start(void (*changed)(void));
void power_stop(void);
void power_update(tam_jtree *settings, bool enabled);
bool power_visible(void);
const char *power_label(void);
/* The battery is in use and has 20% or less. */
bool power_low(void);
const char *power_tooltip(void);
void power_refresh(void);
void power_toggle_percentage(void);
bool power_panel(atom_widget *parent, void (*close_cb)(void));

/* In dock-bar.c. */
bool power_request_save(void);
tam_jtree *power_settings_values(void);

#endif
