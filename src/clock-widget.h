/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_CLOCK_WIDGET_H
#define DOCK_CLOCK_WIDGET_H

#include <atom/atom.h>
#include <glib.h>
#include <tam_jtree.h>
#include <stdbool.h>
#include <time.h>

char *clock_format(GDateTime *date, const char *pattern);
const char *clock_next_format(tam_jtree *entry);
char *clock_countdown(tam_jtree *events, time_t now, int minutes);
tam_jtree *clock_read_cache(const char *dir);
bool clock_save_format(const char *path, tam_jtree *doc, const char *format);

void clock_start(void);
void clock_stop(void);
/* Fetch the events now; and on opening the calendar, if they are old. */
void clock_refetch_agenda(void);
void clock_refresh_on_open(void);
bool clock_update(tam_jtree *entry, bool enabled);
const char *clock_label(void);
const char *clock_tooltip(void);
bool clock_timezone(atom_widget *parent);

#endif
