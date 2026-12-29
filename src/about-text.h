/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_ABOUT_TEXT_H
#define DOCK_ABOUT_TEXT_H

#include <tam_jtree.h>

/* The message of tam-launch-about --print as rows for the About panels.
 * Each has a "label". Headings have "heading": true. Fact rows have "value",
 * and where available "key" and "glyph". Consecutive rows sharing a key omit
 * "key" and "glyph" and set "continuation": true so they group cleanly. */
tam_jtree *about_text_rows(const char *text);
#endif
