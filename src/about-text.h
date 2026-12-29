/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_ABOUT_TEXT_H
#define DOCK_ABOUT_TEXT_H

#include <tam_jtree.h>

/* The message of tam-launch-about --print as rows for the Go menu. Each has
 * a "label", and "heading" true or, where the message has one, a "glyph". */
tam_jtree *about_text_rows(const char *text);
#endif
