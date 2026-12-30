/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_SYSINFO_SUMMARY_H
#define DOCK_SYSINFO_SUMMARY_H

#include <atom/atom.h>
#include <stdbool.h>

/* Compact, zero-subprocess live overview for System information in the
 * Settings right pane, with deep-dive buttons to open the full applet or btop. */
bool sysinfo_summary_panel(atom_widget *col, atom_cb open_full_cb, void *cb_data);

#endif
