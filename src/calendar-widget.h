/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_CALENDAR_WIDGET_H
#define DOCK_CALENDAR_WIDGET_H

#include <atom/atom.h>
#include <glib.h>
#include <tam_jtree.h>

bool clock_event_on_day(tam_jtree *event, const char *day);
int clock_week_start(tam_jtree *entry);

/* Stock Model.js rules. 0 means unset; expectancy defaults to 90. */
int clock_birth_year(tam_jtree *value, int current_year);
int clock_life_expectancy(tam_jtree *value);
double clock_year_progress(int year, int month, int day);
double clock_life_progress(int age, int expectancy);
bool clock_journal_args(const char *day, bool quick, const char *argv[4]);
bool clock_meeting_url_ok(const char *url);
bool clock_time_ok(const char *hhmm);
char *clock_agenda_markdown(tam_jtree *events, const char *day, const char *account);
/* NULL-terminated argv after the helper path, or NULL when invalid. */
GPtrArray *clock_add_args(const char *helper, const char *day, const char *title,
	bool all_day, const char *start, const char *end, const char *location);

/* Writes fred.clock settings; values is borrowed. Returns true when saved. */
typedef bool (*clock_save_fn)(tam_jtree *values);
bool clock_agenda(atom_widget *parent, tam_jtree *entry, clock_save_fn save,
	void (*close)(void));

#endif
