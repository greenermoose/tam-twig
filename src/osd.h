/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The on-screen display: one short message or level at a time, near the bar
 * edge of the focused output. It never takes the keyboard. */
#ifndef DOCK_OSD_H
#define DOCK_OSD_H

#include "dock-json.h"
#include <stdbool.h>

/* Theme classes the display uses; add to the dock's theme once. */
extern const char osd_style[];
/* Show tam-osd's request: icon, message, value, max, progressText and
 * duration (ms), each a string or a number. Replaces what is showing. */
bool osd_show(dock_json *request, const char *output, bool at_bottom);
void osd_close(void);
bool osd_open(void);

#endif
